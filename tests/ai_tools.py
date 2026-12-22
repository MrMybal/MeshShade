# SPDX-License-Identifier: GPL-3.0-or-later
"""Native tools that automated clients rely on: measurements, booleans, groups, batches and exchange."""

from collections import Counter
import json
import math
import os
from pathlib import Path
import struct
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def near(a, b, tolerance=1e-4):
    if isinstance(a, (list, tuple)):
        return len(a) == len(b) and all(near(x, y, tolerance) for x, y in zip(a, b))
    return math.isclose(a, b, rel_tol=tolerance, abs_tol=tolerance)


def refused(call, *words, **arguments):
    try:
        call(**arguments)
    except MeshShadeError as error:
        assert all(word.lower() in str(error).lower() for word in words), str(error)
        return error
    raise AssertionError(f"Expected a refusal for {arguments}")


def open_edges(mesh):
    """Independent closure check on exact positions."""
    points = [tuple(p) for p in mesh["positions"]]
    edges = Counter()
    for i in range(0, len(mesh["indices"]), 3):
        a, b, c = (points[j] for j in mesh["indices"][i:i + 3])
        for edge in ((a, b), (b, c), (c, a)):
            edges[edge] += 1
    return sum(1 for (a, b), n in edges.items() if edges[(b, a)] != n)


def measurements(call):
    box = call("mesh.add", type="box", dimensions=[2, 1, .5], position=[0, 0, .25])
    assert near(box["measure"]["size"], [2, 1, .5]) and near(box["measure"]["volume"], 1) and box["measure"]["closed"]
    assert near(box["measure"]["min"], [-1, -.5, 0]) and near(box["measure"]["area"], 7)
    turned = call("object.transform", id=box["id"], rotation=[0, 0, 90], scale=[1, 1, 2])
    assert near(turned["measure"]["size"], [1, 2, 1]) and near(turned["measure"]["volume"], 2)
    sheet = call("mesh.create", name="Sheet", positions=[[0, 0, 0], [3, 0, 0], [3, 2, 0], [0, 2, 0]], indices=[0, 1, 2, 0, 2, 3])
    assert near(sheet["dimensions"], [3, 2, 0]) and sheet["measure"]["open_edges"] == 4 and not sheet["measure"]["closed"]
    # The reply must describe the mesh after modifiers, not the one before.
    call("mesh.add", type="box", position=[8, 0, 0])
    other = call("scene.inspect")["selected"]
    relation = call("mesh.measure", id=box["id"], other=other)["other"]
    assert near(relation["gap"][0], 7) and not relation["bounds_overlap"]


def primitives(call):
    for kind, segments, rings in (("sphere", 12, 6), ("cylinder", 9, None), ("cone", 7, None), ("torus", 16, 8),
                                  ("knot", 40, 6), ("box", 2, None), ("plane", 3, None)):
        fine = call("mesh.add", type=kind)
        detail = {"segments": segments, **({"rings": rings} if rings else {})}
        light = call("mesh.add", type=kind, **detail)
        assert light["triangles"] < fine["triangles"] or kind == "box", kind
        if kind != "plane":
            assert light["measure"]["closed"] and open_edges(call("mesh.read", id=light["id"])) == 0, kind
        resized = call("object.transform", id=light["id"], dimensions=[2, 2, 2])
        assert resized["triangles"] == light["triangles"] and resized["segments"] == segments
        assert call("object.transform", id=light["id"], segments=0, rings=0)["triangles"] == fine["triangles"]
    sphere = call("mesh.add", type="sphere", segments=16, rings=8)
    mesh = call("mesh.read", id=sphere["id"])
    for i in range(0, len(mesh["indices"]), 3):
        u = [mesh["uv"][j][0] for j in mesh["indices"][i:i + 3]]
        assert max(u) - min(u) < .5, "A sphere triangle wraps across the whole texture"
    refused(lambda **a: call("mesh.add", **a), "segments", type="cylinder", segments=2)


