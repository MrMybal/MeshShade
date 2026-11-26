# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the Paint, Physics and Fluid projects in the Windows sample package."""

import math
from pathlib import Path
import sys


def primitive(client, geometry, name, size, position, color, roughness=.5, metallic=.05):
    actor = client.invoke("mesh.add", type=geometry, name=name, dimensions=size, position=position)
    client.invoke("material.set", id=actor["id"], color=color, roughness=roughness, metallic=metallic)
    return actor["id"]


def paint_sample(client, folder):
    client.invoke("scene.new")
    primitive(client, "box", "Ceramic substrate", [4.4, 3.65, .24], [0, 0, .12], [.062, .077, .079], .44, .1)
    canvas = primitive(client, "plane", "Enamel • painted surface", [4.28, 3.53, .01], [0, 0, .242],
                       [.052, .142, .145], .36, .24)
    def stroke(channel, points, tint, radius, **extras):
        client.invoke("paint.stroke", id=canvas, channel=channel, value=tint, radius=radius,
                      dabs=[{"center": [x, y, 0], "normal": [0, 0, 1], "pressure": pressure}
                            for x, y, pressure in points], **extras)

    for row, color in [(-.72, [.95, .68, .37]), (0, [.82, .48, .22]), (.72, [.91, .75, .52])]:
        curve = [(-1.56 + i * .026, row + .23 * math.sin(i * .075), .72 + .24 * math.sin(i * .136) ** 2)
                 for i in range(121)]
        stroke("base_color", curve, color, .112, opacity=.96, hardness=.45)
        stroke("normal", curve, [.72, .72, .72], .14, brush="raised", hardness=.27)
        stroke("roughness", curve, [.29, .29, .29], .115, opacity=.9)
        for index in range(6):
            x = -1.35 + index * .54
            y = row + .22 * math.sin((x + 1.56) / .026 * .075) + .23
            stroke("base_color", [(x, y, 1)], [.71, .87, .78], .047, opacity=.95)
    frame = [(-1.84 + i * .047, -1.37, 1) for i in range(79)]
    frame += [(-1.84 + i * .047, 1.37, 1) for i in range(79)]
    stroke("base_color", frame, [.71, .87, .78], .027, opacity=.9)
    stroke("normal", frame, [.55, .55, .55], .032, brush="recessed", opacity=.91)
    trail = [[-1.65 + i * .05, -.34 + .08 * math.sin(i / 8), .34] for i in range(67)]
    client.invoke("paint.contact", id=canvas, channel="emissive", path=trail, reach=.36, radius=.047,
                  value=[.027, .23, .17], opacity=.76, steps=22, flow=.6, drying=.10)
    client.invoke("paint.diffuse", id=canvas, channel="base_color", steps=14, flow=.5, drying=.16)
    client.invoke("object.select", id=canvas)
    client.invoke("view.set", workspace="paint", target=[0, 0, .23], yaw=-1.34, pitch=1.02, distance=7.2)
    output = folder / "Enamel.meshshade"
    client.invoke("scene.save", path=str(output))
    client.invoke("paint.export", id=canvas, directory=str(folder), prefix="Enamel")
    return output


