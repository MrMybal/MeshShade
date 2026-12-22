# SPDX-License-Identifier: GPL-3.0-or-later
"""Geometric invariants of modifiers, sweeps, volumes, fitting, skin copies and paint padding."""
from collections import Counter
from io import BytesIO
import json
import math
from pathlib import Path
import sys
import tempfile

try:
    from PIL import Image
except ModuleNotFoundError:
    print("Skipped: this test needs Pillow")
    raise SystemExit(77)

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client  # noqa: E402

SLOTS = [dict(name=name) for name in "abc"]


def measure(mesh):
    """Weld by position, as seen by a renderer, and count what is not a closed surface."""
    points = [tuple(round(x, 6) + 0. for x in p) for p in mesh["positions"]]
    edges, volume = Counter(), 0
    for i in range(0, len(mesh["indices"]), 3):
        a, b, c = (points[j] for j in mesh["indices"][i:i + 3])
        for u, v in ((a, b), (b, c), (c, a)):
            edges[frozenset((u, v))] += 1
        volume += sum(a[k] * (b[(k + 1) % 3] * c[(k + 2) % 3] - b[(k + 2) % 3] * c[(k + 1) % 3]) for k in range(3)) / 6
    return dict(open=sum(n == 1 for n in edges.values()), multiple=sum(n > 2 for n in edges.values()), volume=volume,
                low=[min(p[k] for p in points) for k in range(3)], high=[max(p[k] for p in points) for k in range(3)])


def near(a, b, tolerance=1e-4):
    return abs(a - b) <= tolerance


def evaluated(c, i):
    return c.invoke("mesh.read", id=i, evaluated=True)


def create(c, **mesh):
    return c.invoke("mesh.create", name="Fixture", **mesh)


def add(c, kind, size=(1, 1, 1)):
    return c.invoke("mesh.add", type=kind, dimensions=list(size))["id"]


def modify(c, i, kind, **parameters):
    c.invoke("modifier.add", id=i, type=kind, parameters=parameters)
    return evaluated(c, i)


def boxes(c, *bounds, **extra):
    """Quad boxes sharing one mesh, wound outwards."""
    positions, indices = [], []
    for (x0, y0, z0), (x1, y1, z1) in bounds:
        n = len(positions)
        positions += [[x, y, z] for z in (z0, z1) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))]
        for a, b, d, e in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
            indices += [n + j for j in (a, b, d, a, d, e)]
    return create(c, positions=positions, indices=indices, face_sizes=[4] * (6 * len(bounds)), **extra)["id"]


def volume(c, i, **options):
    result = c.reconstruct_volume(i, apply=True, **options)
    mesh = c.invoke("mesh.read", id=result["id"])
    return result, dict(measure(mesh), mesh=mesh)


def triangulate_keeps_slots(c, folder):
    i = boxes(c, ((0, 0, 0), (1, 1, 1)), face_materials=[0, 1, 2, 0, 1, 2], materials=SLOTS)
    assert modify(c, i, "triangulate")["face_materials"] == [0, 0, 1, 1, 2, 2, 0, 0, 1, 1, 2, 2]
    c.invoke("modifier.bake", id=i)
    c.invoke("scene.save", path=str(folder / "slots.meshshade"))
    assert c.invoke("scene.open", path=str(folder / "slots.meshshade"))["objects"] == 1


def volume_counts_overlapping_shells(c, _):
    result, solid = volume(c, boxes(c, ((0, 0, 0), (1, 1, 1)), ((0, 0, .5), (1, 1, 1.5))), resolution=48, smooth=0)
    assert result["odd_columns"] == 0 and near(solid["volume"], 1.5, .01) and near(result["mesh_volume_m3"], 1.5, .01)
    a, b = boxes(c, ((0, 0, 0), (1, 1, 1))), boxes(c, ((.5, 0, 0), (1.5, 1, 1)), ((1, 0, 0), (2, 1, 1)))
    assert near(c.boolean(a, b, "union", resolution=48)["topology"]["signed_volume_m3"], 2, .01)


def volume_joins_touching_shells(c, _):
    result, solid = volume(c, boxes(c, ((0, 0, 0), (1, 1, 1)), ((0, 0, 1), (1, 1, 2))), resolution=48)
    assert result["odd_columns"] == 0 and result["topology"]["components"] == 1
    assert near(solid["volume"], 2, .04) and near(solid["high"][2], 2, .01)


