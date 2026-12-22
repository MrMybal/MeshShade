# SPDX-License-Identifier: GPL-3.0-or-later
"""Contacts between placed parts, supports, located defects, texture stretching and material borders."""

import json
import math
import os
from pathlib import Path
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
        return
    raise AssertionError(f"Expected a refusal for {arguments}")


def box(call, size, position, **options):
    return call("mesh.add", type="box", dimensions=size, position=position, **options)["id"]


def kinds(report):
    return sorted(issue["kind"] for issue in report["issues"])


def grid(call, name, height, count=20, size=1., slot=None, uv=None):
    """An open sheet with one diagonal per cell."""
    n = count + 1
    step = size / count
    points = [[i * step, j * step, height(i * step, j * step)] for j in range(n) for i in range(n)]
    indices, slots = [], []
    for j in range(count):
        for i in range(count):
            a = j * n + i
            for k, triangle in enumerate(((a, a + 1, a + n + 1), (a, a + n + 1, a + n))):
                indices += triangle
                if slot:
                    slots.append(slot(i, j, k))
    extra = dict(face_materials=slots, materials=[{"name": "Nickel"}, {"name": "Graphite"}]) if slot else {}
    if uv:
        extra["uv"] = [uv(*p) for p in points]
    return call("mesh.create", name=name, positions=points, indices=indices, **extra)["id"]


def contacts(call):
    floor = box(call, [4, 4, .2], [0, 0, -.1])
    post = box(call, [.2, .2, 1], [0, 0, .5])
    report = call("scene.check_contacts")
    assert report["ok"] and report["touching"] == 1 and report["groups"] == 1, report
    assert report["contacts"][0]["state"] == "touch"

    # Five millimetres of daylight: found, measured and located on the right side.
    call("object.transform", id=post, position=[0, 0, .505])
    report = call("scene.check_contacts")
    assert kinds(report) == ["floating", "gap"], report
    gap = next(i for i in report["issues"] if i["kind"] == "gap")
    assert near(gap["gap_m"], .005) and near(gap["position"][2], .0025) and {gap["a"]["id"], gap["b"]["id"]} == {floor, post}
    floating = next(i for i in report["issues"] if i["kind"] == "floating")
    assert floating["pieces"][0]["id"] == post and floating["nearest"]["id"] == floor and near(floating["gap_m"], .005)
    call("object.transform", id=post, position=[0, 0, .5])
    assert call("scene.check_contacts")["ok"]

    # Farther than the search distance, a piece still floats and knows its neighbour.
    call("object.transform", id=post, position=[0, 0, 1.5])
    report = call("scene.check_contacts")
    assert kinds(report) == ["floating"] and near(report["issues"][0]["gap_m"], 1), report

    # Depth, declared overlaps, and bars crossing without any corner inside.
    call("object.transform", id=post, position=[0, 0, .47])
    report = call("scene.check_contacts", max_overlap=.01)
    assert kinds(report) == ["overlap"] and near(report["issues"][0]["depth_m"], .03, 1e-3), report
    assert call("scene.check_contacts", max_overlap=.01, allow=[[post, floor]])["ok"]
    assert call("scene.check_contacts", max_overlap=.05)["ok"]
    call("object.remove", id=floor)
    beam = box(call, [2, .2, .2], [0, 0, .47])
    crossing = call("scene.check_contacts", ids=[post, beam])["contacts"][0]
    assert crossing["state"] == "overlap" and .08 < crossing["depth_m"] <= .1001, crossing
    # Swallowed pieces have separate surfaces.
    call("object.transform", id=post, position=[0, 0, .47], scale=[.2, .2, .05])
    inside = call("scene.check_contacts", ids=[post, beam])
    assert inside["contacts"][0]["state"] == "inside" and inside["groups"] == 1, inside


