# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify the native modifier, quad and retopology workflows on installed builds."""

import math
from pathlib import Path
import sys
import tempfile

from editor_05 import run_editor


def points(client, actor, evaluated=False):
    return client.invoke("mesh.read", id=actor, evaluated=evaluated)


def modifier_workflow(client, directory):
    root = client.invoke("mesh.create", name="Cage module", positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]],
                         uv=[[0, 0], [1, 0], [1, 1], [0, 1]], indices=[0, 1, 2, 0, 2, 3], face_sizes=[4])["id"]
    base = points(client, root)
    mods = client.invoke("modifier.types")["types"]
    assert len(mods) >= 10
    linear = client.invoke("modifier.add", id=root, type="array", parameters={"count": 2, "step": [1.5, 0, 0]})["modifier"]
    mirror = client.invoke("modifier.add", id=root, type="mirror")["modifier"]
    assert points(client, root) == base
    assert min(p[0] for p in points(client, root, True)["positions"]) == -2.5
    client.invoke("modifier.move", id=root, modifier=mirror, index=0)
    assert min(p[0] for p in points(client, root, True)["positions"]) == -1
    client.invoke("modifier.update", id=root, modifier=linear, enabled=False)
    assert client.invoke("modifier.inspect", id=root)["triangles"] == 4
    client.invoke("history.undo")
    assert client.invoke("modifier.inspect", id=root)["triangles"] == 8
    client.invoke("history.redo")
    assert client.invoke("modifier.inspect", id=root)["triangles"] == 4
    client.invoke("mesh.transform_vertices", id=root, operation="scale", value=[2, 1, 1])
    assert min(p[0] for p in points(client, root, True)["positions"]) == -2
    client.invoke("modifier.add", id=root, type="solidify", parameters={"thickness": .15})
    result = points(client, root, True)
    assert min(p[2] for p in result["positions"]) < -.14 and result["face_sizes"].count(4) >= 8

    project = directory / "Stack fixture.meshshade"
    client.invoke("view.set", workspace="model", model_panel="modifiers", target=[0, .5, 0], distance=6)
    client.invoke("scene.save", path=str(project))
    client.invoke("scene.open", path=str(project))
    assert points(client, root, True) == result and client.invoke("view.inspect")["model_panel"] == "modifiers"
    assert len(client.invoke("modifier.inspect", id=root)["stack"]) == 3
    for kind in ("raster", "path"):
        client.invoke("render.image", path=str(directory / f"Stack {kind}.png"), width=260, height=190,
                      samples=2, mode=kind)
    client.invoke("modifier.bake", id=root)
    assert points(client, root) == result and client.invoke("modifier.inspect", id=root)["stack"] == []
    client.invoke("history.undo")
    assert len(client.invoke("modifier.inspect", id=root)["stack"]) == 3
    return project


