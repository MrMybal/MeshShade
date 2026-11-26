# SPDX-License-Identifier: GPL-3.0-or-later
"""Build editable examples for the modifier stack and manual retopology."""

import argparse
import math
from pathlib import Path
import sys

from build_paint_physics import primitive


def grid(client, name, xs, ys, height, position):
    vertices, faces, uv = [], [], []
    for y, v in enumerate(ys):
        for x, u in enumerate(xs):
            vertices.append([u, v, height(u, v)])
            uv.append([x / (len(xs) - 1), y / (len(ys) - 1)])
            if x and y:
                a = (y - 1) * len(xs) + x - 1
                b = a + len(xs)
                faces.extend((a, a + 1, b + 1, a, b + 1, b))
    return client.invoke("mesh.create", name=name, positions=vertices, uv=uv, indices=faces,
                         face_sizes=[4] * (len(faces) // 6), position=position)["id"]


def build(client, root):
    root.mkdir(parents=True, exist_ok=True)
    client.invoke("scene.new")
    base = primitive(client, "box", "Machined frame", [4.25, 3.65, .23], [0, 0, .19],
                     [.092, .125, .173], .35, .46)
    client.invoke("mesh.blender_edit", id=base, method="bevel", value=.09, segments=4)
    inset = primitive(client, "box", "Intake housing", [3.75, 3.16, .21], [0, 0, .35],
                      [.049, .15, .18], .38, .48)
    client.invoke("mesh.blender_edit", id=inset, method="bevel", value=.065, segments=3)
    for x in (-1.83, 1.83):
        for y in (-1.56, 1.56):
            primitive(client, "cylinder", "Fastener", [.22, .22, .11], [x, y, .325],
                      [.56, .34, .18], .31, .7)
    blade = grid(client, "Vent blade", [0, .59, 1.19, 1.54, 1.76], [-.28, -.15, .06, .22],
                 lambda x, y: .06 * y + .19 * math.sin((x / 1.76) * math.pi / 2) ** 4, [0, -1.17, .69])
    client.invoke("material.set", id=blade, color=[.206, .64, .61], roughness=.31, metallic=.43)
    client.invoke("modifier.set", id=blade, stack=[
        {"modifier": 1, "type": "mirror", "parameters": {"side": "positive", "merge": True}},
        {"modifier": 2, "type": "subdivision", "parameters": {"levels": 2}},
        {"modifier": 3, "type": "solidify", "parameters": {"thickness": .13}},
        {"modifier": 4, "type": "array", "parameters": {"count": 5, "step": [0, .565, 0]}},
    ])
    client.invoke("object.select", id=blade)
    client.invoke("view.set", workspace="model", model_panel="modifiers", target=[0, 0, .44],
                  yaw=-1.19, pitch=.72, distance=7.7)
    stack = root / "Vent-grille.meshshade"
    client.invoke("scene.save", path=str(stack))

    client.invoke("scene.new")
    xs = [-2 + i / 22 for i in range(89)]
    ys = [-1.75 + i / 24 for i in range(85)]
    target = grid(client, "Sculpted reference", xs, ys,
             lambda x, y: .22 + .39 * math.exp(-(x * x * .5 + y * y * .7))
             + .15 * math.sin(x * 3.9 + y * .6) * math.exp(-.85 * (y + .35) ** 2)
             + .065 * math.cos(y * 12.5 + x * 1.5), [0, 0, .11])
    client.invoke("material.set", id=target, color=[.23, .28, .34], roughness=.62, metallic=.18)
    client.invoke("retopo.start", target=target, name="Surface cage", offset=.004)
    corners = [client.invoke("retopo.point_add", origin=[x, y, 3], direction=[0, 0, -1])["point"]
               for x, y in [(-1.42, -.93), (1.30, -.93), (1.30, .92), (-1.42, .92)]]
    client.invoke("retopo.grid_patch", corners=corners, columns=12, rows=8)
    client.invoke("retopo.relax", iterations=2, factor=.36)
    client.invoke("view.set", workspace="retopo", target=[0, 0, .45], yaw=-1.18, pitch=.85, distance=7.6)
    cage = root / "Surface-cage.meshshade"
    client.invoke("scene.save", path=str(cage))
    mesh = client.invoke("retopo.finish", hide_target=True)["id"]
    client.invoke("scene.export_file", id=mesh, path=str(root / "Surface-cage.blend"))
    client.invoke("scene.export_file", id=mesh, path=str(root / "Surface-cage.glb"))
    return stack, cage


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    cli = args.cli.resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with Client(str(cli)) as client:
        for project in build(client, args.directory.resolve()):
            print(project)


if __name__ == "__main__":
    main()