def joints(call):
    # A wedge: one edge touches while the joint opens by five millimetres on the other side.
    box(call, [1, 1, 1], [0, 0, .5])
    tilt = math.degrees(math.asin(.005))
    lid = box(call, [1, 1, .1], [0, 0, 1.06])
    lift = .05 * math.cos(math.radians(tilt)) + .5 * math.sin(math.radians(tilt))
    call("object.transform", id=lid, position=[0, 0, 1 + lift], rotation=[0, tilt, 0])
    report = call("scene.check_contacts", max_opening=.002)
    assert kinds(report) == ["opening"], report
    issue = report["issues"][0]
    assert .0045 < issue["opening_m"] < .0051 and issue["position"][0] < -.4, issue
    call("object.transform", id=lid, position=[0, 0, 1.05], rotation=[0, 0, 0])
    assert call("scene.check_contacts", max_opening=.002)["ok"]
    # The same face twice flickers. Two faces pressed together do not.
    box(call, [.5, .5, .1], [0, 0, 1.05])
    doubled = [i for i in call("scene.check_contacts")["issues"] if i["kind"] == "doubled_surface"]
    assert len(doubled) == 1 and .4 < doubled[0]["doubled_area_m2"] < .6, doubled


def attachments(call):
    # Rod between two plates. One end moves two millimetres while everything stays connected.
    left, right = box(call, [.1, 1, 1], [-.55, 0, 0]), box(call, [.1, 1, 1], [.55, 0, 0])
    box(call, [1.2, 1, .1], [0, 0, -.55])
    rod = box(call, [1, .05, .05], [0, 0, 0])
    ends = [dict(id=rod, name="left", position=[-.5, 0, 0], target=left), dict(id=rod, name="right", position=[.5, 0, 0], target=right)]
    assert call("scene.check_contacts", attachments=ends)["ok"]
    call("object.transform", id=rod, position=[-.002, 0, 0])
    report = call("scene.check_contacts", attachments=ends, search=.0011)
    assert report["groups"] == 1 and report["lost_attachments"] == 1, report
    lost = next(i for i in report["issues"] if i["kind"] == "attachment")
    assert lost["end"] == "right" and near(lost["gap_m"], .002) and near(lost["position"], [.498, 0, 0])
    assert call("scene.check_contacts", attachments=ends[:1], search=.0011)["lost_attachments"] == 0
    refused(call, "socket", tool="scene.check_contacts", attachments=[dict(id=rod)])


def pieces(call):
    # Shells merged in one object are checked by default when the object is alone.
    def shell(x, z):
        points = [[x + a, b, z + c] for c in (0, .2) for b in (0, .2) for a in (0, .2)]
        return points, [0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5]
    points, indices = [], []
    for x, z in ((0, 0), (.2, .05), (-.1, .23)):
        p, t = shell(x, z)
        indices += [i + len(points) for i in t]
        points += p
    merged = call("mesh.create", name="Merged", positions=points, indices=indices)["id"]
    report = call("scene.check_contacts", ids=[merged])
    assert report["pieces"] == 3 and report["groups"] == 2 and report["floating"] == 1, report
    assert near(next(i for i in report["issues"] if i["kind"] == "floating")["gap_m"], .03)
    # Pieces resting on the ground need no neighbour.
    assert call("scene.check_contacts", ids=[merged], ground=.0)["floating"] == 1
    assert call("scene.check_contacts", ids=[merged], ground=.3)["floating"] == 0


