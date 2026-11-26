# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the Flex Arm demo and export the weighted armature to Blender and glTF."""

import argparse
import math
from pathlib import Path
import sys

from build_paint_physics import primitive


def sleeve():
    positions, indices, uv = [], [], []
    rings, sides = 120, 48
    for row in range(rings + 1):
        t = row / rings
        rib = .5 - .5 * math.cos(t * math.tau * 30)
        radius = .24 + .04 * rib + .045 * math.cos(t * math.pi / 2)
        if t < .045 or t > .955:
            radius = .31 - .025 * t
        for column in range(sides + 1):
            u = column / sides
            angle = u * math.tau if column < sides else 0
            positions.append([math.cos(angle) * radius, math.sin(angle) * radius, .43 + 2.83 * t])
            uv.append([u, t])
            if row < rings and column < sides:
                a = row * (sides + 1) + column
                b = a + sides + 1
                indices.extend((a, a + 1, b, a + 1, b + 1, b))
    return positions, indices, uv


def build(client, directory):
    directory.mkdir(parents=True, exist_ok=True)
    client.invoke("scene.new")
    def part(kind, name, dimensions, position, color, roughness=.35, metallic=.25):
        return primitive(client, kind, name, dimensions, position, color, roughness, metallic)

    part("box", "Display plinth", [3.4, 2.85, .17], [0, 0, .085], [.065, .075, .103], .36, .32)
    part("cylinder", "Anodized mount", [1.64, 1.64, .18], [0, 0, .26], [.12, .19, .25], .27, .60)
    part("cylinder", "Bronze coupling", [.83, .83, .24], [0, 0, .43], [.68, .36, .14], .29, .58)
    part("torus", "Sealing ring", [.92, .92, .095], [0, 0, .52], [.08, .10, .12], .51, .15)
    for i in range(6):
        angle = i * math.tau / 6
        part("cylinder", f"Fastener {i + 1}", [.17, .17, .12],
             [.66 * math.cos(angle), .66 * math.sin(angle), .35], [.36, .4, .45], .29, .66)

    positions, indices, uv = sleeve()
    actor = client.invoke("mesh.create", name="Flex sleeve", positions=positions, indices=indices, uv=uv)["id"]
    client.invoke("material.set", id=actor, color=[.071, .46, .48], roughness=.36, metallic=.32)
    previous = 0
    bones = []
    for name, head, tail in [("Base", .43, 1.32), ("Elbow", 1.32, 2.28), ("Wrist", 2.28, 3.26)]:
        previous = client.invoke("rig.bone_add", id=actor, parent=previous, name=name,
                                 head=[0, 0, head], tail=[0, 0, tail])["bone"]
        bones.append(previous)
    client.invoke("rig.bind", id=actor, falloff=3.5)
    client.invoke("animation.configure", first=1, last=96, fps=24)
    for frame, rotations in [
        (1, [[0, 0, 0], [0, 0, 0], [0, 0, 0]]),
        (24, [[-17, 0, 8], [-47, 0, -12], [19, 6, 0]]),
        (48, [[11, 0, 5], [-52, 0, 21], [-23, -10, 16]]),
        (74, [[22, -8, 6], [29, 10, -12], [-18, 0, 26]]),
        (96, [[0, 0, 0], [0, 0, 0], [0, 0, 0]]),
    ]:
        for bone, rotation in zip(bones, rotations):
            client.invoke("rig.key_set", id=actor, bone=bone, frame=frame, rotation=rotation,
                          interpolation="bezier", ease=[.32, 0, .68, 1])

    client.invoke("object.select", id=actor)
    client.invoke("view.set", workspace="animation", animation_panel="rig", animation_frame=41,
                  target=[-.22, 0, 1.43], yaw=-1.17, pitch=.44, distance=7.55)
    project = directory / "Flex-arm.meshshade"
    client.invoke("scene.save", path=str(project))
    for extension in ("glb", "blend"):
        client.invoke("scene.export_file", path=str(directory / f"Flex-arm.{extension}"))
    return project


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    cli = args.cli.resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with Client(str(cli)) as client:
        print(build(client, args.directory.resolve()))


if __name__ == "__main__":
    main()
