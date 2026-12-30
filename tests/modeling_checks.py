# SPDX-License-Identifier: GPL-3.0-or-later
"""Defects met in production: solid cuts, bevels, erosion, unwrapping, moving parts, bakes, relief, Unreal packages and messages."""

import json
import math
import os
from pathlib import Path
import random
import struct
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def near(a, b, tolerance=1e-4):
    if isinstance(a, (list, tuple)):
        return len(a) == len(b) and all(near(x, y, tolerance) for x, y in zip(a, b))
    return abs(a - b) <= tolerance


def refused(call, *words, **arguments):
    try:
        call(**arguments)
    except MeshShadeError as error:
        assert all(word.lower() in str(error).lower() for word in words), str(error)
        return error
    raise AssertionError(f"Expected a refusal for {arguments}")


def box(call, size, position=(0, 0, 0), **options):
    return call("mesh.add", type="box", dimensions=list(size), position=list(position), **options)["id"]


def gltf(path):
    data = Path(path).read_bytes()
    return json.loads(data[20:20 + struct.unpack("<I", data[12:16])[0]])


def image(path, color, size=16):
    """Write a plain PNG without any image library."""
    import zlib

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    gray = isinstance(color, int)
    row = b"\0" + (bytes([color]) if gray else bytes(color)) * size
    header = struct.pack(">IIBBBBB", size, size, 8, 0 if gray else 2, 0, 0, 0)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(row * size)) + chunk(b"IEND", b""))
    return str(path)


def cuts(call):
    # Solids whose faces are nearly in the same plane, then nearly the same edge, over many scales of error.
    for gap in (0, 1e-7, 1e-6, 1e-5, 1e-4):
        base = box(call, [1, 1, 1])
        other = box(call, [1, 1, 1], [1 - gap, gap, 0])
        call("mesh.boolean", id=base, operands=[other], mode="union", operand_action="remove")
        joined = call("mesh.measure", id=base)
        assert joined["closed"], gap
        assert near(joined["volume"], 2, 3e-3), (gap, joined["volume"])
        slot = box(call, [.25, 2, .25], [0, 0, .375 + gap])
        call("mesh.boolean", id=base, operands=[slot], mode="difference", operand_action="remove")
        opened = call("mesh.measure", id=base)
        assert opened["closed"] and near(opened["volume"], joined["volume"] - .0625, 3e-3), (gap, opened["volume"])
        call("object.remove", id=base)

    # A long chain of turned parts on the same solid must not break down on the way.
    draw = random.Random(11)
    hull = box(call, [2, 2, .5])
    volume = 2.
    for step in range(12):
        angle = draw.uniform(0, 360)
        part = call("mesh.add", type="box" if step % 3 else "cylinder", dimensions=[.2, .2, 1],
                    position=[draw.uniform(-.8, .8), draw.uniform(-.8, .8), 0])["id"]
        call("object.transform", id=part, rotation=[0, 0, angle])
        call("mesh.boolean", id=hull, operands=[part], mode="difference", operand_action="remove")
        state = call("mesh.measure", id=hull)
        assert state["closed"] and state["volume"] < volume + 1e-6, (step, state["volume"], volume)
        volume = state["volume"]
    checks = call("mesh.analyze_topology", id=hull, intersections=True)["welded"]["checks"]
    assert {"openings", "non_manifold_edges", "self_intersections", "winding"} <= set(checks["passed"]), checks


def bevels(call):
    # Thin plate: the radius cannot fit. The result says where, or refuses when asked to.
    plate = box(call, [1, 1, .02])
    result = call("mesh.bevel", id=plate, radius=.05)
    assert result["clamped"] and result["radius"] <= .0101 and result["reduced"], result
    assert call("mesh.measure", id=plate)["closed"]
    refused(call, "radius", tool="mesh.bevel", id=box(call, [1, 1, .02]), radius=.05, clamp=False)
    # The lower edges stay sharp.
    crate = box(call, [1, 1, 1])
    result = call("mesh.bevel", id=crate, radius=.05, protect_boxes=[{"min": [-1, -1, -.51], "max": [1, 1, -.49]}])
    assert result["protected_edges"] >= 4 and not result["clamped"]
    low = [p for p in call("mesh.read", id=crate)["positions"] if p[2] < -.4999]
    assert near(max(p[0] for p in low), .5) and call("mesh.measure", id=crate)["closed"]


