# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the portable Paint and Physics workflows, with optional desktop replay."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


def add(client, kind, name, dimensions, position):
    return client.invoke("mesh.add", type=kind, name=name, dimensions=dimensions, position=position)["id"]


def put_body(client, identifier, kind, **settings):
    return client.invoke("physics.configure", id=identifier, body={"kind": kind, **settings})


def paint_test(client, output):
    client.invoke("scene.new")
    canvas = add(client, "plane", "Paint canvas", [3, 3, .01], [0, 0, .3])
    client.invoke("view.set", workspace="paint", target=[0, 0, .3], pitch=1.1, distance=6)
    blank = output / "Paint input replay.meshshade"
    client.invoke("scene.save", path=str(blank))

    client.invoke("paint.fill", id=canvas, channel="base_color", value=[.12, .33, .29])
    before = client.invoke("paint.export", id=canvas, directory=str(output), prefix="before")["maps"]
    kwargs = {"id": canvas, "channel": "normal", "radius": .31, "value": [.9, .9, .9],
              "dabs": [{"center": [.41, 0, 0], "normal": [0, 0, 1], "pressure": .85}], "symmetry": 1}
    client.invoke("paint.stroke", **kwargs, brush="raised")
    client.invoke("paint.contact", id=canvas, channel="roughness", reach=.35, radius=.12,
                  path=[[-.7, -.48, .37], [.75, -.45, .37]], value=[.25, .25, .25], steps=10)
    client.invoke("paint.stroke", id=canvas, channel="metallic", radius=.21, value=[.9, .9, .9],
                  dabs=[{"center": [0, .5, 0], "normal": [0, 0, 1]}])
    client.invoke("paint.stroke", id=canvas, channel="emissive", radius=.19, value=[.3, .02, .02],
                  dabs=[{"center": [0, -.52, 0], "normal": [0, 0, 1]}])
    client.invoke("paint.diffuse", id=canvas, channel="emissive", steps=18, flow=.72, drying=.12,
                  runoff=.8, flow_direction=[1, 0, 0])
    downhill = client.invoke("paint.export", id=canvas, directory=str(output), prefix="downhill")
    client.invoke("history.undo")
    client.invoke("paint.diffuse", id=canvas, channel="emissive", steps=18, flow=.72, drying=.12,
                  runoff=.8, flow_direction=[-1, 0, 0])
    after = client.invoke("paint.export", id=canvas, directory=str(output), prefix="after")["maps"]
    for channel in ("normal", "orm", "emissive"):
        assert Path(before[channel]).read_bytes() != Path(after[channel]).read_bytes(), channel
    assert Path(downhill["maps"]["emissive"]).read_bytes() != Path(after["emissive"]).read_bytes()

    client.invoke("paint.stroke", **kwargs, brush="erase")
    cleared = client.invoke("paint.export", id=canvas, directory=str(output), prefix="erase")["maps"]
    assert Path(cleared["normal"]).read_bytes() != Path(after["normal"]).read_bytes()
    client.invoke("history.undo")
    file = output / "Paint channels.meshshade"
    client.invoke("scene.save", path=str(file))
    client.invoke("scene.new")
    client.invoke("scene.open", path=str(file))
    restored = client.invoke("paint.export", id=canvas, directory=str(output), prefix="restored")
    assert set(client.invoke("scene.inspect")["objects"][0]["material"]["paint_channels"]) == {
        "base_color", "normal", "roughness", "metallic", "emissive"}
    assert Path(restored["maps"]["normal"]).read_bytes() == Path(after["normal"]).read_bytes()
    for mode in ("raster", "path"):
        rendered = output / (mode + ".png")
        result = client.invoke("render.image", path=str(rendered), width=260, height=220, mode=mode, samples=12)
        assert rendered.read_bytes().startswith(b"\x89PNG") and result["width"] == 260
    return blank