def volume_does_not_stretch_over_lost_parts(c, _):
    i = boxes(c, ((0, 0, 0), (1, 1, 1)), ((.498, .498, .9), (.5, .5, 3)))
    result, solid = volume(c, i, resolution=60)
    assert near(solid["volume"], 1, .05) and near(solid["high"][2], 1, .01) and near(result["dimensions"][2], 1, .01)
    assert any(text.startswith("lost_features") for text in result["warnings"])
    assert result["lost_surface"]["max"][2] > 2.9
    # An explicit size is still honoured, and a plain shape raises no warning.
    result, solid = volume(c, boxes(c, ((0, 0, 0), (1, 1, 1))), resolution=24, dimensions=[2, 1, 1])
    assert near(solid["high"][0] - solid["low"][0], 2) and not result["warnings"]


def volume_smoothing_keeps_thin_parts(c, _):
    legs = [((x, y, 0), (x + .1, y + .1, .96)) for x in (0, 1.9) for y in (0, 1.9)]
    result, table = volume(c, boxes(c, ((0, 0, .97), (2, 2, 1)), *legs))
    assert .1 < table["volume"] < .135 and near(table["volume"], result["mesh_volume_m3"], .001)
    top = [p for p in table["mesh"]["positions"] if p[2] > .9]
    assert min(p[0] for p in top) < .02 and max(p[0] for p in top) > 1.98 and table["low"][2] < .03
    assert any(.9 < p[0] < 1.1 and .9 < p[1] < 1.1 for p in top)


def deformers_keep_surfaces_closed(c, _):
    for kind in ("box", "cylinder"):
        for modifier, options in (("displace", dict(amplitude=.2, frequency=2)), ("smooth", dict(keep_boundary=False)), ("smooth", {})):
            i = add(c, kind)
            before = measure(evaluated(c, i))["volume"]
            mesh = modify(c, i, modifier, **options)
            shape = measure(mesh)
            assert not shape["open"] and shape["volume"] > 0 and shape["volume"] != before, (kind, modifier, options)
    # The seams are closed by position only, the edges of the box stay split and sharp.
    mesh = modify(c, add(c, "box"), "displace", amplitude=.02)
    corners = {}
    for p, n in zip(mesh["positions"], mesh["normals"]):
        corners.setdefault(tuple(p), []).append(n)
    assert len(corners) == 8 and all(math.dist(a, b) > .5 for group in corners.values() for a in group for b in group if a != b)
    graph = dict(output=2, nodes=[dict(id=1, op="primitive", inputs=[], params=dict(type="box", dimensions=[1, 1, 1])),
                                  dict(id=2, op="noise_displace", inputs=[1], params={})])
    assert not measure(evaluated(c, c.invoke("graph.set", graph=graph)["id"]))["open"]


def mirror_keeps_shading_and_sides(c, _):
    for offset in (-2, 0):
        mesh = modify(c, add(c, "box"), "mirror", offset=offset)
        assert all(max(map(abs, n)) > .999 for n in mesh["normals"]) and not measure(mesh)["open"]
    card = [[1, 0, 0], [2, 0, 0], [2, 1, 0], [1, 1, 0]]
    i = create(c, positions=card * 2, uv=[[0, 0], [1, 0], [1, 1], [0, 1]] * 2, face_sizes=[4, 4],
               indices=[0, 1, 2, 0, 2, 3, 4, 7, 6, 4, 6, 5])["id"]
    assert len(modify(c, i, "mirror")["indices"]) == 8 * 3
    # The face lying on the plane would become a wall inside the joined volume.
    shape = measure(modify(c, add(c, "box"), "mirror", offset=-.5))
    assert not shape["open"] and not shape["multiple"] and near(shape["volume"], 2)


def fit_ignores_points_outside_an_acute_edge(c, _):
    wedge = [[-1, -.1, 0], [1, -.1, 0], [1, .1, 0], [-1, .1, 0], [-1, 0, 1], [1, 0, 1]]
    body = create(c, positions=wedge, indices=[0, 2, 1, 0, 3, 2, 0, 1, 5, 0, 5, 4, 2, 3, 4, 2, 4, 5,
                                            1, 2, 5, 3, 0, 4])["id"]
    points = [[x, y, z] for y in (-.3, .3) for x, z in ((-.1, 2), (.1, 2), (0, 2.1))]
    asset = create(c, positions=points + [[-.1, 0, .97], [.1, 0, .97], [0, .01, .97]],
                   indices=[0, 1, 2, 3, 5, 4, 6, 7, 8])["id"]
    c.rbf_fit_asset(body, body, asset, push_outside_margin=.01)
    fitted = c.invoke("mesh.read", id=asset)["positions"]
    assert max(math.dist(a, b) for a, b in zip(points, fitted)) < 1e-5
    # Points inside the ridge still leave the body.
    assert all(abs(p[1]) > .1 * (1 - p[2]) + .009 or p[2] > 1.009 for p in fitted[6:]), fitted