def supports(call, directory):
    wing = grid(call, "Wing", lambda x, y: .1 * math.sin(x * 2))
    screws = []
    for x in (.2, .5, .8):
        screw = call("mesh.add", type="cylinder", dimensions=[.02, .02, .01], position=[x, .5, .3])["id"]
        placed = call("support.set", id=screw, target=wing, position=[x, .5, .1 * math.sin(x * 2)], seat=[0, 0, -.005], offset=-.001)
        slope = math.degrees(math.atan(.2 * math.cos(2 * x)))
        assert near(placed["rotation"], [0, -slope, 0], 1.), placed["rotation"]
        screws.append(screw)
    assert call("scene.check_contacts")["supports"] == 3 and call("scene.check_contacts")["lost_attachments"] == 0

    # Reshape the wing. The check locates every loose screw, then they follow.
    call("mesh.transform_vertices", id=wing, operation="scale", value=[1, 1, 1.3])
    report = call("scene.check_contacts")
    loose = [i for i in report["issues"] if i["kind"] == "support"]
    assert len(loose) == 3 and all(i["reason"] in ("gap", "sunk") and abs(i["gap_m"]) > .008 for i in loose), loose
    before = [call("mesh.measure", id=s)["min"] for s in screws]
    preview = call.client.preview_follow(screws[:1])
    assert len(preview["moved"]) == 1 and not preview["applied"]
    preview = call.client.preview_follow(target=wing)
    assert len(preview["moved"]) == 3 and not preview["applied"] and before == [call("mesh.measure", id=s)["min"] for s in screws]
    moved = call("support.follow")
    assert len(moved["moved"]) == 3 and not moved["lost"] and call("scene.check_contacts")["lost_attachments"] == 0
    assert call("support.follow")["unchanged"] == 3
    # Object order and IDs of other parts do not matter, the relation survives saving.
    path = str(directory / "wing.meshshade")
    call("scene.save", path=path)
    call("scene.open", path=path)
    assert call("scene.check_contacts")["supports"] == 3

    # Moving and turning the support carries the parts with it.
    call("object.transform", id=wing, position=[1, 2, 3], rotation=[0, 0, 90])
    assert call("scene.check_contacts")["lost_attachments"] == 3
    call("support.follow", target=wing)
    assert call("scene.check_contacts")["lost_attachments"] == 0
    middle = next(o for o in call("scene.inspect")["objects"] if o["id"] == screws[1])
    assert near(middle["position"][:2], [.5, 2.5], .01), middle["position"]
    call("history.undo")
    assert call("scene.check_contacts")["lost_attachments"] == 3

    # A support cut away is reported, its part stays in place.
    call("object.transform", id=wing, position=[0, 0, 0], rotation=[0, 0, 0])
    call("support.follow")
    call("object.transform", id=wing, position=[0, 0, 0], scale=[.6, 1, 1])
    call("object.remove", id=wing)
    gone = call("support.follow")
    assert len(gone["lost"]) == 3 and gone["lost"][0]["reason"] == "missing_target" and not gone["moved"]
    call.client.clear_support(screws)
    assert call.client.follow()["supports"] == 0 and call.client.check_contacts(screws)["supports"] == 0
    assert call("support.follow")["supports"] == 0
    a, b = box(call, [1, 1, 1], [9, 0, 0]), box(call, [1, 1, 1], [9, 0, 1])
    call("support.set", id=b, target=a)
    refused(call, "already rests", tool="support.set", id=a, target=b)


def defects(call):
    # Two crossing sheets in one shell-connected object, placed and turned.
    points = [[-1, 0, 0], [1, 0, 0], [0, 1, 0], [0, .3, -1], [0, .3, 1], [2, .3, 0]]
    mesh = call("mesh.create", name="Fold", positions=points, indices=[0, 1, 2, 3, 4, 5, 2, 1, 5, 2, 5, 4])["id"]
    call("object.transform", id=mesh, position=[10, 0, 0], rotation=[0, 0, 90])
    report = call("mesh.analyze_topology", id=mesh, intersections=True)["welded"]
    assert report["self_intersections"] >= 1 and "self_intersections" in report["checks"]["failed"]
    sample = report["samples"]["self_intersection"][0]
    x, y, z = sample["position"]
    assert near(sample["world"], [10 - y, x, z], 1e-3) and near(y, .3, .01) and near(z, 0, .01) and sample["slot"] == 0, sample
    quiet = call("mesh.analyze_topology", id=mesh)["welded"]
    assert quiet["self_intersections"] is None and "self_intersections" in quiet["checks"]["not_run"]
    assert set(quiet["checks"]["no_data"]) == {"zero_uv_triangles", "uv_overlaps"}
    solid = call("mesh.add", type="box", position=[0, 0, 9])["id"]
    clean = call("mesh.analyze_topology", id=solid, intersections=True, uv_overlaps=True)["welded"]["checks"]
    assert "openings" in clean["passed"] and not clean["not_run"], clean


