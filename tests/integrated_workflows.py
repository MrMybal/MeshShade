# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the installed editor runtime through the public Python SDK."""

import json
import math
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def rgba_png(path, width, height, pixel):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    rows = b"".join(b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def verify_png(path, width, height):
    data = path.read_bytes()
    assert data.startswith(b"\x89PNG\r\n\x1a\n")
    assert struct.unpack(">II", data[16:24]) == (width, height)
    assert len(data) > 1600, f"Render looks empty: {path}"


def test_scene(client, folder, expect_hardware=False):
    obj = client.invoke("mesh.add", type="sphere", name="Sculpt study")["id"]
    level = client.invoke("mesh.subdivide", id=obj)
    assert level["sculpt_level"] == 1 and level["sculpt_levels"] == 2
    client.invoke("mesh.stroke", id=obj, brush="mask", radius=0.25, strength=1,
                  dabs=[{"center": [0, 0, 0.5]}, {"center": [0.08, 0, 0.49], "pressure": 0.7}])
    client.invoke("mesh.stroke", id=obj, brush="clay", radius=0.3, strength=0.034, symmetry=1,
                  dabs=[{"center": [0.5, 0, 0], "pressure": 0.8}, {"center": [0.49, 0.09, 0], "pressure": 0.5}])
    saved = folder / "sculpt.meshshade"
    client.invoke("scene.save", path=str(saved))
    sculpt = json.loads(saved.read_text(encoding="utf8"))["objects"][0]
    assert any(mask > 0 for mask in sculpt["sculpt_levels"][1]["mask"])
    assert client.invoke("history.undo")["changed"]
    assert client.invoke("history.redo")["changed"]
    triangle = client.invoke("mesh.create", name="Face extrusion fixture",
        positions=[[0, 0, 0], [1, 0, 0], [0, 1, 0]], indices=[0, 1, 2])
    client.invoke("mesh.transform_vertices", id=triangle["id"], operation="translate", vertices=[1], value=[0.5, 0, 0])
    assert client.invoke("mesh.read", id=triangle["id"])["positions"][1] == [1.5, 0, 0]
    extruded = client.invoke("mesh.blender_edit", id=triangle["id"], method="extrude", faces=[0], value=0.2)
    assert extruded["triangles"] >= 7
    client.invoke("object.remove", id=triangle["id"])

    source = client.invoke("mesh.add", type="box", name="Bevel fixture", position=[4, 0, .5])["id"]
    other = client.invoke("mesh.add", type="box", position=[4.5, 0, .85])["id"]
    cut = client.invoke("mesh.blender_edit", id=source, method="cut", operand=other)
    assert cut["triangles"] > 12
    client.invoke("mesh.blender_edit", id=source, method="uv")
    glb = folder / "geometry.glb"
    client.invoke("scene.export_file", id=source, path=str(glb))
    assert glb.read_bytes()[:4] == b"glTF"
    assert client.invoke("scene.import_file", path=str(glb))["imported"] == 1

    graph = client.invoke("graph.set", name="Procedural rack", position=[-3, 0, .9])
    assert graph["source"] == "graph" and graph["triangles"] == 108
    network = graph["design"]
    network["nodes"][1]["params"]["count"] = 5
    graph = client.invoke("graph.set", id=graph["id"], graph=network)
    assert graph["triangles"] == 60
    network["nodes"][1]["inputs"] = [2]
    try:
        client.invoke("graph.set", id=graph["id"], graph=network)
    except MeshShadeError as error:
        assert error.code == "GraphCycle"
    else:
        raise AssertionError("Graph accepted an evaluation cycle")

    recipe = {"kind": "cut", "a": {"kind": "box", "size": [1.5, 1, 0.3]},
              "b": {"kind": "cylinder", "radius": 0.17, "height": 0.4, "at": [0.75, 0.5, -0.05]}}
    solid = client.invoke("cad.set", name="Drilled plate", recipe=recipe)
    exact_volume = (1.5 - math.pi * 0.17**2) * 0.3
    assert math.isclose(solid["design"]["volume_m3"], exact_volume, rel_tol=1e-8)
    step = folder / "plate.step"
    client.invoke("cad.export_step", id=solid["id"], path=str(step))
    assert step.read_bytes().startswith(b"ISO-10303-21;")
    restored = client.invoke("cad.import_step", path=str(step))
    assert restored["design"]["recipe"]["kind"] == "brep"
    assert math.isclose(restored["design"]["volume_m3"], exact_volume, rel_tol=1e-8)
    client.invoke("cad.export_step", id=restored["id"], path=str(folder / "plate-copy.step"))

    wall = client.invoke("architecture.element", **{"class": "IfcWall"}, name="West wall",
                         dimensions=[2.4, 0.2, 2.7], position=[0, 3, 1.35])
    ifc = folder / "building.ifc"
    client.invoke("architecture.export_ifc", id=wall["id"], path=str(ifc))
    assert b"IFCWALL" in ifc.read_bytes()
    assert client.invoke("architecture.import_ifc", path=str(ifc))["imported"] == 1
    assert client.invoke("scene.inspect")["objects"][-1]["design"]["class"] == "IfcWall"

    assert not client.invoke("plugins.list")["errors"]
    vessel = client.invoke("plugin.lathe.vessel", radius=0.55, height=1.2, segments=48)
    assert vessel["triangles"] > 800
    client.invoke("object.transform", id=vessel["id"], position=[0, -1.7, 0])

    rgba_png(folder / "tint_BaseColor.png", 8, 8,
             lambda x, y: (128 + 15 * x, 63 + 8 * y, 36, 255))
    rgba_png(folder / "tint_Normal.png", 8, 8,
             lambda x, y: (128 + 5 * (x % 2), 128, 255, 255))
    rgba_png(folder / "tint_OcclusionRoughnessMetallic.png", 8, 8,
             lambda x, y: (255, 38 + 20 * y, 230, 255))
    rgba_png(folder / "tint_Emissive.png", 8, 8,
             lambda x, y: (45 if x == y else 0, 5, 0, 255))
    client.invoke("mesh.blender_edit", id=vessel["id"], method="uv")
    material = client.invoke("material.shaderixel_textures", id=vessel["id"], directory=str(folder), prefix="tint")
    assert material["material"]["textures_ready"] and len(material["material"]["textures"]) == 5
    client.invoke("scene.save", path=str(folder / "workflows.meshshade"))
    saved_material = json.loads((folder / "workflows.meshshade").read_text(encoding="utf8"))["objects"][-1]["material"]
    assert saved_material["textures"]["base_color"] == "tint_BaseColor.png"
    client.invoke("scene.open", path=str(folder / "workflows.meshshade"))
    client.invoke("light.set", slot=1, kind="area", vector=[1, -3, 4], color=[0.6, 0.78, 1], intensity=20, radius=0.7)
    assert client.invoke("light.inspect")["lights"][1]["kind"] == "area"
    view = {"target": [0, 0, 0.9], "distance": 8}
    for name, mode, backend in (("raster", "raster", "auto"), ("portable", "path", "software"),
                                ("gpu", "path", "auto"), ("denoised", "path", "auto")):
        png = folder / f"{name}.png"
        result = client.invoke("render.image", path=str(png), width=380, height=240, samples=8,
                               mode=mode, ray_backend=backend, view=view, denoise=name == "denoised")
        verify_png(png, 380, 240)
        assert result["backend"] == {"raster": "vulkan-raster", "portable": "vulkan-software-bvh"}.get(
            name, "vulkan-ray-query" if expect_hardware else result["backend"])
        assert result["denoised"] == (name == "denoised")
        print(f"{name}: {result['backend']} on {result['gpu']}", flush=True)
    assert (folder / "raster.png").read_bytes() != (folder / "portable.png").read_bytes()
    assert (folder / "gpu.png").read_bytes() != (folder / "denoised.png").read_bytes()


if __name__ == "__main__":
    cli = str(Path(sys.argv[1]).resolve())
    options = sys.argv[2:]
    directory = next((arg for arg in options if arg != "--hardware"), None)
    if directory is not None:
        output = Path(directory).resolve()
        output.mkdir(parents=True, exist_ok=True)
        with Client(cli) as session:
            test_scene(session, output, "--hardware" in options)
    else:
        with tempfile.TemporaryDirectory() as temporary, Client(cli) as session:
            test_scene(session, Path(temporary), "--hardware" in options)
    print("Sculpt, Blender, graphs, OCCT/STEP, IFC, Python extensions, PBR and Vulkan passed.")
