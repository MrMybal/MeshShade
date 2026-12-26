# SPDX-License-Identifier: GPL-3.0-or-later
"""Every project MeshShade saves must open again, unchanged, and a refused operation must leave the program usable."""
import json
import math
from pathlib import Path
import stat
import struct
import sys
import tempfile
import time
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError  # noqa: E402

SQUARE = [[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]]
CORNERS = [[0, 0], [1, 0], [1, 1], [0, 1]]


def png(path, color, size=8):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes(color) * size) * size
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    return str(path)


def grid(cells, z=0., size=1.):
    step = size / cells
    positions = [[x * step - size / 2, y * step - size / 2, z] for y in range(cells + 1) for x in range(cells + 1)]
    indices = []
    for y in range(cells):
        for x in range(cells):
            a = y * (cells + 1) + x
            indices += [a, a + 1, a + cells + 2, a, a + cells + 2, a + cells + 1]
    return dict(positions=positions, indices=indices)


def objects(c):
    return {o["id"]: o for o in c.invoke("scene.inspect")["objects"]}


def refused(c, code, tool, **arguments):
    try:
        c.invoke(tool, **arguments)
    except MeshShadeError as error:
        assert error.code == code, (tool, error.code, str(error))
        return str(error)
    raise AssertionError(f"{tool} accepted {arguments}")


def reopen(c, folder):
    """Save as JSON and with binary arrays, then load both."""
    before = objects(c)
    for binary in (False, True):
        path = str(folder / f"reopen-{binary}.meshshade")
        c.invoke("scene.save", path=path, binary=binary)
        c.invoke("scene.open", path=path, discard_changes=True)
        after = objects(c)
        assert after.keys() == before.keys()
        for i, value in before.items():
            for key in ("name", "group", "triangles", "vertices", "material_count", "visible"):
                assert after[i].get(key) == value.get(key), (key, value.get(key), after[i].get(key))


def architecture_edit(c, folder):
    wall = {"class": "IfcWall", "position": [0, 0, 1.5]}
    i = c.invoke("architecture.element", dimensions=[4, .2, 3], name="Wall", **wall)["id"]
    c.invoke("mesh.array", id=i, count=3, step=[0, 2, 0])
    c.invoke("group.set", ids=[i], group="Level/Walls")
    c.invoke("object.visibility", id=i, visible=False)
    c.invoke("material.add", id=i, name="Second", color=[1, 0, 0])
    before = objects(c)[i]
    c.invoke("architecture.element", id=i, dimensions=[5, .2, 3], **wall)
    after = objects(c)[i]
    assert after["dimensions"] == [5, .2, 3] or abs(after["dimensions"][1] - .2) < 1e-6
    for key in ("array_count", "array_step", "group", "visible", "material_count"):
        assert after.get(key) == before.get(key), key
    reopen(c, folder)


def linked_slots(c, folder):
    i = c.invoke("mesh.add", type="box")["id"]
    for name in ("red", "green"):
        c.invoke("material.add", id=i, name=name)
    c.invoke("material.assign", id=i, slot=2, faces=[2, 3])
    linked = c.invoke("object.duplicate", id=i, linked=True)["id"]
    c.invoke("material.remove", id=i, slot=1)
    scene = objects(c)
    assert scene[i]["material_count"] == scene[linked]["material_count"] == 2
    reopen(c, folder)


def neighbour_projects(c, folder):
    """Projects of the same name, whatever their extension, share one folder of arrays."""
    c.invoke("mesh.add", type="sphere")
    c.invoke("mesh.bake", id=1)
    first, second = folder / "scene.json", folder / "scene.meshshade"
    c.invoke("scene.save", path=str(first), binary=True)
    c.invoke("scene.save", path=str(second), binary=True)
    c.invoke("mesh.subdivide", id=1)
    c.invoke("scene.save", path=str(second), binary=True)
    assert len(list((folder / "scene.assets").iterdir())) == 2
    renamed = first.replace(folder / "backup.old")
    c.invoke("scene.save", path=str(second), binary=True)
    first = renamed.replace(first)
    for path in (first, second, first):
        c.invoke("scene.open", path=str(path))