def stretching(call):
    even = grid(call, "Even", lambda x, y: 0, uv=lambda x, y, z: [x * 3, y * 3])
    report = call("uv.stretch", id=even)
    material = report["materials"][0]
    assert report["stretched_share"] == 0 and near(material["max"], 1, 1e-3) and near(material["tiles_per_m"]["median"], 3, 1e-3)
    # Half of the sheet is squeezed eight times along X.
    half = grid(call, "Half", lambda x, y: 0, slot=lambda i, j, k: int(i >= 10), uv=lambda x, y, z: [min(x, .5) + max(0, x - .5) / 8, y])
    report = call("uv.stretch", id=half)
    assert near(report["stretched_share"], .5, 1e-3)
    first, second = report["materials"]
    assert first["stretched_share"] == 0 and near(second["stretched_share"], 1) and near(second["median"], 8, .01)
    assert second["material"] == "Graphite" and second["samples"][0]["world"][0] > .5
    # Object scale counts, the texture is on the placed surface.
    call("object.transform", id=even, scale=[6, 1, 1])
    assert near(call("uv.stretch", id=even)["materials"][0]["median"], 6, .01)
    bare = grid(call, "Bare", lambda x, y: 0)
    refused(call, "uv", tool="uv.stretch", id=bare)


def borders(call):
    # Per triangle rule: the border runs along a staircase of diagonals.
    saw = grid(call, "Saw", lambda x, y: 0, slot=lambda i, j, k: int(i > 10 or (i == 10 and k == 0)))
    report = call.client.clean_borders(saw)
    assert report["saw_edges"] == 20 and not report["applied"] and len(report["samples"]) == 16, report
    fixed = call.client.clean_borders(saw, apply=True)
    assert fixed["applied"] and fixed["faces_changed"] == 20
    assert call("material.clean_borders", id=saw)["saw_edges"] == 0
    slots = call("mesh.read", id=saw)["face_materials"]
    assert all(slots[i] == slots[i + 1] for i in range(0, len(slots), 2))
    call("history.undo")
    assert call("material.clean_borders", id=saw)["saw_edges"] == 20
    # A straight border and a deliberate diagonal cut both stay.
    straight = grid(call, "Straight", lambda x, y: 0, slot=lambda i, j, k: int(i >= 10))
    assert call("material.clean_borders", id=straight, apply=True)["saw_edges"] == 0
    diagonal = grid(call, "Diagonal", lambda x, y: 0, slot=lambda i, j, k: int(i > j or (i == j and k == 0)))
    assert call("material.clean_borders", id=diagonal, apply=True)["saw_edges"] == 0


