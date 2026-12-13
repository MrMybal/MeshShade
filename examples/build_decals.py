# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a test panel with one projected graphic and a separate UV decal."""
import argparse
import math
from pathlib import Path
import sys
from PIL import Image, ImageDraw, ImageFont


def lettering():
    def font(px):
        for face in ("bahnschrift.ttf", "DejaVuSans-Bold.ttf", "arialbd.ttf"):
            try:
                return ImageFont.truetype(face, px)
            except OSError:
                continue
        return ImageFont.load_default()

    white = (246, 245, 220, 255)
    amber = (255, 157, 41, 255)
    ink = (22, 32, 38, 255)
    graphic = Image.new("RGBA", (1024, 1024), white[:3]+(0,))
    d = ImageDraw.Draw(graphic)
    d.arc((60, 60, 964, 964), 145, 395, fill=white, width=19)
    d.arc((60, 60, 964, 964), 47, 133, fill=amber, width=19)
    for i in range(-9, 10):
        a = i * math.pi/28
        at = lambda r: (512 + r*math.sin(a), 512 - r*math.cos(a))
        d.line((at(380 if i % 3 == 0 else 402), at(420)), fill=white, width=6)
    d.text((500, 485), "17", anchor="mm", font=font(570), fill=white, stroke_width=2)
    d.text((512, 760), "N A D I R", anchor="mm", font=font(76), fill=white)
    label = Image.new("RGBA", (1024, 544), amber[:3]+(0,))
    d = ImageDraw.Draw(label)
    d.rounded_rectangle((14, 14, 1010, 530), radius=42, fill=amber)
    d.rounded_rectangle((33, 33, 991, 511), radius=30, outline=ink, width=9)
    for x in range(71, 907, 74):
        d.polygon([(x, 130), (x+35, 130), (x+74, 65), (x+39, 65)], fill=ink)
    d.polygon([(72, 403), (210, 178), (344, 403)], fill=ink)
    d.text((209, 304), "!", font=font(178), fill=amber, anchor="mm")
    d.text((389, 237), "CAUTION", font=font(128), fill=ink, anchor="lm")
    d.text((395, 365), "HIGH VOLTAGE", font=font(74), fill=ink, anchor="lm")
    return graphic, label


def build(cli, folder, export):
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client, rectangle
    folder.mkdir(parents=True, exist_ok=True)
    graphic, label = lettering()
    graphic.save(folder / "Nadir.png")
    label.save(folder / "Caution.png")
    with Client(str(cli)) as c:
        def finish(obj, color, roughness=.37, metal=.5):
            c.invoke("material.set", id=obj, color=color, roughness=roughness, metallic=metal)
            return obj
        graphite, teal = [.042, .059, .076], [.036, .165, .19]
        silver, copper = [.38, .43, .46], [.9, .22, .025]
        finish(c.panel(4.6, 2.92, .18, chamfer=.28, bevel=.05, name="Frame"), graphite)
        plate = finish(c.panel(4.32, 2.62, .18, chamfer=.23, bevel=.03, name="Receiver",
                               position=[0, 0, .18]), teal)
        for x in (-1.89, 1.89):
            for y in (-1.045, 1.045):
                finish(c.tube([[x, y, .36], [x, y, .39]], .085, sides=8, smooth=False,
                              name="Fastener"), silver, .26, .85)
                finish(c.tube([[x, y, .39], [x, y, .392]], .038, sides=6, smooth=False,
                              name="Socket"), graphite)
        for y in (-.88, .88):
            finish(c.beam([.32, y, .385], [1.71, y, .385], .055, .045,
                          up=[0, 0, 1], chamfer=.009, name="Rail"), silver)
        for step in range(8):
            x = .51 + .145*step
            finish(c.sweep(rectangle(.058, .018, .006), [[x, .54, .371], [x+.075, .73, .371]],
                           up=[0, 0, 1], name="Vent"), graphite)
        for i in range(3):
            finish(c.panel(.3, .054, .009, chamfer=.02, name="Status",
                           position=[.65+.37*i, -.58, .36]), copper if i == 0 else graphite)
        if export:
            # Base meshes only. The package imports the two decal actors separately.
            c.invoke("scene.export_file", path=str(folder / "Receiver.fbx"), animation=False)
        projector = c.project_decal(plate, folder / "Nadir.png", [-.88, 0, .36], [2.08, 2.08, .10],
                                    offset=.0015, name="Projected 17")
        sticker = c.mesh_decal(folder / "Caution.png", position=[1.02, .02, .362],
                               dimensions=[1.34, .712, .01], name="Safety label", order=2)
        c.invoke("object.select", id=projector)
        c.invoke("view.set", target=[0, 0, .23], yaw=-1.38, pitch=1.19, distance=4.34)
        c.invoke("scene.save", path=str(folder / "Decals.meshshade"))
        c.invoke("scene.open", path=str(folder / "Decals.meshshade"))
        c.invoke("render.image", path=str(folder / "Panel.png"), mode="path", width=1320, height=864,
                 samples=24, denoise=True)
        if export:
            print(c.export_decals(folder / "Exchange", unreal=True))
        print("Receiver, projector, mesh decal", plate, projector, sticker)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cli", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--export", action="store_true", help="Export GLB and Unreal package using Blender")
    args = parser.parse_args()
    build(args.cli.resolve(), args.folder.resolve(), args.export)
