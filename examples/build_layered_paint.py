# SPDX-License-Identifier: GPL-3.0-or-later
"""Author a layered Paint project from MeshShade's SDK."""

import math
from pathlib import Path
import sys


def vase_mesh():
    profile = [(0.53, 0), (.58, .045), (.62, .12)]
    for step in range(37):
        t = step / 36
        z = .17 + 1.68 * t
        radius = .56 + .35 * math.sin(math.pi * t) ** 1.25 - .10 * t
        profile.append((radius, z))
    profile += [(.465, 1.90), (.49, 1.96), (.485, 2), (.438, 2.02),
                (.410, 1.985), (.403, 1.94), (.403, 1.82), (.396, 1.48), (.36, .83), (.27, .37), (.12, .25)]
    lengths = [0.]
    for a, b in zip(profile, profile[1:]):
        lengths.append(lengths[-1] + math.dist(a, b))
    sides = 112
    row = sides + 1
    vertices, uvs, indices = [], [], []
    for ring, (radius, z) in enumerate(profile):
        for point in range(row):
            angle = math.tau * (point % sides) / sides
            vertices.append([radius * math.cos(angle), radius * math.sin(angle), z])
            # Reserve a gutter so the two UV seam sides remain independently paintable.
            uvs.append([.02 + .96 * point / sides, .015 + .97 * lengths[ring] / lengths[-1]])
            if ring + 1 < len(profile) and point < sides:
                i = ring * row + point
                indices.extend([i, i + 1, i + 1 + row, i, i + 1 + row, i + row])
    return vertices, uvs, indices


def author(client, folder):
    vertices, uvs, indices = vase_mesh()
    vase = client.invoke("mesh.create", name="Aster • ceramic vessel", positions=vertices, uv=uvs, indices=indices)["id"]
    client.invoke("material.set", id=vase, color=[.68, .66, .59], roughness=.47, metallic=.04)

    def layer(name):
        return client.invoke("paint.layer_add", id=vase, name=name)["layer_id"]

    def uv_stroke(identifier, values, path, radius, **settings):
        channel = settings.pop("channel", "base_color")
        args = {"id": vase, "layer_id": identifier, "channel": channel, "radius": radius,
                "dabs": [{"uv": [u, v], "pressure": p} for u, v, p in path]}
        if isinstance(values, dict):
            args["channels"] = values
        else:
            args["value"] = values
        client.invoke("paint.uv_stroke", **args, **settings)

    glaze = layer("Ivory glaze")
    base = [.89, .85, .76]
    client.invoke("paint.fill", id=vase, layer_id=glaze, channel="base_color", value=base,
                  channels={"base_color": base, "roughness": [.28] * 3})
    cobalt = layer("Cobalt underglaze")
    blue = [.115, .29, .49]
    for baseline in (.141, .239, .356):
        points = [(.021 + .958 * i / 216, baseline + .012 * math.sin(i * math.tau / 54), .92)
                  for i in range(217)]
        uv_stroke(cobalt, {"base_color": blue, "roughness": [.32] * 3, "metallic": [.12] * 3},
                  points, .054, opacity=1, hardness=.78)
    gold = layer("Fired gold")
    colors = {"base_color": [1, .76, .31], "roughness": [.32] * 3, "metallic": [.9] * 3}
    for baseline in (.116, .328, .369):
        points = [(.021 + .958 * i / 224, baseline + .0023 * math.sin(i * math.tau / 56), .95) for i in range(225)]
        uv_stroke(gold, colors, points, .014, opacity=.98, hardness=.83)
    accents = [(.032 + i * .02875, .201 + .008 * math.sin(i * math.tau / 9), 1.) for i in range(33)]
    uv_stroke(gold, colors, accents, .03, opacity=1, hardness=.88)
    engraving = layer("Incised relief")
    for baseline in (.141, .239, .356):
        trail = [(.021 + .958 * i / 214, baseline + .012 * math.sin(i * math.tau / 53.5), .9)
                 for i in range(215)]
        uv_stroke(engraving, [.48] * 3, trail, .022, channel="normal", brush="recessed", opacity=.72)
    client.invoke("paint.layer_set", id=vase, layer_id=engraving, opacity=.82)
    client.invoke("object.select", id=vase)
    client.invoke("view.set", workspace="paint", paint_layout="split", target=[0, 0, 1.02],
                  yaw=-1.07, pitch=.19, distance=5.75, path_preview=True)
    path = folder / "Aster.meshshade"
    client.invoke("scene.save", path=str(path))
    client.invoke("paint.export", id=vase, directory=str(folder), prefix="Aster")
    return path


def main():
    cli, folder = map(lambda name: Path(name).resolve(), sys.argv[1:3])
    folder.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with Client(str(cli)) as client:
        print(author(client, folder), flush=True)


if __name__ == "__main__":
    main()
