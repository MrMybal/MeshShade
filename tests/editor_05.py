# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the installed editor through its hidden ImGui input replay."""

import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path


def x_handle_pixel(x):
    # The project fixture is centered in the default 1440×880 modeling viewport.
    yaw, pitch = -1.2, 0.42
    distance = 6 - x * math.cos(yaw) * math.cos(pitch)
    scale = 400.5 / (math.tan(math.radians(37) / 2) * distance)
    return [579 - math.sin(yaw) * x * scale, 454.5 + math.sin(pitch) * math.cos(yaw) * x * scale]


def shortcut(name):
    return [{"frame": 10, "key": name, "ctrl": True},
            {"frame": 13, "key": name, "ctrl": False, "down": False}]


def run_editor(app, folder, project, events, frames=34):
    event_file = folder / "events.json"
    report_file = folder / "report.json"
    event_file.write_text(json.dumps(events), encoding="utf-8")
    command = [str(app), "--smoke", str(frames), "--smoke-input", str(event_file),
               "--smoke-report", str(report_file)]
    if project:
        command.extend(["--open", str(project)])
    subprocess.run(command, check=True, timeout=90)
    return json.loads(report_file.read_text(encoding="utf-8"))


def main():
    app = Path(sys.argv[1]).resolve()
    cli = app.parent / "bin" / ("meshshade-cli.exe" if app.suffix == ".exe" else "meshshade-cli")
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client

    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        fixture = folder / "Editor fixture.meshshade"
        with Client(str(cli)) as client:
            box = client.invoke("mesh.add", type="box", name="Gizmo target", dimensions=[1.8, 1.3, 1.2],
                                position=[0, 0, 1.1])
            client.invoke("object.select", id=box["id"])
            client.invoke("view.set", target=[0, 0, 1.1], yaw=-1.2, pitch=0.42, distance=6, workspace="model")
            client.invoke("scene.save", path=str(fixture))

        welcome = run_editor(app, folder, None, [], 5)
        assert welcome["welcome"] and not welcome["scene"]["objects"]
        blank = run_editor(app, folder, None, shortcut("new"), 17)
        assert not blank["welcome"] and not blank["scene"]["objects"] and not blank["modified"]

        drag = [{"frame": 1, "mouse": x_handle_pixel(0.28)}, {"frame": 3, "left": True},
                {"frame": 5, "mouse": x_handle_pixel(0.81)}, {"frame": 7, "left": False}]
        guarded = run_editor(app, folder, fixture, drag + shortcut("new"))
        position = guarded["scene"]["objects"][0]["position"]
        assert abs(position[0] - 0.53) < 0.04 and position[1] == 0 and abs(position[2] - 1.1) < 0.0001, position
        assert guarded["modified"] and guarded["pending_project"]

        undone = run_editor(app, folder, fixture, drag + shortcut("undo"))
        assert undone["scene"]["objects"][0]["position"][0] == 0 and not undone["modified"]
        cancelled = run_editor(app, folder, fixture, drag[:3] + [{"frame": 6, "key": "escape"}, drag[-1]])
        assert cancelled["scene"]["objects"][0]["position"][0] == 0 and not cancelled["modified"]

        saved = run_editor(app, folder, fixture, drag + shortcut("save"), 70)
        assert not saved["modified"]
        with Client(str(cli)) as client:
            client.invoke("scene.open", path=str(fixture))
            position = client.invoke("scene.inspect")["objects"][0]["position"]
            assert abs(position[0] - 0.53) < 0.04, position
    print("Native editor startup, drag, undo, cancel, project protection and save verified.")


if __name__ == "__main__":
    main()
