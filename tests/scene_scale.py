# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the scene-wide path buffers, native maps and polygon material assignments."""
import json
import os
from pathlib import Path
import struct
import sys
import tempfile

from PIL import Image

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError


def rejected(client, operation, **kwargs):
    try:
        client.invoke(operation, **kwargs)
    except MeshShadeError:
        return
    raise AssertionError(f"{operation} unexpectedly succeeded")


def materials(client, folder):
    positions, indices = [], []
    for i in range(40):
        v = len(positions)
        x = i - 39
        positions.extend([(x - .5, -.5, 1), (x + .5, -.5, 1),
                          (x + .5, .5, 1), (x - .5, .5, 1)])
        indices.extend([v, v + 1, v + 2, v, v + 2, v + 3])
    mesh = dict(name="Panels", positions=positions, indices=indices, face_sizes=[4] * 40,
                uv=[[-1, -1], [2, -1], [2, 2], [-1, 2]] * 40)
    rejected(client, "mesh.create", **mesh, face_materials=[1] * 40)
    rejected(client, "mesh.create", **mesh, face_materials=[0] * 80)
    obj = client.invoke("mesh.create", **mesh, materials=[dict(name=f"Panel {i}") for i in range(39)],
                        face_materials=list(range(39)) + [0])["id"]
    assert client.invoke("material.add", id=obj, name="Last")["slot"] == 39
    client.invoke("material.assign", id=obj, slot=39, triangles=[79])
    client.invoke("history.undo")
    client.invoke("history.redo")
    rejected(client, "material.assign", id=obj, slot=40, faces=[1])
    rejected(client, "material.assign", id=obj, slot=1, faces=[40])
    for i in range(40):
        path = folder / f"{i}.png"
        size = (2048, 1024) if i == 39 else (i + 1, 7)
        Image.new("RGB", size, (0, 255, 0) if i == 39 else (255, 0, 0)).save(path)
        maps = dict(emissive=str(path))
        if i == 39:
            maps["base_color"] = str(folder / "20.png")
        client.invoke("material.shaderixel_textures", id=obj, slot=i, maps=maps)
    saved = folder / "slots.meshshade"
    client.invoke("scene.save", path=str(saved))
    doc = json.loads(saved.read_text(encoding="utf-8"))
    item = doc["objects"][0]
    assert item["mesh"]["face_materials"] == list(range(40))
    assert item["extra_materials"][-1]["textures"]["emissive"] == "39.png"
    client.invoke("scene.open", path=str(saved))
    panel = client.invoke("scene.inspect")["objects"][0]
    assert panel["material_count"] == 40
    last = panel["extra_materials"][-1]
    assert last["textures_ready"] and last["texture_sizes"] == {"emissive": [2048, 1024], "base_color": [21, 7]}
    result = client.invoke("paint.export", id=obj, slot=39, directory=str(folder), prefix="Native")
    assert Image.open(result["maps"]["emissive"]).size == (2048, 1024)
    client.invoke("light.environment", sky=0)
    client.invoke("light.set", slot=0, kind="off")
    for mode, backend in [("path", "auto"), ("path", "software"), ("raster", "auto")]:
        png = folder / "panels.png"
        result = client.invoke("render.image", path=str(png), width=128, height=96, samples=2,
                               mode=mode, ray_backend=backend, view=dict(target=[0, 0, 1], pitch=1.2, distance=2))
        rgb = Image.open(png).getpixel((64, 48))[:3]
        print(result["backend"], result["texture_sets"], "sets, slot 39", rgb, flush=True)
        assert result["texture_sets"] == 40 and rgb[1] > 150 and max(rgb[0], rgb[2]) < 8
    if os.getenv("MESHSHADE_BLENDER"):
        glb = folder / "panels.glb"
        client.invoke("scene.export_file", path=str(glb), animation=False)
        with glb.open("rb") as file:
            length = struct.unpack_from("<I", file.read(20), 12)[0]
            header = json.loads(file.read(length))
        assert len(header["meshes"]) == 1
        primitives = header["meshes"][0]["primitives"]
        assert len({p["material"] for p in primitives}) == 40
        assert sum(header["accessors"][p["indices"]]["count"] for p in primitives) == 240
        print("GLB verified, one mesh and 40 materials", flush=True)
        blend = folder / "panels.blend"
        client.invoke("scene.export_file", path=str(blend), animation=False)
        client.invoke("scene.new", reset_history=True)
        client.invoke("scene.import_file", path=str(blend))
        client.invoke("scene.save", path=str(saved))
        restored = json.loads(saved.read_text(encoding="utf-8"))["objects"][0]
        assert restored["mesh"]["face_materials"] == list(range(40))