def transferred_skin_matches_across_seams(c, _):
    base = create(c, positions=[[x, y, 0] for y in (0, 1) for x in (0, 1, 2)],
                  indices=[0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4])["id"]
    first = c.invoke("rig.bone_add", id=base, name="A", head=[0, 0, 0], tail=[1, 0, 0])["bone"]
    second = c.invoke("rig.bone_add", id=base, name="B", head=[1, 0, 0], tail=[2, 0, 0], parent=first)["bone"]
    c.invoke("rig.bind", id=base)
    c.invoke("rig.weights_set", id=base, vertices=[dict(vertex=i, weights=[second if i % 3 else first, 1]) for i in range(6)])
    strip = [[x, y, 0] for x in (0, 1) for x, y in ((x, 0), (x + 1, 0), (x + 1, 1), (x, 1))]
    asset = create(c, positions=strip, indices=[0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7],
                   uv=[[u, v] for u in (0, .6) for u, v in ((u, 0), (u + .4, 0), (u + .4, 1), (u, 1))])["id"]
    c.transfer_skin(base, asset, smoothing_iterations=5)
    weights = c.invoke("rig.weights_read", id=asset)["weights"]
    assert weights[1] == weights[4] and weights[2] == weights[7] and len(weights[1]) > 2, weights


def shells_have_the_requested_thickness(c, _):
    for thickness, size in ((.1, .4), (-.1, .6)):
        points = modify(c, add(c, "box"), "solidify", thickness=thickness)["positions"]
        assert {round(abs(x), 4) for p in points for x in p} == {.5, size}
        radii = {round(math.hypot(p[0], p[1]), 2) for p in modify(c, add(c, "cylinder"), "solidify", thickness=thickness)["positions"]}
        assert radii - {0} == {.5, size}, radii
    i = create(c, positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]], indices=[0, 1, 2, 0, 2, 3],
               face_sizes=[4], face_materials=[1], materials=SLOTS)["id"]
    mesh = modify(c, i, "solidify", thickness=.1)
    assert mesh["face_materials"] == [1] * 6 and near(measure(mesh)["volume"], .1)


def sweeps_keep_their_width_in_bends(c, _):
    square = [[-.5, -.5], [.5, -.5], [.5, .5], [-.5, .5]]
    i = c.invoke("mesh.sweep", path=[[0, 0, 0], [5, 0, 0], [5, 5, 0]], profile=square, up=[0, 0, 1])["id"]
    mesh = evaluated(c, i)
    bend = {tuple(round(x, 4) for x in p[:2]) for p in mesh["positions"]} - {(0, .5), (0, -.5), (4.5, 5), (5.5, 5)}
    assert bend == {(4.5, .5), (5.5, -.5)} and near(measure(mesh)["volume"], 10)
    # A hairpin stays bounded.
    i = c.invoke("mesh.tube", path=[[0, 0, 0], [5, 0, 0], [0, .5, 0]], radius=.2)["id"]
    assert max(p[0] for p in evaluated(c, i)["positions"]) < 5.5


def skin_copies_follow_their_bones(c, _):
    rings = [[x / 8, y, z] for x in range(17) for y, z in ((-.1, -.1), (.1, -.1), (.1, .1), (-.1, .1))]
    quads = [[4 * k + j, 4 * k + (j + 1) % 4] for k in range(16) for j in range(4)]
    indices = [n for a, b in quads for n in (a, b, b + 4, a, b + 4, a + 4)]

    def arm(names, modifier, **parameters):
        i = create(c, positions=rings, indices=indices)["id"]
        spine = c.invoke("rig.bone_add", id=i, name="spine", head=[0, 0, -.1], tail=[0, 0, .1])["bone"]
        bones = [c.invoke("rig.bone_add", id=i, name=name, head=[s * .5, 0, 0], tail=[s * 2, 0, 0], parent=spine)["bone"]
                 for name, s in zip(names, (1, -1))]
        c.invoke("rig.bind", id=i)
        c.invoke("modifier.add", id=i, type=modifier, parameters=parameters)
        rest = evaluated(c, i)["positions"]

        def moved(bone):
            c.invoke("rig.pose_set", id=i, bone=bone, rotation=[0, 0, 45])
            posed = c.invoke("rig.frame", id=i, frame=1, mesh=True)["mesh"]["positions"]
            c.invoke("rig.pose_set", id=i, bone=bone, rotation=[0, 0, 0])
            return [math.dist(a, b) for a, b in zip(rest, posed)]
        return rest, [moved(bone) for bone in bones]

    for names in (("arm.L", "arm.R"), ("LeftArm", "RightArm"), ("arm_l", "arm_r"), ("armL", "armR")):
        rest, (left, right) = arm(names, "mirror", axis="x")
        for p, a, b in zip(rest, left, right):
            if abs(p[0]) > 1.9:
                own, other = (a, b) if p[0] > 0 else (b, a)
                assert own > 1 and other < .05, (names, p, a, b)
    # The root of an array copy is nearest to the tip of the source, but stays a root.
    rest, (left, _right) = arm(("arm.L", "arm.R"), "array", count=2, step=[3, 0, 0])
    assert max(left) > 1 and all(x < .05 for p, x in zip(rest, left) if p[0] in (0, 3))