def unwrapped_quads(c, folder):
    """A seam along the diagonal of a quad cuts it into two triangles."""
    vase = c.invoke("mesh.revolve", profile=[[0, 0], [.4, 0], [.5, .2], [.35, .5], [.2, .8], [.28, 1]], segments=32)["id"]
    tube = c.invoke("mesh.tube", path=[[0, 0, 0], [0, 0, 1], [1, 0, 1.5], [2, .5, 1.5]], radius=.1, sides=12)["id"]
    c.invoke("mesh.unwrap", id=vase)
    c.invoke("mesh.unwrap", id=tube)
    reopen(c, folder)
    # Version 0.17.0 wrote such quads as they were. Its projects must open, as text and with a binary file.
    whole, cut = [0, 1, 2, 0, 2, 3], [0, 1, 2, 4, 5, 3]
    for binary in (False, True):
        c.invoke("scene.new", discard_changes=True)
        i = c.invoke("mesh.create", name="Cut", positions=[*SQUARE, SQUARE[0], SQUARE[2], [2, 2, 0]],
                     indices=[*whole, 4, 5, 6], face_sizes=[4, 3])["id"]
        path = folder / f"cut-{binary}.meshshade"
        c.invoke("scene.save", path=str(path), binary=binary)
        if binary:
            file, = (folder / f"cut-{binary}.assets").glob("geometry-*.bin")
            data, old = file.read_bytes(), struct.pack("<6I", *whole)
            assert data.count(old) == 1
            file.write_bytes(data.replace(old, struct.pack("<6I", *cut)))
        else:
            document = json.loads(path.read_text(encoding="utf-8"))
            document["objects"][0]["mesh"]["indices"][:6] = cut
            path.write_text(json.dumps(document), encoding="utf-8")
        c.invoke("scene.open", path=str(path), discard_changes=True)
        mesh = c.invoke("mesh.read", id=i)
        assert mesh["indices"] == [*cut, 4, 5, 6] and mesh.get("face_sizes", [3, 3, 3]) == [3, 3, 3], (binary, mesh)


def exported_images(c, folder):
    """An export never replaces images it did not write."""
    colors = {"wood_1.png": (10, 20, 30), "wood_2.png": (200, 100, 50)}
    for name, color in colors.items():
        png(folder / name, color)
    before = {name: (folder / name).read_bytes() for name in colors}
    i = c.invoke("mesh.add", type="plane", segments=1)["id"]
    c.invoke("material.shaderixel_textures", id=i, maps={"base_color": str(folder / "wood_2.png"), "orm": str(folder / "wood_1.png")})
    for _ in range(2):
        c.invoke("mesh.export", path=str(folder / "wood.obj"))
        assert before == {name: (folder / name).read_bytes() for name in colors}
    text = (folder / "wood.mtl").read_text(encoding="utf-8")
    maps = {line.split(maxsplit=1)[1] for line in text.splitlines() if line.startswith("map_Kd")}
    assert maps and all((folder / name).read_bytes() == before["wood_2.png"] for name in maps)
    # Exporting again reuses its own files instead of adding new ones.
    count = len(list(folder.iterdir()))
    c.invoke("mesh.export", path=str(folder / "wood.obj"))
    assert len(list(folder.iterdir())) == count


def file_errors(c, folder):
    """The system message is in the language of Windows. It must arrive, not stop the program."""
    c.invoke("mesh.add", type="plane", segments=2)
    (folder / "dir.glb").mkdir()
    kept = folder / "kept.meshshade"
    kept.write_text("{}")
    kept.chmod(stat.S_IREAD)
    try:
        for tool, path in (("mesh.export", folder / "dir.glb"), ("scene.save", kept)):
            try:
                c.invoke(tool, path=str(path))
            except MeshShadeError as error:
                assert error.code != "ConnectionClosed" and "\ufffd" not in str(error), error
            else:
                assert tool == "scene.save"
    finally:
        kept.chmod(stat.S_IWRITE | stat.S_IREAD)
    assert c.process.poll() is None and len(objects(c)) == 1