def surface(count, size):
    """Six welded grids forming a closed box."""
    points, triangles, known = [], [], {}

    def corner(p):
        key = tuple(round(x, 6) for x in p)
        if key not in known:
            known[key] = len(points)
            points.append(list(key))
        return known[key]
    for axis in range(3):
        for side in (0, 1):
            for i in range(count):
                for j in range(count):
                    quad = []
                    for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
                        p = [0, 0, 0]
                        p[axis] = side * size[axis]
                        p[(axis + 1) % 3] = (i + a) / count * size[(axis + 1) % 3]
                        p[(axis + 2) % 3] = (j + b) / count * size[(axis + 2) % 3]
                        quad.append(corner(p))
                    if not side:
                        quad.reverse()
                    triangles += [quad[0], quad[1], quad[2], quad[0], quad[2], quad[3]]
    return points, triangles


def erosion(call):
    points, triangles = surface(40, (1.2, .6, .5))
    stone = call("mesh.create", name="Stone", positions=points, indices=triangles)["id"]
    moves = {}
    for chips in (0, 1):
        result = call("mesh.organic", id=stone, mode="erode", min=[-1, -1, -1], max=[2, 2, 2], amount_cm=1.2, max_move_cm=4,
                      wavelength=.25, seed=3, chips=chips, apply=True)
        assert result["valid"], result
        state = call("mesh.analyze_topology", id=result["id"], intersections=True)["welded"]
        assert state["self_intersections"] == 0, (chips, state["self_intersections"])
        moves[chips] = call("mesh.read", id=result["id"])["positions"]
    assert any(not near(a, b, 1e-3) for a, b in zip(moves[0], moves[1]))
    # A copy and a reversed copy of the same triangle are counted apart.
    twice = call("mesh.create", name="twice", positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]],
                 indices=[0, 1, 2, 0, 2, 3, 0, 1, 2, 2, 1, 0])["id"]
    state = call("mesh.analyze_topology", id=twice)["welded"]
    assert state["duplicate_triangles"] == 1 and state["opposite_triangles"] == 1


def unwrapping(call):
    part = box(call, [1.2, .8, .3])
    call("mesh.bevel", id=part, radius=.03, segments=3)
    for x in (-.4, 0, .4):
        hole = call("mesh.add", type="cylinder", dimensions=[.2, .2, .6], position=[x, .1, 0])["id"]
        call("mesh.boolean", id=part, operands=[hole], mode="difference", operand_action="remove")
    islands = {}
    for join in (False, True):
        islands[join] = call("mesh.unwrap", id=part, join=join)["unwrap"]["charts"]
        layout = call("mesh.analyze_topology", id=part, uv_overlaps=True)["welded"]
        assert layout["uv_overlap_pairs"] == 0, (join, layout["uv_overlap_pairs"])
    assert islands[True] < islands[False], islands
    # A lightmap channel leaves the textured one untouched.
    before = call("mesh.read", id=part)["uv"]
    call("mesh.unwrap", id=part, channel="uv1")
    after = call("mesh.read", id=part)
    assert after["uv1"] and sorted(map(tuple, after["uv"]))[:50] == sorted(map(tuple, before))[:50]


def moving_parts(call):
    hull = box(call, [1, 1, 1])
    hatch = box(call, [.4, .4, .05], [0, 0, .5 + .025 + .004])
    report = lambda **options: call("scene.check_contacts", **options)
    assert not report()["ok"]                                            # A fixed part this far away floats.
    assert report(moving=[dict(id=hatch, min_clearance=.003, max_clearance=.006)])["ok"]
    assert "clearance" in report(moving=[dict(id=hatch, min_clearance=.005)])["issue_counts"]
    assert "floating" in report(moving=[dict(id=hatch, min_clearance=.001, max_clearance=.002)])["issue_counts"]
    call("object.transform", id=hatch, position=[0, 0, .52])
    assert "blocked" in report(moving=[dict(id=hatch, min_clearance=.003)])["issue_counts"]
    assert report(moving=[dict(id=hatch, min_clearance=.003)], allow=[[hull, hatch]])["ok"]
    refused(call, "object id", "group", tool="scene.check_contacts", moving=[dict(min_clearance=1)])


def bakes(call, directory):
    crate = box(call, [1, 1, 1])
    call("mesh.bevel", id=crate, radius=.02, segments=2)
    call("mesh.unwrap", id=crate)
    bake = lambda name, **options: call("material.shaderixel_bake", path=str(directory / name), resolution=256, rays=4, attach=False, **options)
    first = bake("first.png", id=crate)
    small = bake("small.png", id=crate, edge_radius=.02)
    assert near(small["edge_radius"], .02) and first["edge_radius"] > .05
    assert (directory / "first.png").read_bytes() != (directory / "small.png").read_bytes()
    # Tiled UV0 is refused with an explanation. The same layout in UV1 gives the same image.
    mesh = call("mesh.read", id=crate)
    tiled = call("mesh.create", name="tiled", positions=mesh["positions"], normals=mesh["normals"], indices=mesh["indices"],
                 uv=[[u * 3 - 1, v * 3] for u, v in mesh["uv"]], uv1=mesh["uv"])["id"]
    refused(call, "uv1", tool="material.shaderixel_bake", id=tiled, path=str(directory / "tiled.png"), resolution=256)
    second = bake("second.png", id=tiled, channel="uv1", edge_radius=first["edge_radius"], ao_distance=first["ao_distance"])
    assert not second["attached"] and (directory / "second.png").read_bytes() == (directory / "first.png").read_bytes()
    refused(call, "uv1", tool="material.shaderixel_bake", id=tiled, path=str(directory / "x.png"), resolution=256, channel="uv1", attach=True)