def paint_reaches_past_islands(c, folder):
    i = create(c, positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]], indices=[0, 1, 2, 0, 2, 3],
               uv=[[.25, .25], [.75, .25], [.75, .75], [.25, .75]])["id"]
    c.invoke("paint.resolution", id=i, resolution=256)
    c.invoke("paint.fill", id=i, channel="base_color", value=[1, 0, 0])

    def exported():
        maps = c.invoke("paint.export", id=i, directory=str(folder), prefix="Pad")["maps"]
        return Image.open(maps["base_color"]).convert("RGB")
    image = exported()
    red = image.getpixel((128, 128))
    assert image.getpixel((62, 128)) == image.getpixel((61, 61)) == image.getpixel((194, 100)) == red
    assert image.getpixel((40, 128)) != red and image.getpixel((0, 0)) != red
    # The editable layer keeps its exact outline, and reopening the project keeps the padding.
    saved = folder / "Padding.meshshade"
    c.invoke("scene.save", path=str(saved))
    layer = json.loads(saved.read_text(encoding="utf-8"))["objects"][-1]["material"]["paint_stack"]["layers"][0]
    pixels = Image.open(BytesIO(bytes.fromhex(layer["pixels"]["base_color"])))
    assert pixels.getpixel((62, 128))[3] == 0 and pixels.getpixel((66, 128))[3] == 255
    before = image.tobytes()
    c.invoke("scene.open", path=str(saved))
    assert exported().tobytes() == before


def paint_keeps_the_finer_grid(c, folder):
    source = folder / "base.png"
    Image.new("RGB", (32, 16), (0, 0, 255)).save(source)
    i = add(c, "plane")
    c.invoke("material.shaderixel_textures", id=i, maps=dict(base_color=str(source)))
    c.invoke("paint.resolution", id=i, resolution=128)
    c.invoke("paint.stroke", id=i, channel="base_color", value=[1, 0, 0], radius=.1, hardness=1, opacity=1,
             dabs=[dict(center=[0, 0, 0], normal=[0, 0, 1])])
    maps = c.invoke("paint.export", id=i, directory=str(folder), prefix="Fine")["maps"]
    image = Image.open(maps["base_color"]).convert("RGB")
    assert image.size == (128, 128), image.size
    painted = sum(p[0] > 200 and p[2] < 50 for p in (image.getpixel((x, y)) for x in range(128) for y in range(128)))
    assert abs(painted / 128**2 - math.pi * .01) < .004 and image.getpixel((2, 2))[2] > 200


def edited_stages_are_reevaluated(c, _):
    i = add(c, "box")
    first = modify(c, i, "subdivision", levels=1)
    c.invoke("modifier.add", id=i, type="taper", parameters=dict(factor=-.5))
    modifier = c.invoke("modifier.inspect", id=i)["stack"][0]["modifier"]
    tapered = evaluated(c, i)
    c.invoke("modifier.update", id=i, modifier=modifier, parameters=dict(levels=2))
    assert len(evaluated(c, i)["indices"]) == 4 * len(first["indices"])
    c.invoke("modifier.update", id=i, modifier=modifier, parameters=dict(levels=1))
    assert evaluated(c, i) == tapered
    c.invoke("mesh.transform_vertices", id=i, operation="scale", value=[2, 1, 1])
    assert near(measure(evaluated(c, i))["high"][0], 2 * measure(tapered)["high"][0])


CHECKS = [triangulate_keeps_slots, volume_counts_overlapping_shells, volume_joins_touching_shells,
          volume_does_not_stretch_over_lost_parts, volume_smoothing_keeps_thin_parts, deformers_keep_surfaces_closed,
          mirror_keeps_shading_and_sides, fit_ignores_points_outside_an_acute_edge, transferred_skin_matches_across_seams,
          shells_have_the_requested_thickness, sweeps_keep_their_width_in_bends, skin_copies_follow_their_bones,
          paint_reaches_past_islands, paint_keeps_the_finer_grid, edited_stages_are_reevaluated]

if __name__ == "__main__":
    with Client(sys.argv[1]) as client, tempfile.TemporaryDirectory() as directory:
        for check in CHECKS:
            client.invoke("scene.new", reset_history=True)
            check(client, Path(directory))
    print("Modifiers, volumes, sweeps, fitting, skin copies and paint padding passed")
