# SPDX-License-Identifier: GPL-3.0-or-later
"""Shaderixel SXL data, instance isolation, shared maps and Vulkan/GLB appearance."""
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


def coating(root):
    textures = root / "Textures"
    textures.mkdir()
    for name, rgb in [("Patina", (130, 0, 128)), ("Deposit", (255, 0, 128)), ("Detail_N", (128, 128, 255))]:
        Image.new("RGB", (72, 32), rgb).save(textures / f"T_Test_{name}.png")

    def effect(op, **fields):
        graph = {"nodes": [{"op": op, "name": name} for name in fields]}
        params = [v + [1] if isinstance(v, list) else [v, 0, 0, 0] for v in fields.values()]
        return {"effect": {"enabled": True, "graph": json.dumps(graph), "params": params}}

    nodes = [effect("paramcolor", Oxide=[0, 0, 1], Paint=[1, 0, 0], Alloy=[0, 1, 0]),
             effect("param", Wear=0, Scuffs=0, Dust=0, Tile=1, Runoff=0, MacroScale=.5)]
    doc = json.dumps({"graph": {"nodes": nodes}}).encode()
    file = root / "Test_Patina.sxl"
    file.write_bytes(struct.pack("<4sIQ", b"SXL1", 2, len(doc)) + doc)
    return file


def exercise(client, root):
    call = client.invoke
    file = coating(root)
    obj = call("mesh.add", type="plane", dimensions=[4, 4, 1], position=[0, 0, 1])["id"]
    call("material.shaderixel_import", id=obj, path=str(file), parent="/Game/Test/M_Surface")
    slot = call("material.add", id=obj, copy_from=dict(id=obj, slot=0), name="Oxide")["slot"]
    assert slot == 1
    call("material.assign", id=obj, slot=1, all=True)
    for operation, params in [
            ("material.coating", dict(parameters=dict(Dust=1.1))),
            ("material.coating", dict(parent="../invalid")),
            ("material.add", dict(copy_from=dict(id=obj, slot=2))),
            ("material.shaderixel_import", dict(path=str(root / "absent.sxl")))]:
        try:
            call(operation, id=obj, **params)
        except MeshShadeError:
            continue
        raise AssertionError(operation)
    call("view.set", target=[0, 0, 1], distance=3, pitch=1.3, yaw=-1.57)
    for channel, params in enumerate([{"Wear": 0}, {"Wear": 1}, {"Dust": 1}]):
        result = call("material.coating", id=obj, slot=1, parameters=params)
        assert result["material"]["coating"]["parameters"]["Wear"] == 0
        maps = call("paint.export", id=obj, slot=1, directory=str(root), prefix="Baked")["maps"]
        with Image.open(maps["base_color"]) as image:
            assert image.size == (72, 32) and image.getpixel((0, 0))[channel] > 250
        for mode, backend in [("raster", "auto"), ("path", "auto"), ("path", "software")]:
            png = root / "panel.png"
            call("render.image", path=str(png), mode=mode, ray_backend=backend, width=128, height=96, samples=16)
            with Image.open(png) as render:
                rgb = render.getpixel((64, 48))[:3]
                assert rgb[channel] > 120 and rgb[channel] == max(rgb), (mode, backend, params, rgb)
    preset = root / "preset.json"
    call("material.shaderixel_export", id=obj, slot=1, path=str(preset))
    assert json.loads(preset.read_text())["textures"]["Patina"].replace("\\", "/") == "Textures/T_Test_Patina.png"
    call("material.shaderixel_import", id=obj, slot=1, path=str(preset))
    project = root / "project.meshshade"
    call("scene.save", path=str(project))
    assert json.loads(project.read_text())["version"] == 6
    call("scene.open", path=str(project))
    manifest = root / "instances.json"
    report = call("scene.export_unreal_materials", path=str(manifest))
    assert report == dict(slots=2, textures=3, instances=2), report
    doc = json.loads(manifest.read_text())
    assert doc["slots"][1]["name"] == "Oxide"
    assert doc["instances"][1]["parent"] == "/Game/Test/M_Surface"
    assert doc["instances"][0]["textures"] == doc["instances"][1]["textures"]
    assert doc["instances"][1]["parameters"]["Dust"] == 1
    if os.getenv("MESHSHADE_BLENDER"):
        glb = root / "surface.glb"
        call("scene.export_file", path=str(glb), animation=False)
        with glb.open("rb") as stream:
            length = struct.unpack_from("<I", stream.read(20), 12)[0]
            gltf = json.loads(stream.read(length))
        mat = next(m for m in gltf["materials"] if m["name"] == "Oxide")
        assert "normalTexture" in mat and "occlusionTexture" in mat, mat
        pbr = mat["pbrMetallicRoughness"]
        assert "metallicRoughnessTexture" in pbr and "baseColorTexture" in pbr
        assert all("bufferView" in image for image in gltf["images"])
    print("SXL, independent material slots, shared textures, Vulkan, PBR maps and manifest verified.")