def retopo_workflow(client, directory, error):
    client.invoke("scene.new")
    target = client.invoke("mesh.add", type="plane", dimensions=[3, 3, .1], position=[0, 0, 0])["id"]
    assert client.invoke("retopo.project", target=target, origin=[.25, -.5, 3], direction=[0, 0, -1])["distance"] == 3
    client.invoke("retopo.start", target=target, name="Quad cage", offset=.014)
    native_fixture = directory / "Draw fixture.meshshade"
    client.invoke("view.set", workspace="retopo", target=[0, 0, 0], yaw=-math.pi / 2, pitch=1.1, distance=5.5)
    client.invoke("scene.save", path=str(native_fixture))
    corners = [client.invoke("retopo.point_add", position=[x, y, .1], max_distance=.15)["point"]
               for x, y in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
    assert client.invoke("retopo.grid_patch", corners=corners, columns=4, rows=4)["faces"] == 16
    geometry = client.invoke("retopo.inspect", geometry=True)
    center = next(i for i, vertex in enumerate(geometry["points"]) if math.dist(vertex["position"], [0, 0, 0]) < 1e-4)
    client.invoke("retopo.point_move", point=center, position=[.16, .073, .2])
    client.invoke("retopo.relax", points=[center], iterations=1, factor=.7)
    moved = client.invoke("retopo.inspect", geometry=True)
    assert math.dist(moved["points"][center]["position"], [0, 0, 0]) < .08
    assert moved["points"][:4] == geometry["points"][:4]
    try:
        client.invoke("retopo.point_move", point=0, position=[1, -1, 0])
    except error as issue:
        assert issue.code in {"RetopoFace", "RetopoWinding"}
    else:
        # Point 1 is not adjacent when the boundary is subdivided. A duplicate face still must be rejected.
        client.invoke("history.undo")
    try:
        client.invoke("retopo.face_add", points=moved["faces"][0])
    except error as issue:
        assert issue.code == "RetopoFace"
    else:
        raise AssertionError("A duplicate face was accepted")
    assert client.invoke("retopo.inspect")["faces"] == 16
    extra = client.invoke("retopo.point_add", position=[-.9, -.9, .1])["point"]
    assert client.invoke("retopo.point_merge", **{"from": extra, "to": 0})["points"] == len(moved["points"])
    save = directory / "Cage draft.meshshade"
    client.invoke("scene.save", path=str(save))
    client.invoke("scene.open", path=str(save))
    assert client.invoke("retopo.inspect")["faces"] == 16
    cage = client.invoke("retopo.finish", hide_target=True)["id"]
    sheet = points(client, cage)
    assert sheet["face_sizes"] == [4] * 16 and all(math.isclose(p[2], .014, abs_tol=1e-6) for p in sheet["positions"])
    assert next(item for item in client.invoke("scene.inspect")["objects"] if item["id"] == target)["visible"] is False
    assert client.invoke("render.image", mode="raster", path=str(directory / "Published cage.png"),
                         width=256, height=180, samples=1)
    blend = directory / "Quad cage.blend"
    assert client.invoke("scene.export_file", path=str(blend))["exported"] == 1
    glb = directory / "Quad cage.glb"
    assert client.invoke("scene.export_file", path=str(glb))["exported"] == 1
    client.invoke("history.undo")
    assert client.invoke("retopo.inspect")["faces"] == 16
    client.invoke("history.redo")
    assert client.invoke("retopo.inspect") == {"active": False}
    client.invoke("scene.new")
    imported = client.invoke("scene.import_file", path=str(blend))["selected"]
    assert points(client, imported)["face_sizes"] == [4] * 16
    assert len(client.invoke("mesh.edge_path", id=imported, edges=[[0, 1]], kind="ring")["edges"]) == 5
    result = client.invoke("mesh.blender_edit", id=imported, method="loop_cut", edges=[[0, 1]], segments=1)
    assert result["triangles"] > 32
    assert 4 in points(client, imported)["face_sizes"]

    ball = client.invoke("mesh.add", type="sphere")["id"]
    low = client.invoke("retopo.auto", target=ball, faces=120, symmetry=True)["id"]
    automatic = points(client, low)
    assert automatic["face_sizes"].count(4) > 60
    return native_fixture


def main():
    app = Path(sys.argv[1]).resolve()
    cli = app.parent / "bin" / ("meshshade-cli.exe" if app.suffix == ".exe" else "meshshade-cli")
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client, MeshShadeError
    with tempfile.TemporaryDirectory() as scratch:
        directory = Path(scratch)
        with Client(str(cli)) as client:
            modifier_workflow(client, directory)
            fixture = retopo_workflow(client, directory, MeshShadeError)
        events = []
        for i, location in enumerate([[476, 375], [677, 375], [677, 527], [476, 527]]):
            frame = 1 + 6 * i
            events.extend([{"frame": frame, "mouse": location}, {"frame": frame + 2, "left": True},
                           {"frame": frame + 4, "left": False}])
        report = run_editor(app, directory, fixture, events, frames=32)
        assert report["modified"] and report["scene"]["retopology"]["faces"] == 1, report
    print("Stack evaluation and baking, Vulkan previews, quad round-trips, retopology, QuadriFlow and native quad draw verified.")


if __name__ == "__main__":
    main()
