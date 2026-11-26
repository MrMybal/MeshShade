# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the reused Shaderixel baker and verify that both Vulkan renderers consume the maps."""

import json
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client


def exercise(client, directory):
    base = client.invoke("mesh.add", type="box", name="Metal specimen",
                         dimensions=[1.5, 1.45, 1.32], position=[0, 0, .7])
    obj = base["id"]
    client.invoke("mesh.blender_edit", id=obj, method="bevel", value=.08)
    client.invoke("mesh.blender_edit", id=obj, method="uv")
    client.invoke("material.shaderixel_import", id=obj)
    client.invoke("view.set", target=[0, 0, .76], distance=4.05, pitch=.54, yaw=-.97)
    client.invoke("light.set", slot=1, kind="area", vector=[-2, -3, 4],
                  color=[.69, .8, 1], intensity=17, radius=.6)
    paths = {}
    for mode in ("raster", "path"):
        path = directory / f"Laiton-before-{mode}.png"
        client.invoke("render.image", path=str(path), mode=mode, width=520, height=360, samples=12)
        paths[mode] = path

    target = directory / "Laiton_MeshMaps.png"
    report = client.invoke("material.shaderixel_bake", id=obj, path=str(target), resolution=512, rays=18)
    assert report["attached"] and report["rgba"] == ["occlusion", "convexity", "concavity", "thickness"]
    data = target.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", data[16:24]) == (512, 512)
    for mode in ("raster", "path"):
        path = directory / f"Laiton-after-{mode}.png"
        rendered = client.invoke("render.image", path=str(path), mode=mode, width=520, height=360, samples=12)
        assert path.read_bytes() != paths[mode].read_bytes()
        print(rendered["backend"], rendered["gpu"])
    project = directory / "Shaderixel-metal.meshshade"
    client.invoke("scene.save", path=str(project))
    material = json.loads(project.read_text(encoding="utf-8"))["objects"][0]["material"]
    assert len(material["shaderixel"]["layers"]) == 3 and material["textures"]["mesh_maps"] == target.name
    client.invoke("scene.open", path=str(project))
    assert client.invoke("scene.inspect")["objects"][0]["material"]["textures_ready"]


def main():
    with Client(str(Path(sys.argv[1]).resolve())) as client:
        if len(sys.argv) > 2:
            output = Path(sys.argv[2]).resolve()
            output.mkdir(parents=True, exist_ok=True)
            exercise(client, output)
        else:
            with tempfile.TemporaryDirectory() as temporary:
                exercise(client, Path(temporary))
    print("Shaderixel baking, layer masks, UV texture persistence, raster and path tracing verified.")


if __name__ == "__main__":
    main()