def relief(call, directory):
    maps = {"BaseColor": image(directory / "Wall_BC.png", (120, 110, 100)), "Normal": image(directory / "Wall_N.png", (128, 128, 255)),
            "ORM": image(directory / "Wall_ORM.png", (255, 128, 0)), "Height": image(directory / "Wall_Height.png", 200)}
    profile = {"format": "shaderixel-material", "version": 1, "normalConvention": "OpenGL",
               "textures": [{"role": role, "file": Path(file).name} for role, file in maps.items()],
               "pom": {"enabled": True, "scale": .02, "minSteps": 6, "maxSteps": 20}}
    (directory / "Wall.sxmat.json").write_text(json.dumps(profile), encoding="utf-8")
    wanted = {"depth": .02, "min_steps": 6, "max_steps": 20}

    def same(parallax):
        return parallax and near(parallax["depth"], .02) and parallax["min_steps"] == 6 and parallax["max_steps"] == 20
    wall = box(call, [1, 1, 1])
    call("mesh.unwrap", id=wall)
    material = call("material.shaderixel_import", id=wall, path=str(directory / "Wall.sxmat.json"))["material"]
    assert same(material["parallax"]) and Path(material["textures"]["height"]).name == "Wall_Height.png", material
    assert call("material.audit")["ok"]

    # The same images without their relief are reported with the call that repairs them.
    bare = box(call, [1, 1, 1], [3, 0, 0])
    call("mesh.unwrap", id=bare)
    call("material.shaderixel_textures", id=bare, maps={"base_color": maps["BaseColor"], "normal": maps["Normal"], "orm": maps["ORM"]})
    audit = call.client.audit_materials()
    assert audit["issue_counts"].get("relief_not_loaded") == 1, audit["issue_counts"]
    fix = next(i["fix"] for slot in audit["slots"] for i in slot["issues"] if i["kind"] == "relief_not_loaded")
    call(fix["tool"], **fix["arguments"])
    assert call("material.audit")["ok"]

    # A GLB file carries the relief, and gives it back.
    path = directory / "wall.glb"
    exported = call("mesh.export", path=str(path), ids=[wall], tangents=True)
    assert any("parallax" in text for text in exported["warnings"])
    document = gltf(path)
    stored = document["materials"][0]["extras"]["MeshShade"]["relief"]
    assert near(stored["depth"], wanted["depth"]) and "texture" in stored
    assert all("TANGENT" in p["attributes"] for m in document["meshes"] for p in m["primitives"])
    assert any("parallax" in text for text in call("mesh.export", path=str(directory / "wall.obj"), ids=[wall])["warnings"])


