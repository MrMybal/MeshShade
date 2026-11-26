# SPDX-License-Identifier: GPL-3.0-or-later
"""Build an integrated test scene through the installed MeshShade Python SDK."""

import math
import struct
import sys
import zlib
from pathlib import Path


def png(path, pixel, size=128):
    def chunk(kind, value):
        return struct.pack(">I", len(value)) + kind + value + struct.pack(">I", zlib.crc32(kind + value))
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            rows.extend(pixel(x, y))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def surface(x, y):
    wave = math.sin(y * 0.81 + math.sin(x * 0.25)) * 0.5 + math.sin(y * 1.67 + x * 0.02) * 0.25
    return 175 + int(wave * 23), 101 + int(wave * 19), 47 + int(wave * 12), 255


def build(client, output):
    maps = output / "Materials"
    maps.mkdir(parents=True, exist_ok=True)
    png(maps / "Brushed_BaseColor.png", surface)
    png(maps / "Brushed_Normal.png", lambda x, y: (128, 128 + int(5 * math.sin(y * 0.81)), 255, 255))
    png(maps / "Brushed_OcclusionRoughnessMetallic.png", lambda x, y: (255, 73 + (y % 7) * 3, 188, 255))

    client.invoke("scene.new")

    def color(obj, rgb, roughness=0.45, metallic=0.05):
        client.invoke("material.set", id=obj["id"], color=rgb, roughness=roughness, metallic=metallic)

    def box(name, size, xyz, rgb):
        result = client.invoke("mesh.add", type="box", name=name, dimensions=size, position=xyz)
        color(result, rgb)
        return result

    stage = box("Studio platform", [7.6, 4.75, 0.19], [0, 0, 0.09], [0.21, 0.22, 0.23])
    client.invoke("mesh.blender_edit", id=stage["id"], method="bevel", value=0.043)
    box("Sculpture plinth", [2.35, 1.83, 0.44], [-0.55, 0.13, 0.41], [0.31, 0.32, 0.32])
    sculpture = client.invoke("mesh.add", type="knot", name="Trefoil • sculpture", dimensions=[2.03, 1.57, 1.36],
                              position=[-0.55, 0.13, 1.33])
    color(sculpture, [0.23, 0.43, 0.36], 0.31, 0.22)
    center = client.invoke("mesh.read", id=sculpture["id"])["positions"][0]
    client.invoke("mesh.stroke", id=sculpture["id"], brush="clay", radius=0.26, strength=0.055,
                  dabs=[{"center": center, "pressure": 0.8}])

    box("Vessel plinth", [1.48, 1.36, 0.43], [1.42, -0.76, 0.40], [0.24, 0.25, 0.26])
    vessel = client.invoke("plugin.lathe.vessel", radius=0.54, height=1.35, segments=112)
    client.invoke("object.transform", id=vessel["id"], position=[1.42, -0.76, 0.615])
    client.invoke("mesh.blender_edit", id=vessel["id"], method="uv")
    client.invoke("material.shaderixel_textures", id=vessel["id"], directory=str(maps), prefix="Brushed")

    box("Machining exhibit", [1.62, 1.20, 0.35], [-2.47, -1.10, 0.361], [0.24, 0.25, 0.26])
    slab = {"kind": "box", "size": [1.22, 0.69, 0.25]}
    fillet = {"kind": "fillet", "radius": 0.045, "input": slab}
    hole = {"kind": "cylinder", "radius": 0.17, "height": 0.42, "at": [0.75, 0.34, -0.08]}
    solid = client.invoke("cad.set", name="Machined plate • OCCT solid",
                         recipe={"kind": "cut", "a": fillet, "b": hole})
    client.invoke("object.transform", id=solid["id"], position=[-3.07, -1.44, 0.536])
    client.invoke("material.shaderixel_import", id=solid["id"])
    client.invoke("cad.export_step", path=str(output / "Machined-plate.step"), id=solid["id"])

    graph = {"output": 2, "nodes": [
        {"id": 1, "op": "primitive", "inputs": [], "params": {"type": "box", "dimensions": [0.19, 0.45, 1.55]},
         "ui": [45, 75]},
        {"id": 2, "op": "array", "inputs": [1], "params": {"count": 10, "step": [0.43, 0, 0]}, "ui": [300, 75]},
    ]}
    fence = client.invoke("graph.set", name="Screen • procedural array", graph=graph, position=[-2.82, 1.54, 0.97])
    color(fence, [0.34, 0.39, 0.38], 0.6)

    wall = client.invoke("architecture.element", name="Exhibit wall • IFC", **{"class": "IfcWall"},
                         dimensions=[1.76, 0.14, 1.72], position=[2.49, 1.52, 1.05])
    color(wall, [0.52, 0.50, 0.45], 0.7)
    client.invoke("architecture.export_ifc", id=wall["id"], path=str(output / "Exhibit-wall.ifc"))
    beam = client.invoke("architecture.element", name="Roof beam • IFC", **{"class": "IfcBeam"},
                         dimensions=[2.17, 0.28, 0.25], position=[2.41, 1.42, 1.95])
    color(beam, [0.52, 0.55, 0.56], 0.45)

    client.invoke("light.set", slot=0, kind="area", vector=[-3.0, -4.0, 6.0], color=[1, 0.87, 0.76],
                  intensity=68, radius=1.35)
    client.invoke("light.set", slot=1, kind="area", vector=[3.0, 0.5, 4.2], color=[0.54, 0.79, 1],
                  intensity=23, radius=0.85)
    client.invoke("light.environment", sky=0.55)
    client.invoke("object.select", id=sculpture["id"])
    client.invoke("view.set", target=[0, 0.15, 0.75], yaw=-1.225, pitch=0.54, distance=11.3, workspace="model")
    client.invoke("scene.save", path=str(output / "Studio.meshshade"))
    return client.invoke("render.image", path=str(output / "Studio.png"), width=1080, height=680, samples=48)


if __name__ == "__main__":
    cli = Path(sys.argv[1]).resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    output = Path(sys.argv[2]).resolve()
    output.mkdir(parents=True, exist_ok=True)
    with Client(str(cli)) as session:
        print(build(session, output))
