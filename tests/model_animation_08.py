# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify model and animation round-trips across the installed native editor and SDK."""

import json
import math
from pathlib import Path
import struct
import sys
import tempfile

from editor_05 import run_editor, x_handle_pixel


def modeling(client):
    for kind in ("cylinder", "cone", "torus"):
        part = client.invoke("mesh.add", type=kind, dimensions=[2, 3, 4])
        mesh = client.invoke("mesh.read", id=part["id"])
        assert len(mesh["uv"]) == len(mesh["positions"])
        z = [point[2] for point in mesh["positions"]]
        assert math.isclose(max(z) - min(z), 4, rel_tol=1e-6)
        assert len(mesh["indices"]) > 200

    for mode, fields in [
        ("inset", dict(faces=[8, 9], value=.12)),
        ("extrude", dict(faces=[8, 9], value=.24)),
        ("bevel", dict(edges=[[0, 1]], value=.08, segments=3)),
        ("subdivide_edges", dict(edges=[[0, 1]], segments=3)),
        ("bisect", dict(axis="z", side="positive", cap=True)),
        ("delete_faces", dict(faces=[8, 9])),
        ("delete_edges", dict(edges=[[0, 1]])),
        ("delete_vertices", dict(vertices=[0])),
    ]:
        part = client.invoke("mesh.add", type="box")
        result = client.invoke("mesh.blender_edit", id=part["id"], method=mode, **fields)
        mesh = client.invoke("mesh.read", id=part["id"])
        if mode.startswith("delete"):
            assert result["triangles"] < part["triangles"], mode
        elif mode != "bisect":
            assert result["triangles"] > part["triangles"], mode
        if mode == "extrude":
            assert math.isclose(max(p[2] for p in mesh["positions"]), .74, abs_tol=1e-6)
        if mode == "bisect":
            assert math.isclose(min(p[2] for p in mesh["positions"]), 0, abs_tol=1e-6)
            assert math.isclose(max(p[2] for p in mesh["positions"]), .5, abs_tol=1e-6)

    box = client.invoke("mesh.add", type="box")["id"]
    client.invoke("mesh.blender_edit", id=box, method="extrude", faces=[8, 9], value=-.2)
    recessed = client.invoke("mesh.read", id=box)
    assert any(math.isclose(p[2], .3, abs_tol=1e-6) for p in recessed["positions"])

    shell = client.invoke("mesh.add", type="box")["id"]
    client.invoke("mesh.blender_edit", id=shell, method="delete_faces", faces=[8, 9])
    assert client.invoke("mesh.blender_edit", id=shell, method="fill_holes", sides=4)["triangles"] == 12

    loops = client.invoke("mesh.create", name="Boundary loops",
        positions=[[-1, -1, z] if i == 0 else [1, -1, z] if i == 1 else [1, 1, z] if i == 2 else [-1, 1, z]
                   for z in (0, 1) for i in range(4)],
        indices=[0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7])["id"]
    edges = [[start + i, start + (i + 1) % 4] for start in (0, 4) for i in range(4)]
    assert client.invoke("mesh.blender_edit", id=loops, method="bridge_edges", edges=edges)["triangles"] == 12


def sculpt(client):
    target = client.invoke("mesh.add", type="plane", dimensions=[2, 2, .1])["id"]
    read = lambda: client.invoke("mesh.read", id=target)
    start = read()
    client.invoke("mesh.stroke", id=target, brush="grab", radius=.52, strength=.1,
                  dabs=[{"center": [0, 0, 0], "motion": [.12, -.1, .2]}])
    moved = read()
    assert max(p[2] for p in moved["positions"]) > .18 and start["indices"] == moved["indices"]
    client.invoke("history.undo")
    assert read()["positions"] == start["positions"]
    client.invoke("mesh.stroke", id=target, brush="mask", radius=.75, strength=1,
                  dabs=[{"center": [0, 0, 0]}])
    masked = read()
    shell = client.invoke("mesh.extract_mask", id=target, threshold=.5, thickness=.09)
    geometry = client.invoke("mesh.read", id=shell["id"])
    assert 0 < shell["triangles"] < 2048
    assert math.isclose(min(p[2] for p in geometry["positions"]), -.09, abs_tol=1e-6)
    client.invoke("mesh.filter_mask", id=target, method="invert")
    assert all(math.isclose(1-a, b, abs_tol=1e-6) for a, b in zip(masked["mask"], read()["mask"]))