def contact_paint(c, folder):
    i = c.invoke("mesh.add", type="plane", segments=64)["id"]
    c.invoke("modifier.add", id=i, type="solidify", parameters={})
    path = [[-.3 + .02 * k, .2, .5] for k in range(8)]
    r = c.invoke("paint.contact", id=i, channel="base_color", radius=.05, reach=2, path=path, direction=[0, 0, -1], value=[1, 0, 0])
    assert r["contacts"] > 0
    reopen(c, folder)


def lone_vertex_morph(c, folder):
    """Two vertices share a place and a normal. A target moves the one no triangle uses."""
    corners = [[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 0]]
    i = c.invoke("mesh.create", name="Card", positions=corners, normals=[[0, 0, 1]] * 4, indices=[0, 1, 2])["id"]
    target = folder / "lone.morph"
    target.write_bytes(struct.pack("<i3f", 3, 0, 0, 10))
    try:
        c.invoke("mesh.morph.load", id=i, path=str(target), format="ue27")
    except MeshShadeError as error:
        assert error.code != "ConnectionClosed", error
    assert c.process.poll() is None
    reopen(c, folder)


def decal_objects(c, folder):
    image, height = png(folder / "a.png", (200, 30, 30)), png(folder / "h.png", (128, 128, 128))
    i = c.invoke("mesh.create", name="Card", **grid(4))["id"]
    c.invoke("mesh.stroke", id=i, brush="mask", radius=.2, strength=1, dabs=[{"center": [0, 0, 0]}])
    c.invoke("mesh.zone.store", id=i, name="nose")
    refused(c, "InvalidDecal", "decal.mesh", id=i, path=image)
    j = c.invoke("mesh.add", type="plane")["id"]
    c.invoke("material.shaderixel_textures", id=j, maps={"base_color": image})
    c.invoke("material.parallax", id=j, depth=.05, height=height)
    c.invoke("decal.mesh", id=j, path=image)
    reopen(c, folder)


def second_uv(c, folder):
    """The extra UVs need a first one, which the target may not have."""
    mesh = dict(positions=SQUARE, indices=[0, 1, 2, 0, 2, 3])
    source = c.invoke("mesh.create", name="source", uv=CORNERS, uv1=[[u / 2, v / 2] for u, v in CORNERS], **mesh)["id"]
    for name, z in (("same", 0), ("near", .01)):
        i = c.invoke("mesh.create", name=name, positions=[[x, y, z] for x, y, _ in SQUARE], indices=mesh["indices"])["id"]
        assert c.transfer_attributes(source, i, apply=True)["uv0"]
        result = c.invoke("mesh.read", id=i)
        assert max(abs(a - b) for p, q in zip(result["uv"], CORNERS) for a, b in zip(p, q)) < 1e-5
        assert max(abs(2 * a - b) for p, q in zip(result["uv1"], CORNERS) for a, b in zip(p, q)) < 1e-5
        assert not c.transfer_attributes(source, i, apply=True)["uv0"]
    reopen(c, folder)


def cage_slots(c, folder):
    """The finished cage has one material: its polygons cannot keep the slots of the original."""
    target = c.invoke("mesh.add", type="sphere", segments=32, rings=16)["id"]
    cage = c.invoke("mesh.create", name="cage", positions=[[x, y, .6] for y in (-.1, .1) for x in (-.2, 0, .2)],
                    indices=[0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4], face_sizes=[4, 4], face_materials=[0, 1],
                    materials=[{"name": "A"}, {"name": "B"}])["id"]
    c.invoke("retopo.start", target=target, cage=cage)
    c.invoke("retopo.finish")
    reopen(c, folder)