def packages(call, directory):
    ball = call("mesh.add", type="sphere", dimensions=[1, 1, 1])["id"]
    mesh = call("mesh.read", id=ball)
    faces = len(mesh["indices"]) // 3
    asset = call("mesh.create", name="asset", positions=mesh["positions"], normals=mesh["normals"], uv=mesh["uv"], indices=mesh["indices"],
                 materials=[dict(name="Painted"), dict(name="Bare")], face_materials=[int(i > faces // 2) for i in range(faces)],
                 colors=[[1, .5, .25, 1]] * len(mesh["positions"]))["id"]
    refused(call, "SM_", tool="unreal.prepare", id=asset, workspace=str(directory), name="asset")
    call("mesh.unwrap", id=asset)
    package = call("unreal.prepare", id=asset, workspace=str(directory), name="SM_Asset", ratios=[.4])
    assert package["valid"] and package["vertex_colors"] and package["lightmap_source"] == "generated", package
    assert len(package["levels"]) == 2
    document = gltf(Path(package["output"]).parent / package["levels"][0]["file"])
    assert [m["name"] for m in document["materials"]] == ["Painted", "Bare"]
    for part in document["meshes"][0]["primitives"]:
        assert {"COLOR_0", "TANGENT", "TEXCOORD_0", "TEXCOORD_1"} <= set(part["attributes"]), part["attributes"]
    refused(call, "slot", "Bare", tool="unreal.prepare", id=asset, workspace=str(directory), name="SM_Full", profile="full", ratios=[])
    call("mesh.unwrap", id=asset, channel="uv1")
    assert call("unreal.prepare", id=asset, workspace=str(directory), name="SM_Own", ratios=[])["lightmap_source"] == "authored"
    # Overlapping islands are named. They pass once they are declared as intended.
    mesh = call("mesh.read", id=asset)
    folded = call("mesh.create", name="folded", positions=mesh["positions"], normals=mesh["normals"], indices=mesh["indices"],
                  uv=[[abs(u - .5), v] for u, v in mesh["uv"]])["id"]
    held = call("unreal.prepare", id=folded, workspace=str(directory), name="SM_Folded", ratios=[])
    assert not held["valid"] and "uv_overlap_pairs" in held["levels"][0]["message"]
    assert call("unreal.prepare", id=folded, workspace=str(directory), name="SM_Mirror", ratios=[], accept=["uv_overlap_pairs"])["valid"]
    plain = call("mesh.create", name="plain", positions=mesh["positions"], indices=mesh["indices"])["id"]
    refused(call, "UV0", "mesh.unwrap", tool="unreal.prepare", id=plain, workspace=str(directory), name="SM_Plain")


def files(call, directory):
    refused(call, "absent.meshshade", tool="scene.open", path=str(directory / "absent.meshshade"), discard_changes=True)
    (directory / "cut.meshshade").write_text('{"a":', encoding="utf-8")
    refused(call, "cut.meshshade", tool="scene.open", path=str(directory / "cut.meshshade"), discard_changes=True)
    # Layer names follow a save, a duplicate and a reload.
    names = {"uv": "Paint", "colors": "Dirt"}
    sheet = call("mesh.create", name="sheet", positions=[[0, 0, 0], [1, 0, 0], [0, 1, 0]], indices=[0, 1, 2],
                 uv=[[0, 0], [1, 0], [0, 1]], colors=[[1, .5, .25, 1]] * 3, layer_names=names)["id"]
    path = str(directory / "names.meshshade")
    call("scene.save", path=path)
    call("scene.open", path=path, discard_changes=True)
    call("object.duplicate", id=sheet)
    objects = call("scene.inspect")["objects"]
    assert len(objects) == 2 and all(o["layer_names"] == names for o in objects), [o.get("layer_names") for o in objects]


def messages(call):
    tools = {tool["name"]: tool for tool in call.client.describe()}
    undocumented = [f"{name}.{key}" for name, tool in tools.items() for key, value in tool["inputSchema"].get("properties", {}).items()
                    if not value.get("description")]
    assert not undocumented, undocumented
    crate = box(call, [1, 1, 1])
    refused(call, "0.001", "0.005", "2500", tool="view.set", distance=.001)
    refused(call, "sphere", "torus", tool="mesh.add", type="cubes")
    refused(call, "position", tool="mesh.add", type="box", postion=[0, 0, 0])
    refused(call, "radius", "segments", tool="mesh.bevel", id=crate, radius=.01, xyz=1)
    refused(call, "accepted 3", tool="mesh.add", type="box", position=[0, 0])
    refused(call, "expected array", tool="mesh.add", type="box", position="top")
    refused(call, "type", "shape", tool="mesh.add")
    refused(call, "normal", "1", tool="mesh.create", name="n", positions=[[0, 0, 0], [1, 0, 0], [0, 1, 0]], indices=[0, 1, 2],
            normals=[[0, 0, 1], [0, 0, 0], [0, 0, 1]])
    call("view.set", distance=.01)


def main():
    executable = sys.argv[1]
    os.environ["MESHSHADE_BLENDER"] = str(Path(__file__).with_name("no-blender.exe"))
    failures = []
    with tempfile.TemporaryDirectory() as temporary:
        def guarded(run, *extra):
            def call(tool, **arguments):
                return client.invoke(tool, **arguments)
            try:
                with Client(executable) as client:
                    call.client = client
                    run(call, *extra)
            except BaseException as error:  # Report every scenario, not only the first failure.
                failures.append((run.__name__, error))

        threads = []
        for run in (cuts, bevels, erosion, unwrapping, moving_parts, messages):
            threads.append(threading.Thread(target=guarded, args=(run,)))
        for run in (bakes, relief, packages, files):
            directory = Path(temporary) / run.__name__
            directory.mkdir()
            threads.append(threading.Thread(target=guarded, args=(run, directory)))
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
    import traceback
    for name, error in failures:
        print(f"-- {name}")
        traceback.print_exception(error)
    if failures:
        raise SystemExit(1)
    print("modeling checks: ok")


if __name__ == "__main__":
    main()