def dynamics_test(client, output):
    client.invoke("scene.new")
    floor = add(client, "box", "Floor", [10, 10, .35], [0, 0, -.19])
    cube = add(client, "box", "Rigid emitter", [1, 1, 1], [0, 0, 2.3])
    joint = add(client, "box", "Fixed body", [.7, .8, .8], [-3, 0, 2.6])
    cloth = add(client, "plane", "Pinned cloth", [1.8, 1.6, .01], [2.6, 0, 1.9])
    soft = add(client, "plane", "Soft membrane", [1.5, 1.5, .01], [-2.7, -1.9, 1.7])
    particles = add(client, "box", "Particle fountain", [.3, .3, .2], [0, 2.3, .4])
    canvas = add(client, "plane", "Static paint receiver", [2.2, 2.2, .01], [0, 0, 0])
    put_body(client, floor, "collider", shape="box")
    put_body(client, cube, "rigid")
    put_body(client, joint, "rigid", joint="fixed", joint_target=floor)
    put_body(client, cloth, "cloth", pin="top_y")
    put_body(client, soft, "soft", pin="top_y")
    put_body(client, particles, "particles", particle_count=48)
    baked = client.invoke("physics.bake", frames=36, fps=24, substeps=5, wind=[1, 1, 0])
    assert {entry["kind"] for entry in baked["tracks"]} == {"rigid", "cloth", "soft", "particles"}

    def frame(index, identifier, mesh=False):
        return client.invoke("physics.frame", frame=index, id=identifier, mesh=mesh)["actors"][0]

    assert .45 < frame(33, cube)["position"][2] < .60
    assert abs(frame(33, joint)["position"][2] - 2.6) < .05
    assert min(p[2] for p in frame(31, cloth, True)["mesh"]["positions"]) < -.6
    assert min(p[2] for p in frame(32, soft, True)["mesh"]["positions"]) < -.16
    assert frame(31, particles)["vertices"] == 48 * 6

    painted = client.invoke("paint.contact", id=canvas, emitter_id=cube, channel="base_color",
                            radius=.2, reach=.65, last_frame=35, value=[.86, .55, .18], steps=12)
    assert painted["contacts"] > 1 and painted["material"]["paint_channels"] == ["base_color"]
    assert client.invoke("physics.inspect")["cache"]["frames"] == 36
    client.invoke("view.set", workspace="physics", physics_frame=1, target=[0, 0, 1], distance=10)
    file = output / "Dynamics replay.meshshade"
    client.invoke("scene.save", path=str(file))
    client.invoke("scene.new")
    client.invoke("scene.open", path=str(file))
    assert client.invoke("physics.inspect")["frame"] == 1
    assert client.invoke("physics.apply", id=cube, frame=31)["applied"] == 1
    assert client.invoke("physics.inspect")["cache"] is None
    client.invoke("history.undo")
    assert client.invoke("physics.inspect")["cache"]["frames"] == 36
    return file


def fluid_test(client, kind):
    client.invoke("scene.new")
    inlet = add(client, "box", kind.title() + " source", [.52, .52, .52], [0, 0, .08])
    domain = add(client, "box", kind.title() + " domain", [2, 2, 2], [0, 0, .5])
    put_body(client, inlet, "fluid_source", fluid_type=kind, fluid_inflow=kind != "liquid")
    put_body(client, domain, "fluid_domain", fluid_type=kind, fluid_resolution=24)
    assert client.invoke("physics.bake", frames=12)["frames"] == 12
    start = client.invoke("physics.frame", id=domain, frame=1, mesh=True)["actors"][0]["mesh"]
    end = client.invoke("physics.frame", id=domain, frame=12, mesh=True)["actors"][0]["mesh"]
    assert end["indices"] and start["positions"] != end["positions"], kind


def replay_editor(app, output, project, replay, name):
    events = output / (name + "-events.json")
    report = output / (name + "-report.json")
    events.write_text(json.dumps(replay), encoding="utf-8")
    subprocess.run([str(app), "--open", str(project), "--smoke", "90", "--smoke-input", str(events),
                    "--smoke-report", str(report), "--capture", str(output / (name + ".png"))],
                   check=True, timeout=90)
    return json.loads(report.read_text(encoding="utf-8"))


def main():
    cli = Path(sys.argv[1]).resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with tempfile.TemporaryDirectory() as directory:
        output = Path(directory)
        with Client(str(cli)) as client:
            canvas = paint_test(client, output)
            physics = dynamics_test(client, output)
            for kind in ("liquid", "smoke", "fire"):
                fluid_test(client, kind)
        if len(sys.argv) > 2:
            app = Path(sys.argv[2]).resolve()
            painted = replay_editor(app, output, canvas, [{"frame": 1, "mouse": [570, 458]},
                {"frame": 3, "left": True}, {"frame": 5, "mouse": [639, 453]}, {"frame": 8, "left": False},
                {"frame": 42, "mouse": [576, 530]}, {"frame": 45, "left": True}, {"frame": 48, "left": False}], "Paint")
            assert painted["modified"]
            assert painted["scene"]["objects"][0]["material"]["paint_channels"] == ["base_color"]
            assert painted["scene"]["document_stamp"] >= 3
            playing = replay_editor(app, output, physics, [{"frame": 5, "key": "play"},
                {"frame": 8, "key": "play", "down": False}], "Physics")
            assert playing["view"]["physics_frame"] > 1
    print("PBR paint, Shaderixel exchange, contact, dynamics, fluids and Vulkan verified.")


if __name__ == "__main__":
    main()
