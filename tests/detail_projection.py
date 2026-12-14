# SPDX-License-Identifier: GPL-3.0-or-later
"""Sas06 regressions and projection from a second object. Pass the CLI as argv[1]."""
import math
import os
from pathlib import Path
import sys
import tempfile

from PIL import Image, ImageChops

from scene_scale import Client, cli, rejected


def profiles(c, folder):
    route = [[0, 0, 0], [0, 0, 1.1]]
    ring = [[.45 * math.cos(i * math.pi / 5), .45 * math.sin(i * math.pi / 5)] for i in range(10)]
    view = dict(target=[0, 0, .55], yaw=.48, pitch=.24, distance=2.5)
    for name, params in [
            ("tube", dict(radius=.45, sides=10, path=route)),
            ("extrude_profile", dict(profile=ring, height=1.1)),
            ("sweep", dict(profile=ring, path=route)),
            ("loft", dict(sections=[ring, ring], path=route))]:
        images = {}
        meshes = []
        modes = ("raster", "path") if name == "tube" else ("raster",)
        for smooth in (False, True):
            c.invoke("scene.new", reset_history=True)
            obj = c.invoke("mesh." + name, **params, caps=True, smooth=smooth)["id"]
            mesh = c.invoke("mesh.read", id=obj, evaluated=True)
            meshes.append(mesh)
            assert all(abs(n[2]) > .9999 for n in mesh["normals"][40:])
            assert (math.dist(mesh["normals"][0], mesh["normals"][19]) < 1e-5) == smooth
            saved = folder / f"{name}-{smooth}.meshshade"
            for reopened in (False, True):
                if reopened:
                    c.invoke("scene.save", path=str(saved))
                    c.invoke("scene.new", reset_history=True)
                    c.invoke("scene.open", path=str(saved))
                    read = c.invoke("mesh.read", id=obj)
                    assert read["positions"] == mesh["positions"]
                    assert max(map(math.dist, read["normals"], mesh["normals"])) < 1e-6
                for mode in modes:
                    png = folder / f"{name}-{smooth}-{mode}-{reopened}.png"
                    c.invoke("render.image", path=str(png), mode=mode, width=540, height=400,
                             view=view, samples=12 if mode == "path" else 1, denoise=mode == "path")
                    image = Image.open(png).convert("RGB")
                    if reopened:
                        assert not ImageChops.difference(image, images[mode, smooth]).getbbox()
                    else:
                        images[mode, smooth] = image
        limited = c.invoke("mesh." + name, **params, caps=True, smooth_angle=25)["id"]
        assert c.invoke("mesh.read", id=limited)["normals"] == meshes[0]["normals"]
        assert meshes[0]["positions"] == meshes[1]["positions"]
        assert meshes[0]["indices"] == meshes[1]["indices"]
        for mode in modes:
            diff = ImageChops.difference(images[mode, False], images[mode, True])
            pixels = sum(count for count, color in diff.getcolors(540*400) if any(color))
            assert pixels > 10000, (name, mode, pixels)
            print(name, mode, pixels, "changed pixels, identical after reload", flush=True)


def normals(c, folder):
    c.invoke("scene.new", reset_history=True)
    spec = dict(name="Tetra", positions=[[0,0,0],[1,0,0],[0,1,0],[0,0,1]],
                indices=[0,2,1,0,1,3,1,2,3,2,0,3], uv=[[0,0],[1,0],[0,1],[1,1]])
    ns = [[0,0,-1],[1,0,0],[0,1,0],[0,0,1]]
    for invalid in [ns[:3], [[0,0,0]] * 4]:
        rejected(c, "mesh.create", **spec, normals=invalid)
    rejected(c, "mesh.create", **spec, normals=ns, corner_normals=ns*3)
    obj = c.invoke("mesh.create", **spec, normals=ns)["id"]
    saved = folder / "normals.meshshade"
    c.invoke("scene.save", path=str(saved))
    c.invoke("scene.open", path=str(saved))
    assert c.invoke("mesh.read", id=obj)["normals"] == ns
    spec.update(indices=[0,1,2,0,2,3,0,3,1], face_sizes=[4,3])
    hard = [[0,0,1]]*4 + [[0,1,0]]*3
    split = c.invoke("mesh.create", **spec, corner_normals=hard)["id"]
    data = c.invoke("mesh.read", id=split)
    assert len(data["positions"]) == len(data["uv"]) == 7
    assert data["face_sizes"] == [4,3]
    assert [data["normals"][i] for i in data["indices"]] == [[0,0,1]]*6 + [[0,1,0]]*3
    print("Vertex normals, corner splits and quad diagonal verified", flush=True)