def exercise_live(client, root):
    call = client.invoke
    call("scene.new")
    file = root / "Test_Patina.sxl"
    original = file.read_bytes()
    obj = call("mesh.add", type="box")["id"]
    call("material.shaderixel_import", id=obj, path=str(file), parent="/Game/Test/M_Surface", live=True)
    call("material.coating", id=obj, parameters={"VertexWear": 1, "Metallic": .5})
    mask = call("mesh.edge_mask", id=obj, include_mesh=True)
    assert mask["support_edges"] and set(mask["vertex_wear"]) == {0, 1}
    assert len(call("mesh.read", id=obj)["indices"]) == 36
    call("material.add", id=obj, copy_from=dict(id=obj, slot=0), name="Unlinked")
    path = root / "Live.json"
    call("scene.export_unreal_materials", path=str(path), live=True)
    first = path.read_bytes()
    assert [i["binding"] for i in json.loads(first)["instances"]] == [f"{obj}_0", f"{obj}_1"]
    assert call("scene.sync_links") == dict(updated=0, unreal=False, errors=[])
    file.write_bytes(original[:18])
    assert call("scene.sync_links")["errors"] and path.read_bytes() == first
    data = json.loads(original[16:])
    data["graph"]["nodes"][1]["effect"]["params"][0][0] = .75
    doc = json.dumps(data).encode()
    file.write_bytes(struct.pack("<4sIQ", b"SXL1", 2, len(doc)) + doc)
    assert call("scene.sync_links") == dict(updated=1, unreal=True, errors=[])
    after = json.loads(path.read_bytes())["instances"]
    assert after[1] == json.loads(first)["instances"][1]
    params = after[0]["parameters"]
    assert params["Wear"] == .75 and params["VertexWear"] == 1 and params["Metallic"] == .5
    call("material.coating", id=obj, parameters={"Wear": .25})
    Image.new("RGB", (90, 60), (45, 50, 55)).save(root / "Textures/T_Test_Patina.png")
    assert call("scene.sync_links") == dict(updated=1, unreal=True, errors=[])
    assert json.loads(path.read_bytes())["instances"][0]["parameters"]["Wear"] == .25
    current = next(o for o in call("scene.inspect")["objects"] if o["id"] == obj)
    assert [90, 60] in current["material"]["texture_sizes"].values()
    call("material.unlink", id=obj)
    call("scene.stop_unreal")
    final = path.read_bytes()
    file.write_bytes(original)
    for slot in [0, 1]:
        call("material.coating", id=obj, slot=slot, parameters={"VertexWear": 0})
    assert not call("mesh.edge_mask", id=obj)["enabled"]
    assert call("scene.sync_links") == dict(updated=0, unreal=False, errors=[]) and path.read_bytes() == final
    flat = call("mesh.add", type="plane")["id"]
    call("material.shaderixel_import", id=flat, path=str(file), parent="/Game/Test/M_Surface")
    call("material.coating", id=flat, parameters={"VertexWear": 1})
    mask = call("mesh.edge_mask", id=flat, include_mesh=True)
    assert not mask["support_edges"] and set(mask["vertex_wear"]) == {0}
    print("Convex edge masks, stable bindings, incomplete files, shared PNG reload and disconnect verified.")


if __name__ == "__main__":
    with Client(str(cli)) as client, tempfile.TemporaryDirectory() as temp:
        exercise(client, Path(temp))
        exercise_live(client, Path(temp))