def booleans(call):
    def add(kind, dimensions, position, **extra):
        return call("mesh.add", type=kind, dimensions=dimensions, position=position, **extra)["id"]

    wall = add("box", [4, .2, 3], [0, 0, 1.5])
    door = add("box", [1, .6, 2], [0, 0, 1])
    window = add("cylinder", [.8, .8, 1], [1.4, 0, 1.8], segments=24)
    call("object.transform", id=window, rotation=[90, 0, 0])
    cut = call("mesh.boolean", id=wall, operands=[door, window], mode="difference")
    disc = 24 / 2 * math.sin(2 * math.pi / 24) * .4 ** 2
    assert near(cut["boolean"]["volume"], 4 * .2 * 3 - 1 * .2 * 2 - disc * .2, 1e-3), cut["boolean"]
    assert cut["measure"]["closed"] and near(cut["measure"]["size"], [4, .2, 3])
    mesh = call("mesh.read", id=wall)
    assert open_edges(mesh) == 0 and cut["triangles"] < 400
    visible = {o["id"]: o.get("visible", True) for o in call("scene.inspect")["objects"]}
    assert not visible[door] and not visible[window] and visible[wall]
    call("history.undo")
    state = {o["id"]: o for o in call("scene.inspect")["objects"]}
    assert state[wall]["triangles"] == 12 and state[door].get("visible", True)

    # Rotated and scaled base, material transfer and array operands.
    base = add("box", [1, 1, 1], [0, 0, 5])
    call("object.transform", id=base, rotation=[20, 30, 40], scale=[2, 1, .5])
    red = add("box", [.2, .2, 4], [-.3, 0, 5])
    call("material.set", id=red, color=[1, 0, 0], roughness=.4, metallic=0)
    call("mesh.array", id=red, count=3, step=[.3, 0, 0])
    joined = call("mesh.boolean", id=base, operands=[red], mode="union", operand_action="remove")
    assert joined["material_count"] == 2 and joined["measure"]["closed"]
    assert all(o["id"] != red for o in call("scene.inspect")["objects"])
    assert near(joined["measure"]["size"][2], 4, 1e-3)
    ball = add("sphere", [1, 1, 1], [10, 0, 0], segments=24, rings=12)
    lens = add("sphere", [1, 1, 1], [10.5, 0, 0], segments=24, rings=12)
    common = call("mesh.boolean", id=ball, operands=[lens], mode="intersection")
    assert .1 < common["boolean"]["volume"] < math.pi * 5 / 96 * 1.6 and near(common["measure"]["size"][0], .5, .02)

    sheet = add("plane", [1, 1, .01], [0, 0, 0])
    refused(lambda **a: call("mesh.boolean", **a), "mesh.measure", id=wall, operands=[sheet], mode="union")
    far = add("box", [1, 1, 1], [50, 0, 0])
    refused(lambda **a: call("mesh.boolean", **a), "overlap", id=wall, operands=[far], mode="intersection")


def shapes(call):
    vase = call("mesh.revolve", profile=[[.5, 0], [.8, .5], [.4, 1.2], [.6, 1.5]], segments=32, name="Vase")
    assert vase["measure"]["closed"] and near(vase["measure"]["size"][2], 1.5) and vase["name"] == "Vase"
    cylinder = call("mesh.revolve", profile=[[1, 2], [1, 0]], segments=256)
    assert near(cylinder["measure"]["volume"], 2 * math.pi, 1e-3)
    ring = call("mesh.revolve", profile=[[1, 0], [1.2, 0], [1.2, .1], [1, .1]], closed=True, angle=90, segments=16)
    assert ring["measure"]["closed"] and near(ring["measure"]["volume"], math.pi / 4 * (1.44 - 1) * .1, 5e-3)
    assert not call("mesh.revolve", profile=[[1, 0], [1, 1]], caps=False)["measure"]["closed"]
    for identity in (vase["id"], cylinder["id"], ring["id"]):
        mesh = call("mesh.read", id=identity)
        assert open_edges(mesh) == 0
        for i in range(0, len(mesh["indices"]), 3):
            a, b, c = mesh["indices"][i:i + 3]
            p, q, r = (mesh["positions"][j] for j in (a, b, c))
            u, v = [q[k] - p[k] for k in range(3)], [r[k] - p[k] for k in range(3)]
            face = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            for j in (a, b, c):
                assert sum(x * y for x, y in zip(face, mesh["normals"][j])) > 0, "Normals must follow the winding"
    refused(lambda **a: call("mesh.revolve", **a), "crosses", profile=[[1, 0], [2, 1], [2, 0], [1, 1]], closed=True)