def sculpt_levels(c, folder):
    """Going down a level and back up keeps the fine weights and zones."""
    i = c.invoke("mesh.create", name="Card", **grid(8))["id"]
    c.invoke("mesh.subdivide", id=i)
    c.invoke("mesh.subdivide", id=i)
    root = c.invoke("rig.bone_add", id=i, name="a", head=[-.5, 0, 0], tail=[0, 0, 0])["bone"]
    tip = c.invoke("rig.bone_add", id=i, name="b", head=[0, 0, 0], tail=[.5, 0, 0], parent=root)["bone"]
    c.invoke("rig.bind", id=i)
    positions = c.invoke("mesh.read", id=i)["positions"]
    line = [k for k, p in enumerate(positions) if abs(p[0] + .09375) < .001]
    assert line
    c.invoke("rig.weights_set", id=i, vertices=[{"vertex": k, "weights": [tip, 1.]} for k in line])
    c.invoke("mesh.stroke", id=i, brush="mask", radius=.03, strength=1, dabs=[{"center": [.1, .1, 0]}])
    c.invoke("mesh.zone.store", id=i, name="nose")

    def painted():
        rows = c.invoke("rig.weights_read", id=i, offset=0, limit=8192)["weights"]
        return rows, c.invoke("mesh.zone.list", id=i)["zones"]
    before = painted()
    c.invoke("mesh.sculpt_level", id=i, level=0)
    c.invoke("mesh.sculpt_level", id=i, level=2)
    assert painted() == before
    reopen(c, folder)


def inherited_groups(c, folder):
    """What replaces a hidden source stays in its group."""
    body = c.invoke("mesh.add", type="sphere", segments=24, rings=16)["id"]
    c.invoke("mesh.bake", id=body)
    c.invoke("group.set", ids=[body], group="Set")
    c.invoke("mesh.organic", id=body, mode="inflate", min=[-1, -1, 0], max=[1, 1, 1], amount_cm=5, apply=True)
    c.invoke("mesh.reconstruct_volume", id=body, resolution=32, apply=True)
    assert len(objects(c)) == 3 and {o.get("group") for o in objects(c).values()} == {"Set"}
    reopen(c, folder)


def bundled_images(c, folder):
    """Save as copies the bundled images, whatever their extension."""
    one, two = folder / "one", folder / "two"
    for extension in (".png", ".PNG"):
        c.invoke("scene.new", discard_changes=True)
        i = c.invoke("mesh.add", type="plane", segments=1)["id"]
        image = png(folder / f"image{extension}", (200, 30, 30))
        c.invoke("material.shaderixel_textures", id=i, maps={"base_color": image})
        for target in (one, two):
            target.mkdir(exist_ok=True)
            c.invoke("scene.save", path=str(target / "p.meshshade"), bundle_textures=target == one)
            c.invoke("scene.open", path=str(target / "p.meshshade"))
        file = Path(objects(c)[i]["material"]["textures"]["base_color"])
        assert two in file.parents and file.is_file(), file


def long_names(c, folder):
    """Schemas count characters, files count bytes."""
    name = "é口" * 24
    i = c.invoke("mesh.create", name=name, **grid(4))["id"]
    c.invoke("mesh.stroke", id=i, brush="mask", radius=.2, strength=1, dabs=[{"center": [0, 0, 0]}])
    c.invoke("mesh.zone.store", id=i, name=name)
    c.invoke("mesh.clear_mask", id=i)
    c.invoke("mesh.morph.edit", id=i, name=name)
    c.invoke("mesh.stroke", id=i, brush="inflate", radius=.2, strength=.1, dabs=[{"center": [0, 0, 0]}])
    c.invoke("mesh.morph.edit", id=i)
    c.invoke("material.add", id=i, name=name)
    c.invoke("group.set", ids=[i], group=f"{name}/{name}")
    c.invoke("rig.bone_add", id=i, name=name[:24], head=[-.5, 0, 0], tail=[0, 0, 0])
    reopen(c, folder)
    assert [z["name"] for z in c.invoke("mesh.zone.list", id=i)["zones"]] == [name]


def documented_bounds(c, folder):
    """The smallest and largest value a schema names are valid themselves."""
    i = c.invoke("mesh.add", type="box", dimensions=[1, 1, .001])["id"]
    c.invoke("object.transform", id=i, scale=[1, 1, .001])
    c.invoke("view.set", distance=.15, pitch=-1.53)
    reopen(c, folder)


