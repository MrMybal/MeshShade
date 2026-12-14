# SPDX-License-Identifier: GPL-3.0-or-later
"""Native modelling and modular placement. Run with a MeshShade CLI, no Blender required."""
from collections import Counter
import json
import math
from pathlib import Path
import tempfile

from PIL import Image

from scene_scale import cli, Client, rejected


def closed(mesh):
    # A vertex may be split for UVs, per-face normals and material boundaries.
    edges = Counter()
    points, indices = mesh["positions"], mesh["indices"]
    for i in range(0, len(indices), 3):
        triangle = [tuple(points[j]) for j in indices[i:i+3]]
        assert len(set(triangle)) == 3
        for a, b in zip(triangle, triangle[1:] + triangle[:1]):
            edges[a, b] += 1
    assert edges and all(count == edges[b, a] == 1 for (a, b), count in edges.items())


with Client(str(cli)) as c, tempfile.TemporaryDirectory() as tmp:
    call = c.invoke
    for kind in ("box", "cylinder"):
        call("scene.new", reset_history=True)
        a = call("mesh.add", type=kind, dimensions=[1, 1, 1])["id"]
        call("material.add", id=a, name="Rim")
        before = call("mesh.read", id=a)
        rejected(c, "mesh.bevel", id=a, radius=1, clamp=False)
        rejected(c, "mesh.bevel", id=a, radius=.02, edges=[[0, 0]])
        rejected(c, "mesh.bevel", id=a, radius=.02, angle=30, edges=[[0, 1]])
        assert call("mesh.read", id=a) == before
        info = c.bevel(a, .05, slot=1, segments=6)
        assert info["beveled_edges"] == (12 if kind == "box" else 128)
        mesh = call("mesh.read", id=a)
        assert set(mesh["face_materials"]) == {0, 1}
        closed(mesh)
        call("history.undo")
        assert call("mesh.read", id=a) == before
        if kind == "box":
            call("object.transform", id=a, scale=[1, 2, .5])
            assert c.bevel(a, 2)["clamped"]
            call("history.undo")
            assert c.bevel(a, .05, segments=8, edges=[[0, 1]])["beveled_edges"] == 1
            closed(call("mesh.read", id=a))
    for chamfer in (0, .1):
        for segments in (1, 6):
            frame = call("mesh.frame", dimensions=[1.5, .15, 2], thickness=.13, chamfer=chamfer)["id"]
            result = c.bevel(frame, .018, segments=segments)
            assert result["beveled_edges"] == (40 if chamfer else 20), result
            closed(call("mesh.read", id=frame))

    print("Closed bevels, selected edges, clamp, face slots and undo verified")

    call("scene.new", reset_history=True)
    a, b = [call("mesh.add", type="box", position=[0, 0, 0])["id"] for _ in range(2)]
    c.socket(a, "right", "PERSONNEL", [.75, 0, 0], [1, 0, 0], polarity="plug")
    c.socket(b, "left", "PERSONNEL", [-.75, 0, 0], [-1, 0, 0], polarity="plug")
    args = dict(id=b, socket="left", target=a, target_socket="right")
    rejected(c, "socket.snap", **args)
    rejected(c, "socket.set", id=b, name="left", type="PERSONNEL", position=[0, 0, 0],
             normal=[0, 0, 1], up=[0, 0, 1])
    c.socket(b, "left", "CARGO", [-.75, 0, 0], [-1, 0, 0])
    rejected(c, "socket.snap", **args)
    c.socket(b, "left", "PERSONNEL", [-.75, 0, 0], [-1, 0, 0], polarity="socket")
    assert len(c.sockets(b)) == 1
    assert c.snap(b, "left", a, "right")["placement"]["position"] == [1.5, 0, 0]
    call("object.transform", id=b, scale=[2.5, .8, 1.2])
    for rotation in ([0, 0, 0], [20, 45, 80], [35, 90, 90], [90, -90, 35]):
        call("object.transform", id=a, rotation=rotation, scale=[.7, 1.3, 2.1])
        for angle in (0, 90, 180, 270):
            c.snap(b, "left", a, "right", turn=angle, gap=.008)
            t, s = [c.sockets(obj)[0]["world"] for obj in (a, b)]
            assert math.dist(s["position"], [x+.008*n for x, n in zip(t["position"], t["normal"])]) < 1e-5
            assert math.dist(s["normal"], [-x for x in t["normal"]]) < 1e-5
            cosine = sum(x*y for x, y in zip(s["up"], t["up"]))
            assert abs(cosine - math.cos(math.radians(angle))) < 1e-5

    call("material.add", id=b, name="Filter")
    rejected(c, "material.parallax", id=b, depth=.01)
    height = Path(tmp) / "Height.png"
    Image.new("L", (16, 8), 128).save(height)
    c.parallax(b, .02, slot=1, height=height, min_steps=4, max_steps=24)
    rejected(c, "material.parallax", id=b, slot=1, depth=.01, min_steps=40, max_steps=8)
    call("view.set", cyveyl_preview=True)
    save = Path(tmp) / "station.meshshade"
    call("scene.save", path=str(save))
    data = json.loads(save.read_text(encoding="utf-8"))
    assert data["view"]["cyveyl_preview"] and not data["view"]["path_preview"]
    assert "parallax" not in data["objects"][1]["material"]
    assert data["objects"][1]["extra_materials"][0]["textures"]["height"] == height.name
    call("socket.remove", id=b, name="left")
    assert not c.sockets(b)
    call("scene.open", path=str(save))
    assert c.sockets(b)[0]["polarity"] == "socket"
    mat = call("scene.inspect")["objects"][1]["extra_materials"][0]
    assert mat["texture_sizes"]["height"] == [16, 8]
    assert mat["parallax"]["max_steps"] == 24 and abs(mat["parallax"]["depth"] - .02) < 1e-6
    exported = call("paint.export", id=b, slot=1, directory=tmp, prefix="Portable")
    assert Image.open(exported["maps"]["height"]).getpixel((0, 0))[0] == 128
    print("Typed sockets, polarities, roll, gap, vertical axes, per-slot height and persistence verified")
