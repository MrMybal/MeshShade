# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify layered PBR authorship, model exchange and native UV painting."""

import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def assert_error(call, code):
    try:
        call()
    except Exception as error:
        assert getattr(error, "code", None) == code, error
    else:
        raise AssertionError(f"Expected {code}")


def pixel_export(client, object_id, folder, label):
    report = client.invoke("paint.export", id=object_id, directory=str(folder), prefix=label)
    return {channel: Path(path).read_bytes() for channel, path in report["maps"].items()}


def mesh_exchange(client, identifier, folder):
    export = folder / "Layer exchange.glb"
    assert client.invoke("scene.export_file", id=identifier, path=str(export))["exported"] == 1
    raw = export.read_bytes()
    magic, version, size = struct.unpack_from("<4sII", raw)
    assert magic == b"glTF" and version == 2 and size == len(raw)
    chunk_size, chunk_type = struct.unpack_from("<I4s", raw, 12)
    assert chunk_type == b"JSON"
    document = json.loads(raw[20:20 + chunk_size])
    material = document["materials"][0]
    assert material["pbrMetallicRoughness"]["baseColorTexture"]["index"] >= 0
    assert material["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"] >= 0
    assert material["normalTexture"]["index"] >= 0
    assert all("bufferView" in image for image in document["images"])


def check_stack(client, folder):
    plane = client.invoke("mesh.add", type="plane", dimensions=[3, 3, .01], position=[0, 0, .2])["id"]

    def layer(name):
        return client.invoke("paint.layer_add", id=plane, name=name)["layer_id"]

    def fill(identifier, color, channel="base_color"):
        return client.invoke("paint.fill", id=plane, layer_id=identifier, channel=channel, value=color)

    def stack():
        return client.invoke("paint.layers", id=plane)["layers"]

    under = layer("Ivory undercoat")
    top = layer("Blue overglaze")
    fill(under, [.84, .7, .45])
    before = pixel_export(client, plane, folder, "undercoat")
    fill(top, [.16, .39, .8])
    normal = [.7, .43, .98]
    fill(top, normal, channel="normal")
    fill(top, [.8, .8, .8], channel="metallic")
    client.invoke("paint.layer_set", id=plane, layer_id=top, opacity=.8, blend="screen")
    blended = pixel_export(client, plane, folder, "blend")
    assert blended["base_color"] != before["base_color"]
    fill(top, [0, 0, 0], channel="mask")
    hidden = pixel_export(client, plane, folder, "black-mask")
    assert hidden["base_color"] == before["base_color"]
    client.invoke("history.undo")
    assert pixel_export(client, plane, folder, "undo")["base_color"] == blended["base_color"]

    clone = client.invoke("paint.layer_duplicate", id=plane, layer_id=top, name="Blue copy")["layer_id"]
    client.invoke("paint.layer_move", id=plane, layer_id=clone, index=0)
    client.invoke("paint.layer_set", id=plane, layer_id=clone, locked=True, visible=False)
    assert_error(lambda: fill(clone, [1, 1, 1]), "PaintLayerLocked")
    assert [item["id"] for item in stack()] == [clone, under, top]
    client.invoke("paint.uv_stroke", id=plane, layer_id=top, channel="base_color", radius=.18,
                  channels={"base_color": [.8, .43, .12], "roughness": [.3, .3, .3], "metallic": [.2, .2, .2]},
                  dabs=[{"uv": [.4, .67]}, {"uv": [.49, .67]}, {"uv": [.54, .67]}])
    assert "roughness" in stack()[-1]["channels"]
    expected = stack()
    client.invoke("view.set", workspace="paint", paint_layout="split")
    filename = folder / "Layered surface.meshshade"
    client.invoke("scene.save", path=str(filename))
    assert json.loads(filename.read_text(encoding="utf-8"))["version"] == 2
    client.invoke("scene.new")
    client.invoke("scene.open", path=str(filename))
    assert stack() == expected
    assert client.invoke("view.inspect")["paint_layout"] == "split"
    mesh_exchange(client, plane, folder)
    assert {p["key"] for p in client.invoke("paint.brush_presets")["presets"]} >= {"gold", "copper", "rust"}
    client.invoke("paint.layer_set", id=plane, layer_id=clone, locked=False)
    client.invoke("paint.layer_remove", id=plane, layer_id=clone)
    assert len(stack()) == 2
    client.invoke("history.undo")
    assert len(stack()) == 3
    return filename


def check_editor(app, project, folder):
    events = folder / "uv-events.json"
    report = folder / "uv-report.json"
    events.write_text(json.dumps([
        {"frame": 1, "mouse": [850, 400]}, {"frame": 4, "left": True},
        {"frame": 9, "mouse": [915, 450]}, {"frame": 13, "left": False},
    ]), encoding="utf-8")
    subprocess.run([str(app), "--open", str(project), "--smoke", "68", "--smoke-input", str(events),
        "--smoke-report", str(report), "--capture", str(folder / "UV interaction.png")], check=True, timeout=90)
    result = json.loads(report.read_text(encoding="utf-8"))
    assert result["view"]["paint_layout"] == "split" and result["modified"]
    assert result["scene"]["objects"][0]["material"]["paint_layers"] == 3
    events.write_text(json.dumps([
        {"frame": 3, "key": "search", "ctrl": True, "shift": True},
        {"frame": 6, "key": "search", "ctrl": False, "shift": False, "down": False},
        {"frame": 12, "text": "Open UV canvas"},
        {"frame": 18, "key": "enter"}, {"frame": 21, "key": "enter", "down": False},
    ]), encoding="utf-8")
    subprocess.run([str(app), "--open", str(project), "--smoke", "35", "--smoke-input", str(events),
        "--smoke-report", str(report)], check=True, timeout=90)
    result = json.loads(report.read_text(encoding="utf-8"))
    assert result["view"]["paint_layout"] == "uv" and not result["modified"]


def main():
    cli = Path(sys.argv[1]).resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        with Client(str(cli)) as client:
            project = check_stack(client, folder)
        if len(sys.argv) > 2:
            check_editor(Path(sys.argv[2]).resolve(), project, folder)
    print("Layer order, blend modes, masks, locks, undo, multi-channel UV paint, GLB and native UI verified.")


if __name__ == "__main__":
    main()