def vertex_edits(call):
    box = call("mesh.add", type="box")["id"]
    top = call("mesh.select_vertices", id=box, where={"box": {"min": [-1, -1, .4], "max": [1, 1, 1]}})["vertices"]
    assert len(top) == 12
    # One index per corner is enough: the other copies of the corner have to follow.
    mesh = call("mesh.read", id=box)
    corner = next(i for i, p in enumerate(mesh["positions"]) if near(p, [.5, .5, .5]))
    moved = call("mesh.transform_vertices", id=box, vertices=[corner], operation="translate", value=[0, 0, .5])
    assert moved["measure"]["closed"] and near(moved["measure"]["size"][2], 1.5)
    assert open_edges(call("mesh.read", id=box)) == 0
    call("mesh.transform_vertices", id=box, where={"normal": [0, 0, -1]}, operation="scale", value=[.5, .5, 1])
    assert call("mesh.measure", id=box)["closed"]
    faces = call("mesh.select_faces", id=box, where={"sphere": {"center": [0, 0, -.5], "radius": .1}})["faces"]
    assert faces and len(faces) <= 2
    ball = call("mesh.add", type="sphere")["id"]
    before = call("mesh.read", id=ball)
    call("mesh.transform_vertices", id=ball, operation="rotate", value=[0, 0, 90])
    after = call("mesh.read", id=ball)
    assert all(near([-n[1], n[0], n[2]], m, 1e-3) for n, m in zip(before["normals"], after["normals"]))


def groups(call, directory):
    parts = [call("mesh.add", type="box", position=[x, 0, 0])["id"] for x in (-1, 1)]
    roof = call("mesh.add", type="cone", position=[0, 0, 2], segments=12)["id"]
    call("group.set", ids=parts, group="House")
    call("group.set", ids=[roof], group="House/Roof")
    listed = {g["group"]: g for g in call("group.list")["groups"]}
    assert set(listed["House"]["ids"]) == {*parts, roof} and listed["House/Roof"]["ids"] == [roof]
    call("group.transform", group="House", rotate=[0, 0, 90], translate=[5, 0, 0], pivot=[0, 0, 0])
    objects = {o["id"]: o for o in call("scene.inspect")["objects"]}
    assert near(objects[parts[1]]["position"], [5, 1, 0]) and near(objects[parts[1]]["rotation"], [0, 0, 90])
    call("group.transform", group="House", scale=2, pivot=[5, 0, 0])
    objects = {o["id"]: o for o in call("scene.inspect")["objects"]}
    assert near(objects[roof]["position"], [5, 0, 4]) and near(objects[roof]["measure"]["size"][2], 2)
    copies = call("group.duplicate", group="House", name="Annex", offset=[10, 0, 0], linked=True)["objects"]
    assert len(copies) == 3
    call("group.visibility", group="Annex", visible=False)
    project = directory / "Groups.meshshade"
    before = call("scene.inspect")["objects"]
    call("scene.save", path=str(project))
    call("scene.open", path=str(project))
    assert call("scene.inspect")["objects"] == before
    assert [g["group"] for g in call("group.list")["groups"]] == ["Annex", "Annex/Roof", "House", "House/Roof"]
    assert len(call("group.remove", group="Annex")["removed"]) == 3
    assert not any(o.get("group", "").startswith("Annex") for o in call("scene.inspect")["objects"])
    refused(lambda **a: call("group.set", **a), "slash", ids=[roof], group="A//B")
    return parts, roof


def batches(call):
    before = call("scene.inspect")
    result = call("scene.batch", operations=[
        {"tool": "mesh.add", "as": "wall", "arguments": {"type": "box", "dimensions": [4, .2, 3]}},
        {"tool": "mesh.add", "arguments": {"type": "box", "dimensions": [1, 1, 1]}},
        {"tool": "mesh.boolean", "arguments": {"id": "$wall.id", "operands": ["$1.id"], "mode": "difference"}},
        {"tool": "group.set", "arguments": {"ids": ["$0.id", "$1.id"], "group": "$$literal"}}])
    assert result["applied"] and result["results"][2]["measure"]["closed"] and len(result["results"][0]) <= 4
    after = call("scene.inspect")
    assert len(after["objects"]) == len(before["objects"]) + 2 and after["objects"][-1]["group"] == "$literal"
    call("history.undo")
    assert call("scene.inspect")["objects"] == before["objects"], "A batch must undo in one step"
    call("history.redo")
    call("history.undo")
    stamp = call("scene.inspect")["document_stamp"]
    error = refused(lambda **a: call("scene.batch", **a), "step 1", "nothing was applied", operations=[
        {"tool": "mesh.add", "arguments": {"type": "box"}}, {"tool": "object.remove", "arguments": {"id": 999999}}])
    assert error.code == "BatchFailed"
    refused(lambda **a: call("scene.batch", **a), "earlier step", operations=[
        {"tool": "object.remove", "arguments": {"id": "$0.id"}}])
    refused(lambda **a: call("scene.batch", **a), "inside a batch", operations=[{"tool": "history.undo"}])
    dry = call("scene.batch", dry_run=True, operations=[{"tool": "mesh.add", "arguments": {"type": "box"}}])
    assert not dry["applied"] and dry["results"][0]["triangles"] == 12
    now = call("scene.inspect")
    assert now["document_stamp"] == stamp and now["objects"] == before["objects"]