def layers(call, directory):
    """Channels beyond the second one keep every value, whatever the operation."""
    n = 5 * 5
    sheet = grid(call, "Sheet", lambda x, y: 0, count=4, uv=lambda x, y, z: [x, y])
    source = call("mesh.read", id=sheet)
    make = dict(name="Layers", positions=source["positions"], indices=source["indices"], uv=source["uv"])
    first, second, third = ([[p[0] * k - s, p[1] * k] for p in source["positions"]] for k, s in ((.5, 0), (40, 7), (3, -900)))
    refused(call, "uv2 requires uv1", tool="mesh.create", **make, uv2=second)
    refused(call, "uv1", tool="mesh.create", **make, uv1=first[:-1])
    mesh = call("mesh.create", **make, uv1=first, uv2=second, uv3=third)["id"]

    def check(expected=None):
        data = call("mesh.read", id=mesh)
        for name, k, s in (("uv1", .5, 0), ("uv2", 40, 7), ("uv3", 3, -900)):
            assert len(data[name]) == len(data["positions"]) == (expected or len(data["positions"]))
            assert all(near(u, [p[0] * k - s, p[1] * k], 2e-3) for u, p in zip(data[name], data["positions"])), name

    check(n)
    path = str(directory / "layers.meshshade")
    call("scene.save", path=path)
    call("scene.open", path=path)
    check(n)
    assert near(call("uv.stretch", id=mesh, channel="uv2")["materials"][0]["tiles_per_m"]["median"], 40, .01)
    call("mesh.unwrap", id=mesh)
    check()
    call("mesh.subdivide", id=mesh)
    check()
    glb = directory / "layers.glb"
    call("mesh.export", path=str(glb), ids=[mesh])
    blob = glb.read_bytes()
    header = json.loads(blob[20:20 + int.from_bytes(blob[12:16], "little")])
    primitive = header["meshes"][0]["primitives"][0]["attributes"]
    assert {"TEXCOORD_0", "TEXCOORD_1", "TEXCOORD_2", "TEXCOORD_3"} <= primitive.keys()
    # A closed box with mapped faces: cut and bevelled layers still follow the surface.
    solid = box(call, [1, 1, 1], [0, 0, 5])
    data = call("mesh.read", id=solid)
    call("object.remove", id=solid)
    planar = [[p[0] * 40 - 7, p[1] * 40] for p in data["positions"]]
    solid = call("mesh.create", name="Solid", positions=data["positions"], indices=data["indices"], uv=data["uv"],
                 uv1=planar, uv2=planar)["id"]
    cutter = box(call, [.3, .3, 3], [0, 0, 0])
    call("mesh.boolean", id=solid, operands=[cutter], mode="difference")
    cut = call("mesh.read", id=solid)
    outer = [(u, p) for u, p in zip(cut["uv2"], cut["positions"]) if max(abs(p[0]), abs(p[1])) > .2]
    assert len(outer) >= 8 and all(near(u, [p[0] * 40 - 7, p[1] * 40], 1e-2) for u, p in outer)


def framing(call, directory):
    # A small sphere buried in a box: the focus cuts the front away and paints the requested faces red.
    if not any(tool["name"] == "render.sheet" for tool in call.client.describe()):
        return
    from PIL import Image
    hidden = call("mesh.add", type="sphere", dimensions=[.2, .2, .2], position=[0, 0, 0])["id"]
    box(call, [4, 4, 4], [0, 0, 0])
    before = call("scene.inspect")["document_stamp"]
    path = directory / "focus.png"
    faces = list(range(call("mesh.measure", id=hidden)["triangles"]))
    call("render.sheet", path=str(path), views=["front"], size=256, focus=dict(id=hidden, faces=faces))
    pixels = Image.open(path).convert("RGB").tobytes()
    red = sum(1 for r, g, b in zip(pixels[::3], pixels[1::3], pixels[2::3]) if r > 80 and g < r * .5 and b < r * .5)
    assert red > 2000, red
    assert call("scene.inspect")["document_stamp"] == before
    refused(call, "face", tool="render.sheet", focus=dict(id=hidden, faces=[10 ** 6]))
    refused(call, "position", tool="render.sheet", focus=dict(id=hidden))
    refused(call, "no visible geometry", tool="render.sheet", focus=dict(position=[50, 0, 0], radius=.1))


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

        threads = [threading.Thread(target=guarded, args=arguments) for arguments in (
            (contacts,), (joints,), (attachments,), (pieces,), (supports, Path(temporary)), (defects,), (stretching,), (borders,),
            (layers, Path(temporary)), (framing, Path(temporary)))]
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
    print("assembly checks: ok")


if __name__ == "__main__":
    main()
