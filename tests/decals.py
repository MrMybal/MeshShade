# SPDX-License-Identifier: GPL-3.0-or-later
"""Native profiles, filtering, projector updates, UV decals and exchange."""
from pathlib import Path
import json
import math
import os
import struct
import sys
import tempfile
from PIL import Image, ImageDraw

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError, rectangle


def reject(fn, **args):
    try:
        fn(**args)
    except (MeshShadeError, ValueError):
        return
    raise AssertionError(args)


def procedural(c):
    outline = [[-1,-1], [1,-1], [1,1], [.5,1], [.5,.1], [-1,.1]]
    panel = c.extrude(outline, .25)
    top = c.faces(panel, normal=[0,0,1], angle=0)
    assert len(top) == 4
    slot = c.invoke("material.add", id=panel, name="Top")["slot"]
    c.assign_where(panel, slot, normal=[0,0,1], angle=1, slot=0)
    assert c.faces(panel, slot=slot) == top
    c.invoke("history.undo")
    assert not c.faces(panel, slot=slot)
    reject(c.extrude, profile=[[0,0],[1,1],[1,0],[0,1]], height=.2)
    reject(c.tube, path=[[0,0,0],[0,0,0]], radius=.3)
    reject(c.tube, path=[[0,0,0],[0,0,1],[0,0,0]], radius=.3)
    reject(c.loft, sections=[outline, rectangle(1,1)], path=[[0,0,0],[0,0,1]])
    c.panel(2, 1, .2, bevel=.05, chamfer=.11)
    c.beam([0,0,0], [1,2,3], .25, chamfer=.06)
    c.sweep(rectangle(.2,.3), [[0,0,0],[1,0,0],[2,1,1]], up=[1,0,0], twist=20)
    c.tube([[0,0,0],[1,0,0],[2,1,1]], .13, end_radius=.05, sides=18)
    for o in c.invoke("scene.inspect")["objects"]:
        mesh = c.invoke("mesh.read", id=o["id"])
        assert len(mesh["positions"]) == len(mesh["uv"])
        assert all(math.isfinite(x) for p in mesh["positions"] for x in p)
        assert len(mesh["indices"]) == o["triangles"]*3
        assert max(mesh["indices"]) < len(mesh["positions"])
    print("Profiles, tapered tubes, face filters, undo and invalid inputs verified.")


def decals(c, folder):
    call = c.invoke
    call("scene.new")
    file = folder / "ring.png"
    pixels = Image.new("RGBA", (256,192), (255,0,0,0))
    draw = ImageDraw.Draw(pixels)
    draw.ellipse((22,3,242,189), fill=(255,18,4,255))
    draw.ellipse((90,58,168,132), fill=(255,12,4,0))
    pixels.save(file)
    plate = call("mesh.add", type="box", dimensions=[4,3,.8], position=[0,0,.4])["id"]
    call("material.set", id=plate, color=[.03,.12,.87], roughness=.65, metallic=0)
    geometry = call("mesh.read", id=plate)
    reject(c.project_decal, target=plate, image=file, position=[0,0,3], dimensions=[1,1,.1])
    d = c.project_decal(plate, file, [0,0,.8], [2.6,1.95,.3], normal=[0,0,1])
    assert call("mesh.read", id=plate) == geometry
    clip = call("mesh.read", id=d)
    assert all(0 <= v <= 1 for uv in clip["uv"] for v in uv)
    assert all(abs(p[0]) <= 1.301 and abs(p[1]) <= .976 for p in clip["positions"])
    call("object.transform", id=plate, position=[10,10,.4])
    assert not call("mesh.read", id=d)["indices"]
    call("history.undo")
    assert call("mesh.read", id=d) == clip
    call("view.set", target=[0,0,.8], distance=3.12, pitch=1.42, yaw=-1.57)
    project = folder / "test.meshshade"
    call("scene.save", path=str(project))
    assert json.loads(project.read_text())["version"] == 7
    call("scene.open", path=str(project))
    assert call("mesh.read", id=d) == clip
    for mode, backend in [("raster","auto"), ("path","auto"), ("path","software")]:
        png = folder / (mode + backend + ".png")
        stats = call("render.image", path=str(png), mode=mode, ray_backend=backend,
                     width=384, height=256, samples=16)
        with Image.open(png) as render:
            hole, ink = [render.getpixel(p) for p in [(192,128),(270,128)]]
            assert hole[2] > 2*hole[0] and ink[0] > 2*ink[2], (hole, ink)
        print(stats["backend"], "RGBA verified")
    call("decal.set", id=d, opacity=.7, order=4)
    preset = folder / "ring.decal.json"
    call("decal.export_preset", id=d, path=str(preset))
    assert json.loads(preset.read_text())["maps"]["base_color"] == file.name
    quad = c.mesh_decal(preset, position=[0,1,.802], dimensions=[.4,.4,.01])
    wall = c.project_decal(plate, file, [0,-1.5,.4], [.5,.45,.2], normal=[0,-1,0])
    assert call("decal.freeze", id=wall)["decal"]["mode"] == "mesh"
    assert call("decal.clear", id=wall).get("decal") is None
    call("object.remove", id=wall)
    asset = call("mesh.add", type="plane")["id"]
    assert c.mesh_decal(file, obj=asset) == asset
    call("object.remove", id=asset)
    blender = bool(os.getenv("MESHSHADE_BLENDER"))
    result = c.export_decals(folder/"Exchange", glb=blender, unreal=blender)
    doc = json.loads(result.read_text(encoding="utf-8"))
    assert [i["mode"] for i in doc["decals"]] == ["projected","mesh"]
    assert doc["decals"][0]["maps"] == doc["decals"][1]["maps"]
    assert all(abs(d["opacity"]-.7) < 1e-5 for d in doc["decals"])
    if blender:
        assert (result.parent/doc["decals"][1]["fbx"]).is_file()
        assert (result.parent/"unreal_decals.py").is_file()
        with (result.parent/doc["scene"]).open("rb") as stream:
            n = struct.unpack_from("<I",stream.read(20),12)[0]
            glb = json.loads(stream.read(n))
        layers = [m for m in glb["materials"] if m.get("alphaMode") == "BLEND"]
        assert len(layers)==2 and all(abs(m["pbrMetallicRoughness"]["baseColorFactor"][3]-.7)<1e-5 for m in layers)
    call("object.remove", id=plate)
    assert [o["id"] for o in call("scene.inspect")["objects"]] == [quad]
    call("history.undo")
    assert len(call("scene.inspect")["objects"]) == 3
    print("Decal presets, persistence, placement, conversion and exchange verified.")


if __name__ == "__main__":
    with Client(str(cli)) as client, tempfile.TemporaryDirectory() as temp:
        procedural(client)
        decals(client, Path(temp))