def profiles_and_paint(client, folder):
    client.invoke("scene.new", reset_history=True)
    rejected(client, "mesh.frame", dimensions=[1, .2, 1], thickness=.5)
    frame = client.invoke("mesh.frame", dimensions=[2, .2, 1], thickness=.1, chamfer=.1)
    assert frame["triangles"] == 64
    cable = client.invoke("mesh.cable", length=4, radius=.02, sag=.5, segments=32, sides=16)
    assert cable["triangles"] == 1056
    rejected(client, "mesh.cable", length=1, radius=.2, sag=2)
    big = client.invoke("mesh.cable", length=4, radius=.1, sides=1024, segments=1000)
    assert big["triangles"] == 2_050_048
    client.invoke("object.remove", id=big["id"])
    for obj in (frame, cable):
        data = client.invoke("mesh.read", id=obj["id"])
        assert len(data["uv"]) == len(data["positions"])
        assert max(data["indices"]) < len(data["positions"])
        assert all(0 <= v <= 1 for pair in data["uv"] for v in pair)
    # Both quads occupy the same UV tile, each with its own paint canvas.
    obj = client.invoke("mesh.create", name="Tile", positions=[
        [0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0],
        [2, 0, 0], [3, 0, 0], [3, 1, 0], [2, 1, 0]],
        uv=[[0, 0], [1, 0], [1, 1], [0, 1]] * 2, face_sizes=[4, 4],
        indices=[0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7],
        materials=[{}, {}, {}], face_materials=[0, 2])["id"]
    client.invoke("material.remove", id=obj, slot=1)
    assert client.invoke("mesh.read", id=obj)["face_materials"] == [0, 1]
    client.invoke("material.assign", id=obj, faces=[0], slot=1)
    assert client.invoke("mesh.read", id=obj)["face_materials"] == [1, 1]
    client.invoke("history.undo")
    client.invoke("material.shaderixel_bake", id=obj, slot=1, path=str(folder / "Tile.png"), resolution=64, rays=4)
    client.invoke("paint.resolution", id=obj, slot=1, resolution=1024)
    client.invoke("paint.fill", id=obj, slot=1, channel="base_color", value=[.8, .2, .1])
    rejected(client, "paint.resolution", id=obj, slot=1, resolution=128)
    saved = folder / "paint.meshshade"
    client.invoke("scene.save", path=str(saved))
    client.invoke("scene.open", path=str(saved))
    assert not client.invoke("paint.layers", id=obj)["layers"]
    assert client.invoke("paint.layers", id=obj, slot=1)["resolution"] == 1024
    result = client.invoke("paint.export", id=obj, slot=1, directory=str(folder), prefix="Paint")
    assert Image.open(result["maps"]["base_color"]).size == (1024, 1024)
    client.invoke("modifier.add", id=obj, type="array", parameters={"count": 2, "step": [0, 2, 0]})
    assert client.invoke("mesh.read", id=obj, evaluated=True)["face_materials"] == [0, 1, 0, 1]
    print("Profiles, material editing, modifier propagation and 1024 px paint verified", flush=True)


def large_scene(client, folder):
    client.invoke("scene.new", reset_history=True)
    # Isolate coverage from stochastic sky reflections at one sample per pixel.
    client.invoke("light.environment", sky=0)
    client.invoke("light.set", slot=0, kind="sun", vector=[0, 0, 1], intensity=3.141593)
    n = 250
    positions = [(x / n, y / n, .5) for y in range(n + 1) for x in range(n + 1)]
    indices = [j for y in range(n) for x in range(n) for i in [x + (n + 1) * y]
               for j in (i, i + 1, i + n + 2, i, i + n + 2, i + n + 1)]
    obj = client.invoke("mesh.create", name="Grid", positions=positions, indices=indices,
                        materials=[dict(color=rgb, metallic=0, roughness=.8) for rgb in ([1, 0, 0], [0, 1, 0])],
                        face_materials=[0, 1] * (n * n))
    for i in range(4):
        if i:
            obj = client.invoke("object.duplicate", id=obj["id"], offset=[0, 1, 0])
        client.invoke("mesh.array", id=obj["id"], count=6, step=[1, 0, 0])
    for backend in ("auto", "software"):
        png = folder / f"grid-{backend}.png"
        result = client.invoke("render.image", path=str(png), width=128, height=96, samples=1,
                               ray_backend=backend, view=dict(target=[3, 2, .5], pitch=1.2, distance=6))
        print(result["backend"], result["triangles"], "triangles", flush=True)
        assert result["triangles"] == 3_000_000
        with Image.open(png) as image:
            probes = [image.getpixel((x, y))[:3] for x in range(40, 88, 8) for y in range(32, 64, 8)]
            assert all(max(r, g) > 200 and b < 80 for r, g, b in probes), probes
            assert {r > g for r, g, b in probes} == {True, False}


if __name__ == "__main__":
    with Client(str(cli)) as client, tempfile.TemporaryDirectory() as temp:
        materials(client, Path(temp))
        profiles_and_paint(client, Path(temp))
        large_scene(client, Path(temp))
