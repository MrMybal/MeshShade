# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the editable rotor housing and animation examples using the installed SDK host."""

import argparse
from pathlib import Path
import sys

from build_paint_physics import primitive


def build(client, root):
    def add(geometry, name, size, position, color, roughness=.38, metallic=.32):
        return primitive(client, geometry, name, size, position, color, roughness, metallic)

    model_dir = root / "Model"
    motion_dir = root / "Animation"
    model_dir.mkdir(parents=True, exist_ok=True)
    motion_dir.mkdir(parents=True, exist_ok=True)
    client.invoke("scene.new")
    plate = add("box", "Mounting plate", [3.6, 3.15, .24], [0, 0, .12], [.073, .10, .15])
    client.invoke("mesh.blender_edit", id=plate, method="bevel", value=.08, segments=4)
    housing = add("cylinder", "Machined housing", [2.65, 2.65, .74], [0, 0, .61], [.22, .34, .39], .37, .51)
    cutter = add("cylinder", "Housing bore", [2.29, 2.29, 1.1], [0, 0, .61], [.18, .2, .2])
    client.invoke("mesh.blender_edit", id=housing, method="cut", operand=cutter)
    client.invoke("object.remove", id=cutter)
    client.invoke("mesh.blender_edit", id=housing, method="bevel", value=.026, segments=3)
    add("torus", "Seal", [2.52, 2.52, .12], [0, 0, .95], [.045, .073, .103], .40, .04)
    hub = add("cylinder", "Rotor hub", [.69, .69, .37], [0, 0, .70], [.73, .49, .23], .30, .51)
    key = add("box", "Index key", [.24, .96, .12], [0, .44, .91], [.86, .64, .33], .30, .51)
    client.invoke("mesh.blender_edit", id=key, method="bevel", value=.04, segments=3)
    # Move the off-center key's geometry into the same local coordinate system as the hub.
    client.invoke("mesh.transform_vertices", id=key, operation="translate", value=[0, .44, .21])
    client.invoke("object.transform", id=key, position=[0, 0, .70])
    corners = [(-1.50, -1.29), (-1.50, 1.29), (1.50, -1.29), (1.50, 1.29)]
    for i, (x, y) in enumerate(corners, 1):
        add("cylinder", f"Retaining bolt {i}", [.30, .30, .17], [x, y, .305], [.26, .30, .36], .30, .64)
    client.invoke("object.select", id=housing)
    camera = dict(target=[0, 0, .52], yaw=-1.02, pitch=.69, distance=7.4)
    client.invoke("view.set", workspace="model", **camera)
    model = model_dir / "Rotor-housing.meshshade"
    client.invoke("scene.save", path=str(model))

    client.invoke("animation.configure", first=1, last=96, fps=24)
    for frame, angle, lift, curve in [
        (1, 0, 0, "smooth"), (20, 0, .73, "linear"), (37, 120, .73, "linear"),
        (54, 240, .73, "linear"), (71, 360, .73, "smooth"), (96, 360, 0, "linear")
    ]:
        for part in (hub, key):
            client.invoke("animation.key_set", id=part, frame=frame, position=[0, 0, .70 + lift],
                          rotation=[0, 0, angle], interpolation=curve)
        client.invoke("animation.key_set", id=housing, frame=frame, position=[0, 0, .61],
                      scale=[1, 1, 1 + .09 * lift], interpolation=curve)
    client.invoke("object.select", id=key)
    client.invoke("view.set", workspace="animation", animation_frame=37, target=[0, 0, .74],
                  yaw=-1.05, pitch=.63, distance=7.6)
    motion = motion_dir / "Rotor-test.meshshade"
    client.invoke("scene.save", path=str(motion))
    client.invoke("scene.export_file", path=str(motion_dir / "Rotor-test.glb"))
    return model, motion


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("examples", type=Path)
    args = parser.parse_args()
    cli = args.cli.resolve()
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with Client(str(cli)) as client:
        for document in build(client, args.examples.resolve()):
            print(document)


if __name__ == "__main__":
    main()