def thin_spike(c, folder):
    """A dense surface is sampled, which must not hide a spike that pierces its neighbour."""
    def slab(cells, low, high):
        bottom, top = grid(cells), grid(cells)
        count, width = len(top["positions"]), cells + 1
        for p in bottom["positions"]:
            p[2] = low(p[0], p[1])
        for p in top["positions"]:
            p[2] = high
        down = [bottom["indices"][i + k] for i in range(0, len(bottom["indices"]), 3) for k in (0, 2, 1)]
        ring = [k for k in range(cells)] + [k * width + cells for k in range(cells)] + \
               [cells * width + cells - k for k in range(cells)] + [(cells - k) * width for k in range(cells)]
        sides = [v for a, b in zip(ring, ring[1:] + ring[:1]) for v in (a, b, b + count, a, b + count, a + count)]
        return dict(positions=bottom["positions"] + top["positions"], indices=down + [i + count for i in top["indices"]] + sides)
    c.invoke("mesh.create", name="ground", **slab(150, lambda x, y: -.2, 0))
    c.invoke("mesh.create", name="spiked", **slab(150, lambda x, y: -.05 if math.hypot(x - .31, y + .27) < .005 else 0, .2))
    r = c.invoke("scene.check_contacts", max_overlap=.001)
    assert r["issue_counts"] == {"overlap": 1} and abs(r["contacts"][0]["depth_m"] - .05) < .001, r


def coarse_volume(c, folder):
    """A box whose size is a whole number of cells filled the views one cell too far."""
    for size in (.8, 1., 1.7):
        i = c.invoke("mesh.add", type="box", dimensions=[size] * 3)["id"]
        for resolution in (16, 33, 48):
            r = c.invoke("mesh.reconstruct_volume", id=i, resolution=resolution, smooth=0)
            assert max(r["grid"]) <= resolution + 16
    assert c.process.poll() is None


def seam_step(mesh, limit=50.):
    """Largest angle between the normals of vertices at one point, in degrees. Hard edges, above the limit, do not count."""
    found, worst = {}, 0.
    for p, n in zip(mesh["positions"], mesh["normals"]):
        for other in found.setdefault(tuple(round(v, 5) for v in p), []):
            angle = math.degrees(math.acos(max(-1, min(1, sum(a * b for a, b in zip(n, other))))))
            if angle < limit:
                worst = max(worst, angle)
        found[tuple(round(v, 5) for v in p)].append(n)
    return worst


def smooth_seams(c, folder):
    """A UV seam splits vertices, not the shading."""
    shape = {"id": 1, "op": "primitive", "params": {"type": "sphere", "dimensions": [1, 1, 1], "segments": 16, "rings": 8}}
    turn = {"id": 2, "op": "transform", "inputs": [1], "params": {"offset": [0, 0, 1], "rotation": [0, 0, 30], "scale": [1, 2, 1]}}
    graph = c.invoke("graph.set", graph={"nodes": [shape, turn], "output": 2})["id"]
    cable = c.invoke("mesh.cable", length=2, radius=.2, sag=.2, sides=12)["id"]
    ball = c.invoke("mesh.add", type="sphere", segments=16, rings=8)["id"]
    c.invoke("modifier.add", id=ball, type="weld", parameters={"distance": .001})
    for i in (graph, cable, ball):
        step = seam_step(c.invoke("mesh.read", id=i, evaluated=True))
        assert step < 1, (i, step)


