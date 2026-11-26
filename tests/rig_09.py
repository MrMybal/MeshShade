# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise skinning, animated rig interchange and the native armature editor."""

import json
import math
from pathlib import Path
import struct
import sys
import tempfile

from editor_05 import run_editor


def exercise(client, folder, error_type):
    positions = [[0, -2, 0], [1, -2, 0], [0, 0, 0], [1, 0, 0], [0, 2, 0], [1, 2, 0]]
    part = client.invoke("mesh.create", name="Hinged panel", positions=positions,
                         indices=[0, 1, 2, 1, 3, 2, 2, 3, 4, 3, 5, 4])["id"]
    root = client.invoke("rig.bone_add", id=part, name="Base", head=[0, -2, 0], tail=[0, 0, 0])["bone"]
    tip = client.invoke("rig.bone_add", id=part, name="Hinge", parent=root, head=[0, 0, 0], tail=[0, 2, 0])["bone"]
    try:
        client.invoke("rig.bone_set", id=part, bone=root, parent=tip)
    except error_type as err:
        assert err.code == "BoneCycle"
    else:
        raise AssertionError("The rig accepted cyclic parenting")

    assert client.invoke("rig.bind", id=part)["vertices"] == len(positions)
    client.invoke("rig.weights_set", id=part, vertices=[
        {"vertex": index, "weights": [root if index < 4 else tip, .75]} for index in range(len(positions))
    ])
    weights = client.invoke("rig.weights_read", id=part)["weights"]
    assert weights[0] == [root, 1] and weights[-1] == [tip, 1]
    assert client.invoke("rig.weight_stroke", id=part, bone=tip, radius=.3, strength=-1,
                         dabs=[{"center": positions[4]}])["changed"]
    assert client.invoke("rig.weights_read", id=part)["weights"][4] == [root, 1]
    client.invoke("history.undo")
    assert client.invoke("rig.weights_read", id=part)["weights"] == weights

    client.invoke("animation.configure", first=1, last=25, fps=24)
    client.invoke("rig.key_set", id=part, bone=tip, frame=1, rotation=[0, 0, 0],
                  interpolation="bezier", ease=[.62, .02, .86, .35])
    client.invoke("rig.key_set", id=part, bone=tip, frame=25, rotation=[90, 0, 0])

    def evaluate(frame):
        return client.invoke("rig.frame", id=part, frame=frame, mesh=True)

    left, middle, right = [evaluate(frame) for frame in (1, 13, 25)]
    assert left["mesh"]["positions"] == positions
    assert .1 < middle["bones"][1]["tail"][2] < 1
    assert math.isclose(right["mesh"]["positions"][4][2], 2, abs_tol=1e-5)
    assert right["mesh"]["positions"][0] == positions[0]

    # A geometry operation preserves binding and a two-joint solve records a reachable pose.
    subdivision = client.invoke("mesh.subdivide", id=part)
    assert client.invoke("rig.weights_read", id=part)["total"] == subdivision["vertices"]
    client.invoke("history.undo")
    goal = [0, .5, 2]
    solved = client.invoke("rig.solve_ik", id=part, bone=tip, target=goal, frame=18, links=2)
    assert solved["reached"] and solved["keys"] == 2, solved
    assert math.dist(evaluate(18)["bones"][1]["tail"], goal) < .002
    client.invoke("history.undo")
    assert evaluate(25)["mesh"]["positions"] == right["mesh"]["positions"]

    project = folder / "Panel rig.meshshade"
    client.invoke("view.set", workspace="animation", animation_panel="rig", animation_frame=13,
                  target=[.4, 0, .45], distance=7)
    client.invoke("scene.save", path=str(project))
    client.invoke("scene.open", path=str(project))
    assert client.invoke("view.inspect")["animation_panel"] == "rig"
    after = client.invoke("rig.inspect", id=part)
    assert after["bones"][1]["keys"][0]["ease"][0] > .6
    assert evaluate(25)["mesh"]["positions"] == right["mesh"]["positions"]

    for frame in (1, 25):
        client.invoke("render.image", path=str(folder / f"Rig {frame}.png"), width=240, height=192,
                      samples=2, mode="raster", animation_frame=frame)
    assert (folder / "Rig 1.png").read_bytes() != (folder / "Rig 25.png").read_bytes()

    files = [folder / f"Panel rig.{extension}" for extension in ("glb", "blend")]
    for file in files:
        client.invoke("scene.export_file", path=str(file))
    data = files[0].read_bytes()
    size = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20:20 + size])
    assert len(gltf["skins"][0]["joints"]) == 2 and "inverseBindMatrices" in gltf["skins"][0]
    vertex_data = gltf["meshes"][0]["primitives"][0]["attributes"]
    assert {"JOINTS_0", "WEIGHTS_0"} <= vertex_data.keys()
    assert any(gltf["nodes"][ch["target"]["node"]]["name"] == "Hinge" and ch["target"]["path"] == "rotation"
               for clip in gltf["animations"] for ch in clip["channels"])

    for file in files:
        client.invoke("scene.new")
        restored = client.invoke("scene.import_file", path=str(file))
        assert restored["armatures"] == 1 and restored["timeline"]["last"] > restored["timeline"]["first"], restored
        clip = client.invoke("rig.inspect", id=restored["selected"])
        assert clip["bound"] and clip["bones"][1]["parent"] == clip["bones"][0]["bone"]
        first, last = (client.invoke("rig.frame", id=restored["selected"], frame=restored["timeline"][end],
                                    mesh=True)["mesh"]["positions"] for end in ("first", "last"))
        assert first != last
    return project, part


def main():
    app = Path(sys.argv[1]).resolve()
    cli = app.parent / "bin" / ("meshshade-cli.exe" if app.suffix == ".exe" else "meshshade-cli")
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client, MeshShadeError

    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        with Client(str(cli)) as client:
            project, part = exercise(client, folder, MeshShadeError)
        events = [
            {"frame": 5, "key": "insert_key"}, {"frame": 8, "key": "insert_key", "down": False},
            {"frame": 12, "key": "save", "ctrl": True},
            {"frame": 15, "key": "save", "down": False, "ctrl": False},
        ]
        report = run_editor(app, folder, project, events, frames=54)
        assert not report["modified"] and report["view"]["animation_panel"] == "rig"
        with Client(str(cli)) as client:
            client.invoke("scene.open", path=str(project))
            assert client.invoke("rig.inspect", id=part)["bones"][0]["keys"][0]["frame"] == 13
    print("Rig editing, weight painting and transfer, FK/IK, Bézier, Vulkan, native keys and rig interchange verified.")


if __name__ == "__main__":
    main()
