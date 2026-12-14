# SPDX-License-Identifier: GPL-3.0-or-later
"""Cyveyl on Vulkan. Pass the CLI and optionally --viewport to replay the editor."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops, ImageDraw, ImageStat

from scene_scale import Client, cli, rejected
from coatings import coating


with Client(str(cli)) as client, tempfile.TemporaryDirectory() as directory:
    c = client.invoke
    c("scene.new", reset_history=True)
    obj = c("mesh.add", type="sphere", name="Sphere")["id"]
    path = Path(directory) / "view.png"
    command = "render.image"
    opts = dict(path=str(path), width=256, height=192, samples=4)
    for mode in ("raster", "cyveyl_pt"):
        rejected(client, command, **opts, mode=mode, denoise=True)
    rejected(client, command, **opts, mode="cyveyl_rt", ray_backend="software")
    rejected(client, command, **opts, mode="path", bounces=3)
    a = c(command, mode="cyveyl_rt", **opts)
    assert not a["scene_reused"] and a["frames"] == 4 and a["denoised"]
    first = Image.open(path).convert("RGB")
    b = c(command, mode="cyveyl_rt", view={"distance": 8}, denoise=False, **opts)
    assert b["scene_reused"] and not b["denoised"]
    assert ImageChops.difference(first, Image.open(path).convert("RGB")).getbbox()
    p = c(command, mode="cyveyl_pt", bounces=3, **dict(opts, samples=19))
    assert p["scene_reused"] and p["samples"] == 19 and p["bounces"] == 3 and not p["denoised"]
    c("object.duplicate", id=obj, offset=[1, 0, 0])
    d = c(command, mode="cyveyl_rt", **opts)
    assert not d["scene_reused"] and d["triangles"] == 2*a["triangles"]
    print(a["backend"], p["backend"], "camera, cache, invalidation and sampling verified", flush=True)

    # Positive tangent Y must face the sun on the top half in all three modes.
    folder = Path(directory)
    n = Image.new("RGB", (64, 64), (128, 50, 228))
    n.paste((128, 205, 228), (0, 0, 64, 32))
    normal_path = folder / "test-direction.png"
    n.save(normal_path)
    c("scene.new", reset_history=True)
    obj = c("mesh.create", name="Normal test", positions=[[-1,-1,0],[1,-1,0],[1,1,0],[-1,1,0]],
            uv=[[0,0],[1,0],[1,1],[0,1]], indices=[0,1,2,0,2,3])["id"]
    c("material.set", id=obj, color=[.55,.55,.55], roughness=.85, metallic=0)
    c("material.shaderixel_textures", id=obj, maps=dict(normal=str(normal_path), directx_normal=False))
    c("light.environment", sky=0)
    c("light.set", slot=0, kind="sun", vector=[0,.92,.4], intensity=2.8)
    for mode in ("cyveyl_rt", "cyveyl_pt", "path"):
        path = folder / f"direction-{mode}.png"
        c("render.image", mode=mode, width=208, height=208, samples=6, path=str(path),
          view=dict(target=[0,0,0], yaw=-1.5708, pitch=1.4, distance=3.6))
        img = Image.open(path).convert("L")
        top, bottom = [ImageStat.Stat(img.crop((75, y, 125, y+20))).mean[0] for y in (55, 135)]
        assert top > bottom + 80, (mode, top, bottom)
    print("Green channel verified against the native path tracer", flush=True)

    # A red ring over a blue smart layer with a green base. The hole and the
    # ring must both survive projection, conversion and ray traversal.
    c("scene.new", reset_history=True)
    mask = folder / "ring.png"
    pixels = Image.new("RGBA", (256, 192), (255, 0, 0, 0))
    draw = ImageDraw.Draw(pixels)
    draw.ellipse((22, 3, 242, 189), fill=(255, 18, 4, 255))
    draw.ellipse((90, 58, 168, 132), fill=(255, 12, 4, 0))
    pixels.save(mask)
    smart = folder / "blue.json"
    smart.write_text(json.dumps(dict(name="Blue on green", layers=[
        dict(color=[.02, .87, .04], rough=.65, metal=0),
        dict(color=[.03, .12, .87], rough=.65, metal=0, mask=dict(type=7, noise=0))])))
    plate = c("mesh.add", type="box", dimensions=[4, 3, .8], position=[0, 0, .4])["id"]
    client.bevel(plate, .1, segments=5)
    c("material.shaderixel_import", id=plate, path=str(smart))
    decal = client.project_decal(plate, mask, [0, 0, .8], [2.6, 1.95, .3], normal=[0, 0, 1])
    opts = dict(path=str(path), width=256, height=192, samples=4,
                view=dict(target=[0, 0, .8], yaw=-1.5708, pitch=1.5, distance=4.8))
    for kind in ("projected", "mesh"):
        if kind == "mesh":
            c("object.remove", id=decal)
            decal = client.mesh_decal(mask, position=[0, 0, .802], dimensions=[2.6, 1.95, .01])
        for mode in ("cyveyl_rt", "cyveyl_pt"):
            data = c(command, mode=mode, **opts)
            assert data["decals"] == 1 and data["host_materials"] == 1
            img = Image.open(path).convert("RGB")
            center, ring = [ImageStat.Stat(img.crop((x-5, 91, x+5, 101))).mean for x in (128, 174)]
            assert center[2] > max(center[:2]) + 25, (kind, mode, center)
            assert ring[0] > max(ring[1:]) + 25, (kind, mode, ring)
    print("Both Cyveyl modes preserve Shaderixel masks and RGBA projected and mesh decals", flush=True)

    if "--viewport" in sys.argv[2:]:
        # Start in raster and switch via the real toolbar. Validate pixels, not just the saved setting.
        project, events, report, capture = [folder / x for x in
                                           ("viewport.meshshade", "click.json", "state.json", "viewport.png")]
        c("view.set", cyveyl_preview=False, **opts["view"])
        c("object.select", id=plate)
        c("scene.save", path=str(project))
        events.write_text(json.dumps([dict(frame=1, mouse=[1050, 83]), dict(frame=3, left=True),
                                      dict(frame=5, left=False)]))
        app = cli.with_name("meshshade" + cli.suffix)
        subprocess.run([str(app), "--smoke", "10", "--open", str(project), "--capture", str(capture),
                        "--smoke-input", str(events), "--smoke-report", str(report)], check=True,
                       env=dict(os.environ, LOCALAPPDATA=str(folder), XDG_CONFIG_HOME=str(folder)), timeout=150)
        state = json.loads(report.read_text(encoding="utf-8"))
        assert state["view"]["cyveyl_preview"] and state["cyveyl_frames"] == 8, state["view"]
        image = Image.open(capture).convert("RGB")
        center, ring = [ImageStat.Stat(image.crop((x-10, 440, x+10, 460))).mean for x in (545, 774)]
        assert center[2] > max(center[:2]) + 25 and ring[0] > max(ring[1:]) + 25, (center, ring)
        print("Cyveyl viewport toolbar, final frame, Shaderixel and mesh decal verified", flush=True)

    c("object.remove", id=decal)
    c("material.shaderixel_import", id=plate, path=str(coating(folder)))
    for mode in ("cyveyl_rt", "cyveyl_pt"):
        for wear, dominant in ((0, 0), (1, 1)):
            c("material.coating", id=plate, parameters=dict(Wear=wear, VertexWear=0))
            data = c(command, mode=mode, **opts)
            assert data["baked_coatings"] == 1
            color = ImageStat.Stat(Image.open(path).convert("RGB").crop((120, 88, 136, 104))).mean
            assert color[dominant] > color[1-dominant] + 30, (mode, wear, color)
    print("SXL coating changes verified in both Cyveyl modes", flush=True)

    c("scene.new", reset_history=True)
    obj = c("mesh.create", name="Relief", positions=[[-1,-1,0],[1,-1,0],[1,1,0],[-1,1,0]],
            uv=[[0,0],[1,0],[1,1],[0,1]], indices=[0,1,2,0,2,3])["id"]
    stripes = Image.new("RGB", (128, 128), (2, 2, 2))
    for y in range(0, 128, 32):
        stripes.paste((240, 240, 240), (0, y, 128, y+16))
    stripes.save(folder / "Panel_BaseColor.png")
    Image.new("L", (64, 64), 100).save(folder / "Panel_Height.png")
    c("material.shaderixel_textures", id=obj, directory=str(folder), prefix="Panel")
    opts.update(view=dict(target=[0, 0, 0], yaw=-1.5708, pitch=.68, distance=3.1))
    for mode in ("raster", "path", "cyveyl_rt", "cyveyl_pt"):
        images = []
        for depth in (0, .12):
            client.parallax(obj, depth)
            c(command, mode=mode, **opts)
            images.append(Image.open(path).convert("L").crop((85, 68, 170, 124)))
        change = ImageStat.Stat(ImageChops.difference(*images)).mean[0]
        assert change > 25, (mode, change)
    print("POM shifts mapped detail at an oblique angle in all four render modes", flush=True)