def reopened_shading(c, folder):
    """A project kept as text lost its smooth seams, and a baked cone turned its normals by up to 63 degrees."""
    kinds = ("sphere", "cone", "cylinder", "torus")
    ids = [c.invoke("mesh.add", type=kind, segments=24, rings=12)["id"] for kind in kinds]
    for i in ids:
        c.invoke("mesh.bake", id=i)
    ids.append(c.invoke("mesh.cable", length=2, radius=.2, sag=.2)["id"])
    ids.append(c.invoke("mesh.add", type="sphere", segments=24, rings=12)["id"])
    c.invoke("mesh.stroke", id=ids[-1], brush="inflate", radius=.6, strength=.05, dabs=[{"center": [.5, 0, 0]}])
    c.invoke("modifier.add", id=ids[0], type="displace", parameters={"amplitude": .1})  # It moves vertices along their normals.
    before = [[c.invoke("mesh.read", id=i, evaluated=e) for e in (False, True)] for i in ids]
    for binary in (False, True):
        path = str(folder / f"shading-{binary}.meshshade")
        c.invoke("scene.save", path=path, binary=binary)
        c.invoke("scene.open", path=path, discard_changes=True)
        for i, states in zip(ids, before):
            for evaluated, old in enumerate(states):
                new = c.invoke("mesh.read", id=i, evaluated=bool(evaluated))
                assert new["indices"] == old["indices"] and new["positions"] == old["positions"], (binary, i)
                worst = min(sum(a * b for a, b in zip(*pair)) for pair in zip(new["normals"], old["normals"]))
                assert worst > .9999, (binary, i, worst)
    # They stay computed: an edit updates them.
    c.invoke("mesh.stroke", id=ids[0], brush="inflate", radius=.6, strength=.05, dabs=[{"center": [.5, 0, 0]}])


def decal_shading(c, folder):
    """A projected decal is as smooth as the surface below it, whatever its own scale."""
    ball = c.invoke("mesh.add", type="sphere", segments=24, rings=12, position=[0, 0, 0])["id"]
    centre = objects(c)[ball]["position"]
    i = c.invoke("decal.project", target=ball, path=png(folder / "a.png", (200, 40, 30)), dimensions=[.7, .7, .8], angle=85,
                 rotation=[90, 0, 0], position=[centre[0], centre[1] - .4, centre[2]])["id"]
    for scale in ([1, 1, 1], [.8, 1.1, 1]):
        c.invoke("object.transform", id=i, scale=scale)
        mesh = c.invoke("mesh.read", id=i)
        assert len(mesh["indices"]) > 100 and seam_step(mesh, 181) < 1, (scale, seam_step(mesh, 181))
        for p, n in zip(mesh["positions"], mesh["normals"]):
            # Local axes: x stays, y is world z, z is world -y. The centre of the ball lies .4 behind the projector.
            point = [p[0] * scale[0], p[1] * scale[1], p[2] * scale[2] + .4]
            facing = [n[0] / scale[0], n[1] / scale[1], n[2] / scale[2]]
            along = sum(a * b for a, b in zip(point, facing)) / math.hypot(*point) / math.hypot(*facing)
            assert along > .99, (scale, p, n, along)
    reopen(c, folder)


def face_check_without_zones(c, folder):
    """A check that measured nothing has not passed."""
    r = c.invoke("mesh.face.check", id=c.invoke("mesh.add", type="box")["id"])
    assert not r["checks"] and not r["expressions"] and r["skipped"] and not r["passed"], r


TESTS = [architecture_edit, linked_slots, neighbour_projects, unwrapped_quads, exported_images, file_errors, contact_paint,
         lone_vertex_morph, decal_objects, second_uv, cage_slots, sculpt_levels, inherited_groups, bundled_images, long_names,
         documented_bounds, thin_spike, coarse_volume, smooth_seams, reopened_shading,
         decal_shading, face_check_without_zones]


def main():
    failures = 0
    selected = set(sys.argv[2:])
    for test in TESTS:
        if selected and test.__name__ not in selected:
            continue
        started = time.perf_counter()
        try:
            with tempfile.TemporaryDirectory() as folder, Client(sys.argv[1]) as c:
                test(c, Path(folder))
            print(json.dumps({"test": test.__name__, "seconds": round(time.perf_counter() - started, 2)}), flush=True)
        except Exception as error:
            failures += 1
            print(f"FAILED {test.__name__}: {type(error).__name__}: {error}", flush=True)
            if selected:
                raise
    raise SystemExit(bool(failures))


if __name__ == "__main__":
    main()