def physics_sample(client, folder):
    client.invoke("scene.new")
    floor = primitive(client, "box", "Plinth • collision", [7.5, 5.2, .28], [0, 0, .06], [.12, .14, .15])
    chamber = primitive(client, "box", "Cloth support", [1.09, .9, .73], [-2.05, .45, .565], [.19, .20, .21])
    cloth = primitive(client, "plane", "Pinned cloth", [2.18, 2.17, .01], [-2.1, .18, 1.27], [.38, .17, .092], .87)
    soft = primitive(client, "plane", "Soft membrane", [1.75, 1.7, .01], [.0, .7, 1.49], [.085, .36, .31], .62)
    emitter = primitive(client, "box", "Particle fountain", [.25, .20, .19], [1.92, 1.25, .35], [.80, .47, .17])
    cube = primitive(client, "box", "Rigid body • contact emitter", [.8, .8, .8], [2.07, -.96, 2.62],
                     [.66, .61, .43], .3, .32)
    joint = primitive(client, "box", "Fixed joint", [.56, .56, .58], [.25, -1.45, 1.2], [.42, .53, .62])
    canvas = primitive(client, "plane", "Contact paint canvas", [2.12, 1.84, .01], [2.07, -.96, .202], [.12, .19, .2])
    for part in (floor, chamber):
        client.invoke("physics.configure", id=part, body={"kind": "collider", "shape": "box"})
    for identifier, settings in [
        (cloth, {"kind": "cloth", "pin": "top_y", "stiffness": .35, "self_collision": True}),
        (soft, {"kind": "soft", "pin": "corners", "stiffness": .62}),
        (emitter, {"kind": "particles", "particle_count": 192, "particle_radius": .052, "particle_speed": 4.2,
                   "particle_spread": .36, "bounce": .48}),
        (cube, {"kind": "rigid", "shape": "box", "bounce": .19}),
        (joint, {"kind": "rigid", "shape": "box", "joint": "fixed", "joint_target": floor}),
    ]:
        client.invoke("physics.configure", id=identifier, body=settings)
    client.invoke("physics.bake", frames=64, fps=24, substeps=7, wind=[.6, .35, 0])
    client.invoke("paint.contact", id=canvas, emitter_id=cube, channel="base_color", radius=.62, reach=.61,
                  value=[.97, .58, .22], opacity=1, steps=30, flow=.7, drying=.10)
    client.invoke("object.select", id=cloth)
    client.invoke("view.set", workspace="physics", physics_frame=26, target=[0, .09, .88], yaw=-1.36, pitch=.61, distance=11.9)
    output = folder / "Dynamics-lab.meshshade"
    client.invoke("scene.save", path=str(output))
    return output


def fluid_sample(client, folder, simulation):
    client.invoke("scene.new")
    floor = primitive(client, "box", "Tank plinth", [4.5, 3.6, .36], [0, 0, -.18], [.11, .14, .16])
    body_color = {"liquid": [.045, .43, .52], "smoke": [.43, .52, .57], "fire": [.69, .29, .12]}
    domain = primitive(client, "box", simulation.title() + " domain", [3.3, 2.7, 2.8], [0, 0, 1.4],
                       body_color[simulation], .21 if simulation == "liquid" else .79, .15)
    emitter_p = [.06, .1, 1.73] if simulation == "liquid" else [-.19, -.07, .40]
    inlet = primitive(client, "box", "Fluid source", [.68, .68, .62], emitter_p, [.6, .43, .15])
    terrain = primitive(client, "box", "Deflector", [.82, .62, .33], [.43, .15, .167], [.26, .31, .32])
    client.invoke("physics.configure", id=floor, body={"kind": "collider", "shape": "box"})
    client.invoke("physics.configure", id=terrain, body={"kind": "collider", "shape": "box"})
    client.invoke("physics.configure", id=domain, body={"kind": "fluid_domain", "fluid_type": simulation,
                  "fluid_resolution": 32, "fluid_threshold": .17})
    client.invoke("physics.configure", id=inlet, body={"kind": "fluid_source", "fluid_type": simulation,
                  "fluid_inflow": simulation != "liquid", "fluid_temperature": 1.4})
    frames = 36
    client.invoke("physics.bake", frames=frames, fps=24)
    client.invoke("object.select", id=domain)
    client.invoke("view.set", workspace="physics", physics_frame=frames if simulation != "liquid" else 13,
                  target=[0, 0, .8 if simulation == "liquid" else 1.25], yaw=-1.23, pitch=.58,
                  distance=6.3 if simulation == "liquid" else 7.55)
    output = folder / f"{simulation.title()}-lab.meshshade"
    client.invoke("scene.save", path=str(output))
    return output


def main():
    cli = Path(sys.argv[1]).resolve()
    root = Path(sys.argv[2]).resolve()
    supported = {
        "paint": ("Paint", paint_sample),
        "physics": ("Physics", physics_sample),
        "liquid": ("Fluids", lambda client, folder: fluid_sample(client, folder, "liquid")),
        "smoke": ("Fluids", lambda client, folder: fluid_sample(client, folder, "smoke")),
        "fire": ("Fluids", lambda client, folder: fluid_sample(client, folder, "fire")),
    }
    requested = sys.argv[3:] or supported
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client
    with Client(str(cli)) as client:
        for name in requested:
            directory, build = supported[name]
            folder = root / directory
            folder.mkdir(exist_ok=True, parents=True)
            print(build(client, folder), flush=True)


if __name__ == "__main__":
    main()