def interchange(c, folder):
    c.invoke("scene.new", reset_history=True)
    obj = c.invoke("mesh.tube", radius=.45, sides=10, path=[[0,0,0],[0,0,1.1]], smooth=True)["id"]
    for ext in ("glb", "fbx"):
        path = str(folder / ("smooth." + ext))
        c.invoke("scene.export_file", path=path, id=obj, animation=False)
        new = c.invoke("scene.import_file", path=path, animation=False)["selected"]
        data = c.invoke("mesh.read", id=new)
        sides = caps = 0
        for (x,y,z), n in zip(data["positions"], data["normals"]):
            if abs(n[2]) > .999:
                caps += 1
            else:
                r = math.hypot(x, y)
                assert math.dist(n, [x/r, y/r, 0]) < .002, (ext, n, x, y)
                sides += 1
        assert sides >= 20 and caps >= 20
        print(ext, "flat caps and smooth sides after round-trip", flush=True)


def projection(c, folder):
    c.invoke("scene.new", reset_history=True)
    quad = [[-1,-1,0],[1,-1,0],[1,1,0],[-1,1,0]]
    base = dict(name="Low", positions=quad, indices=[0,1,2,0,2,3], position=[10,-5,2])
    uv = [[0,0],[1,0],[1,1],[0,1]]
    low = c.invoke("mesh.create", **base, uv=uv)["id"]
    # A raised ridge with its own local origin and no UVs.
    high = c.invoke("mesh.create", name="High", position=[9,-5,2.1],
                    positions=[[0,-1,0],[2,-1,0],[2,0,.4],[0,0,.4],[0,1,0],[2,1,0]],
                    indices=[0,1,2,0,2,3,3,2,5,3,5,4])["id"]
    opts = dict(high=high, low=low, resolution=128, rays=4, front=.6, back=.2)
    result = c.bake_high_to_low(directory=folder / "directx", attach=True, **opts)
    assert result["texels"] == 128**2 and not result["misses"] and result["attached"]
    assert c.invoke("mesh.read", id=low)["positions"] == quad
    maps = {key: Image.open(path) for key, path in result["maps"].items()}
    assert set(maps) == {"normal","mesh_maps","curvature","ao","thickness","height"}
    assert maps["height"].getpixel((64,64)) > maps["height"].getpixel((64,10)) > 127
    assert maps["curvature"].getextrema()[1] > 160
    assert maps["mesh_maps"].getchannel("R").tobytes() == maps["ao"].tobytes()
    gl = c.bake_high_to_low(directory=folder / "gl", directx_normal=False, **opts)
    n = maps["normal"]
    assert n.getpixel((64,10))[1] < 127 < n.getpixel((64,118))[1]
    normal = Image.open(gl["maps"]["normal"])
    assert n.getchannel("R").tobytes() == normal.getchannel("R").tobytes()
    assert abs(n.getpixel((64,10))[1] + normal.getpixel((64,10))[1] - 255) <= 1
    for img in [*maps.values(), normal]:
        img.close()
    command = "material.bake_high_to_low"
    output = str(folder / "bad")
    rejected(c, command, **opts, directory=str(folder / "directx"))
    rejected(c, command, **dict(opts, low=high), directory=output)
    rejected(c, command, **dict(opts, front=.01), directory=output)
    # Each material can occupy the same tile. Only the chosen slot is projected.
    multi = c.invoke("mesh.create", **dict(base, indices=base["indices"]*2), uv=uv,
                     face_sizes=[4,4], face_materials=[0,1],
                     materials=[{"name":"Back"}, {"name":"Front"}])["id"]
    selected = c.bake_high_to_low(directory=folder / "slot", slot=1, attach=True, **dict(opts, low=multi))
    assert selected["attached"] and selected["low_triangles"] == 2 and selected["misses"] == 0
    no_uv = c.invoke("mesh.create", **base)["id"]
    rejected(c, command, **dict(opts, low=no_uv), directory=output)
    overlap = c.invoke("mesh.create", **dict(base, indices=[0,1,2]*2), uv=uv)["id"]
    rejected(c, command, **dict(opts, low=overlap), directory=output)
    assert not Path(output).exists()
    mixed = c.bake_high_to_low(directory=folder / "mixed", **dict(opts, front=.3))
    assert 0 < mixed["misses"] < mixed["texels"]
    print("Projection, normals, curvature, AO, height, failed rays and invalid UVs verified", flush=True)


if __name__ == "__main__":
    with Client(str(cli)) as client, tempfile.TemporaryDirectory() as temp:
        path = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else Path(temp)
        path.mkdir(exist_ok=True, parents=True)
        normals(client, Path(temp))
        projection(client, Path(temp))
        if os.getenv('MESHSHADE_BLENDER'):
            interchange(client, Path(temp))
        profiles(client, path)