def read_glb(path):
    data = path.read_bytes()
    assert data[:4] == b"glTF" and struct.unpack_from("<I", data, 8)[0] == len(data)
    length = struct.unpack_from("<I", data, 12)[0]
    document = json.loads(data[20:20 + length])
    binary = data[28 + length:]

    def accessor(index):
        item = document["accessors"][index]
        view = document["bufferViews"][item["bufferView"]]
        kind = {5126: "f", 5123: "H", 5125: "I"}[item["componentType"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[item["type"]]
        assert view["byteOffset"] % 4 == 0
        values = struct.unpack_from(f"<{item['count'] * width}{kind}", binary, view["byteOffset"])
        return values if width == 1 else [values[i:i + width] for i in range(0, len(values), width)]
    return document, accessor


def exchange(call, directory):
    call("scene.new")
    box = call("mesh.add", type="box", dimensions=[1, 2, 3], position=[1, 2, 3])["id"]
    call("object.transform", id=box, rotation=[0, 0, 90])
    call("object.duplicate", id=box, linked=True, offset=[5, 0, 0])
    call("mesh.array", id=box, count=2, step=[0, 5, 0])
    call("group.set", ids=[box], group="Set/Parts")
    pixel = directory / "Base color.png"
    pixel.write_bytes(bytes.fromhex(
        "89504e470d0a1a0a0000000d4948445200000001000000010802000000907753de0000000c4944415408d763f8cfc0000003010100"
        "18dd8db00000000049454e44ae426082"))
    call("material.add", id=box, name="Blue", color=[0, 0, 1])
    call("material.assign", id=box, slot=1, where={"normal": [0, 0, 1]})
    call("material.shaderixel_textures", id=box, maps={"base_color": str(pixel)})
    path = directory / "native.glb"
    report = call("mesh.export", path=str(path))
    assert report["engine"] == "native" and report["nodes"] == 3 and report["images"] == 1, report
    document, accessor = read_glb(path)
    assert document["asset"]["version"] == "2.0"
    placed = [n for n in document["nodes"] if "mesh" in n]
    assert len(placed) == 3 and near(placed[0]["translation"], [1, 3, -2])
    assert near(placed[1]["translation"], [1, 3, -7]) and near(placed[0]["rotation"], [0, math.sqrt(.5), 0, math.sqrt(.5)])
    # All three nodes share one set of vertices even though their materials differ.
    positions = {p["attributes"]["POSITION"] for m in document["meshes"] for p in m["primitives"]}
    assert len(positions) == 2 and len(document["meshes"]) == 2
    parents = {document["nodes"][c]["name"]: n["name"] for n in document["nodes"] for c in n.get("children", [])}
    assert parents["Parts"] == "Set" and document["scenes"][0]["nodes"]
    for index in positions:
        values, item = accessor(index), document["accessors"][index]
        assert near(item["min"], [min(v[k] for v in values) for k in range(3)])
        assert all(abs(v[1]) <= 1.5001 and abs(v[2]) <= 1.0001 for v in values), "Expected Y-up coordinates"
    images = document["images"][0]
    view = document["bufferViews"][images["bufferView"]]
    raw = path.read_bytes()
    start = 28 + struct.unpack_from("<I", raw, 12)[0] + view["byteOffset"]
    assert raw[start:start + view["byteLength"]] == pixel.read_bytes()

    folder = directory / "obj"
    call("mesh.export", path=str(folder / "scene.obj"))
    text = (folder / "scene.obj").read_text(encoding="utf-8")
    assert "mtllib scene.mtl" in text and text.count("\no ") == 3 and "map_Kd" in (folder / "scene.mtl").read_text(encoding="utf-8")
    assert sum(len(line.split()) == 5 for line in text.splitlines() if line.startswith("f ")) == 18
    vertices = [tuple(map(float, line.split()[1:])) for line in text.splitlines() if line.startswith("v ")]
    assert near([min(v[1] for v in vertices), max(v[1] for v in vertices)], [1.5, 4.5])
    stl = directory / "print.stl"
    call("mesh.export", path=str(stl), ids=[box])
    data = stl.read_bytes()
    assert struct.unpack_from("<I", data, 80)[0] == 24 and len(data) == 84 + 50 * 24
    heights = [struct.unpack_from("<f", data, 84 + 50 * i + 12 + 12 * k + 8)[0] for i in range(24) for k in range(3)]
    assert near([min(heights), max(heights)], [1.5, 4.5]), "STL keeps Z up"
    ply = directory / "scan.ply"
    call("mesh.export", path=str(ply), group="Set")
    assert ply.read_bytes().startswith(b"ply\nformat binary_little_endian 1.0\n")
    refused(lambda **a: call("mesh.export", **a), "fbx", path=str(directory / "x.fbx"))


def unwrapping(call):
    call("scene.new")
    for arguments in ({"type": "box"}, {"type": "knot", "segments": 60, "rings": 10}, {"type": "sphere", "segments": 24}):
        source = call("mesh.add", **arguments)
        before = call("mesh.read", id=source["id"])
        result = call("mesh.unwrap", id=source["id"], resolution=512, padding=4)
        mesh = call("mesh.read", id=source["id"])
        assert result["unwrap"]["charts"] >= 1 and result["unwrap"]["coverage"] > .3, result["unwrap"]
        assert result["triangles"] == source["triangles"] and result["measure"]["closed"]
        assert mesh.get("face_sizes") == before.get("face_sizes")
        assert all(0 <= c <= 1 for uv in mesh["uv"] for c in uv)
        assert [mesh["positions"][i] for i in mesh["indices"]] == [before["positions"][i] for i in before["indices"]]
        assert near([mesh["normals"][i] for i in mesh["indices"]], [before["normals"][i] for i in before["indices"]], 1e-3)
        assert call("mesh.analyze_topology", id=source["id"], uv_overlaps=True)["welded"]["uv_overlap_pairs"] == 0
        first = mesh["uv"]
        call("mesh.unwrap", id=source["id"], channel="uv1")
        mesh = call("mesh.read", id=source["id"])
        assert len(mesh["uv1"]) == len(mesh["positions"]) and {tuple(u) for u in first} == {tuple(u) for u in mesh["uv"]}


def without_blender(call, directory):
    """scene.export_file keeps working for static files. main() hides any installed Blender."""
    part = call("mesh.add", type="box", segments=2)["id"]
    for extension in ("glb", "obj", "stl", "ply"):
        path = directory / f"static.{extension}"
        assert call("scene.export_file", path=str(path), id=part)["native"] and path.stat().st_size > 100
    refused(lambda **a: call("scene.export_file", **a), "blender", "mesh.export", path=str(directory / "static.fbx"))
    assert not (directory / "static.fbx").exists()


def helpers(call, directory, client):
    """The Python shortcuts documented in the manual."""
    result = client.batch([
        ["mesh.add", {"type": "box", "dimensions": [2, 1, .5]}, "base"],
        ["mesh.add", {"type": "cylinder", "dimensions": [.4, .4, 2], "segments": 48}, "hole"],
        {"tool": "group.set", "arguments": {"ids": ["$base.id"], "group": "Bracket"}}])
    assert len(result["results"]) == 3
    base, hole = [o["id"] for o in call("scene.inspect")["objects"]]
    client.combine(base, hole, "difference", operand_action="remove")
    assert client.measure(base)["closed"] and .93 < client.measure(base)["volume"] < .94
    vase = client.revolve([[.5, 0], [.7, .5], [.4, 1]])
    assert client.measure(vase, base)["other"]["id"] == base
    client.unwrap(vase, channel="uv1")
    client.group("Decor", [vase])
    client.export(directory / "helpers.glb", [base, vase])
    assert read_glb(directory / "helpers.glb")


def main():
    executable = sys.argv[1]
    os.environ["MESHSHADE_BLENDER"] = str(Path(__file__).with_name("no-blender.exe"))
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)

        def scenario(run, *extra):
            with Client(executable) as client:
                if run is helpers:
                    extra += (client,)
                run(lambda tool, **arguments: client.invoke(tool, **arguments), *extra)

        failures = []

        def guarded(run, *extra):
            try:
                scenario(run, *extra)
            except BaseException as error:  # Report every scenario, not only the first failure.
                failures.append((run.__name__, error))

        threads = [threading.Thread(target=guarded, args=arguments) for arguments in (
            (measurements,), (primitives,), (booleans,), (shapes,), (vertex_edits,), (groups, directory),
            (batches,), (exchange, directory), (unwrapping,), (without_blender, directory), (helpers, directory))]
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
    print("ai tools: ok")


if __name__ == "__main__":
    main()