def animation(client, folder):
    client.invoke("scene.new")
    target = client.invoke("mesh.add", type="box", name="Animation target", dimensions=[1.8, .8, 1.1],
                           position=[0, 0, 1])["id"]
    client.invoke("object.transform", id=target, rotation=[0, 0, 20], scale=[1, 2, .5])
    raw = client.invoke("mesh.read", id=target)
    client.invoke("animation.configure", first=1, last=25, fps=30)
    for frame, x, angle, scale, curve in [
        (1, -1, 0, 1, "step"), (7, 0, 0, 1, "linear"), (19, 1.2, 90, .7, "smooth"),
        (25, -1, 170, 1.1, "linear"),
    ]:
        client.invoke("animation.key_set", id=target, frame=frame, position=[x, 0, 1], rotation=[0, 0, angle],
                      scale=[scale, 1, 1], interpolation=curve)

    def sample(frame):
        return client.invoke("animation.frame", id=target, frame=frame)["objects"][0]

    assert sample(4)["position"] == [-1, 0, 1]
    assert math.isclose(sample(13)["rotation"][2], 45, rel_tol=1e-5)
    assert math.isclose(sample(13)["scale"][0], .85, rel_tol=1e-6)
    assert sample(20)["position"][0] > .9
    assert client.invoke("animation.key_move", id=target, frame=19, to=21)["frame"] == 21
    client.invoke("history.undo")
    assert [key["frame"] for key in client.invoke("animation.inspect")["tracks"][0]["keys"]] == [1, 7, 19, 25]
    assert client.invoke("mesh.read", id=target) == raw

    project = folder / "Motion fixture.meshshade"
    client.invoke("view.set", workspace="animation", animation_frame=13, target=[0, 0, 1], distance=5)
    client.invoke("scene.save", path=str(project))
    client.invoke("scene.open", path=str(project))
    assert client.invoke("animation.inspect")["fps"] == 30 and client.invoke("view.inspect")["animation_frame"] == 13
    files = [folder / f"Frame {frame}.png" for frame in [1, 19]]
    for frame, path in zip([1, 19], files):
        client.invoke("render.image", path=str(path), width=256, height=192, samples=4,
                      mode="raster", animation_frame=frame)
    assert files[0].read_bytes() != files[1].read_bytes()

    out = folder / "Motion fixture.glb"
    client.invoke("scene.export_file", path=str(out))
    data = out.read_bytes()
    length = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20:20 + length])
    assert {channel["target"]["path"] for track in gltf["animations"] for channel in track["channels"]} == {
        "translation", "rotation", "scale"}
    blend = folder / "Motion fixture.blend"
    client.invoke("scene.export_file", path=str(blend))
    assert blend.is_file() and blend.stat().st_size > 5000
    return project


def main():
    app = Path(sys.argv[1]).resolve()
    cli = app.parent / "bin" / "meshshade-cli.exe"
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client

    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        with Client(str(cli)) as client:
            modeling(client)
            sculpt(client)
            project = animation(client, folder)
            client.invoke("scene.new")
            box = client.invoke("mesh.add", type="box", dimensions=[1.8, 1.3, 1.2], position=[0, 0, 1.1])
            client.invoke("view.set", workspace="model", target=[0, 0, 1.1], yaw=-1.2, pitch=.42, distance=6)
            model_project = folder / "Box selection.meshshade"
            client.invoke("scene.save", path=str(model_project))
        events = [{"frame": 4, "key": "insert_key"}, {"frame": 7, "key": "insert_key", "down": False}]
        report = run_editor(app, folder, project, events)
        assert report["view"]["workspace"] == "animation" and report["view"]["animation_frame"] == 13
        assert report["modified"] and report["scene"]["objects"][0]["keyframes"] == 5, report
        events = [
            {"frame": 3, "key": "select_box", "mouse": [292, 213]},
            {"frame": 5, "key": "select_box", "down": False, "left": True},
            {"frame": 7, "mouse": [837, 713]}, {"frame": 9, "left": False},
            {"frame": 12, "mouse": x_handle_pixel(.28)}, {"frame": 14, "left": True},
            {"frame": 17, "mouse": x_handle_pixel(.81)}, {"frame": 19, "left": False},
            {"frame": 24, "key": "save", "ctrl": True}, {"frame": 27, "key": "save", "down": False, "ctrl": False},
        ]
        report = run_editor(app, folder, model_project, events, 62)
        assert report["scene"]["objects"][0]["position"] == box["position"], report
        with Client(str(cli)) as client:
            client.invoke("scene.open", path=str(model_project))
            mesh = client.invoke("mesh.read", id=box["id"])
            x = [point[0] for point in mesh["positions"]]
            assert math.isclose((max(x) + min(x)) / 2, .53, abs_tol=.04), x
    print("Modeling, sculpt mask extraction, Vulkan animation frames, key editing and BLEND/GLB export verified.")


if __name__ == "__main__":
    main()
