# SPDX-License-Identifier: GPL-3.0-or-later
"""Integration checks for delivery workflows. Requires Blender and Vulkan."""
from pathlib import Path
import tempfile
from PIL import Image
from scene_scale import cli, Client, rejected


with tempfile.TemporaryDirectory() as tmp, Client(str(cli)) as c:
    folder = Path(tmp)
    call = c.invoke
    quad = dict(name="Quad", positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]],
                indices=[0, 1, 2, 0, 2, 3], uv=[[0, 0], [1, 0], [1, 1], [0, 1]])
    rgba = [[i / 4, .25, .75, .5] for i in range(4)]
    high = call("mesh.create", **quad, uv1=quad["uv"], colors=rgba, position=[0, 0, .1],
                materials=[dict(name="A"), dict(name="B")], face_materials=[1, 0])["id"]
    low = call("mesh.create", **quad)["id"]
    before = call("mesh.read", id=low)
    preview = c.transfer_attributes(high, low, max_distance=.05)
    assert preview["misses"] == 4 and not preview["applied"]
    rejected(c, "mesh.transfer_attributes", source=high, target=low, apply=True, max_distance=.05)
    assert before == call("mesh.read", id=low)
    r = c.transfer_attributes(high, low, apply=True, materials="copy")
    assert r["slot_faces"] == [1, 1] and r["matched"] == 4 and not r["opposing_normals"]
    actual = call("mesh.read", id=low)
    assert actual["colors"] == rgba and actual["uv1"] == quad["uv"] and actual["face_materials"] == [1, 0]
    call("history.undo")
    assert before == call("mesh.read", id=low)
    result = c.bake_high_to_low(high, low, folder / "recovered", transfer_material=True,
                                nearest_distance=.11, front=.02, back=.02, resolution=64, rays=4)
    assert result["nearest_texels"] == 4096 and result["misses"] == 0
    assert Image.open(result["maps"]["nearest_mask"]).histogram()[255] == 4096
    call("object.transform", id=high, position=[.5, 0, .01])
    result = c.bake_high_to_low(high, low, folder / "partial", transfer_material=True, resolution=64,
                                attach=True, rays=4, max_miss_ratio=.1)
    assert result["miss_ratio"] == .5 and not result["attached"]
    call("scene.new", reset_history=True)
    seam = call("mesh.create", **quad, corner_colors=[[1, 0, 0, 1]]*3 + [[0, 1, 0, 1]]*3)["id"]
    clone = call("object.duplicate", id=seam, offset=[0, 0, 0])["id"]
    assert c.transfer_attributes(seam, clone, apply=True)["correspondence"] == "indexed"
    assert call("mesh.read", id=seam)["colors"] == call("mesh.read", id=clone)["colors"]
    call("scene.new", reset_history=True)
    a, b = [call("mesh.add", type="box", dimensions=[2]*3, position=[x, 0, 0])["id"] for x in (0, 1)]
    for op, expected in (("union", 12), ("intersection", 4), ("difference", 4)):
        t = c.boolean(a, b, op, resolution=36)["topology"]
        assert t["closed_oriented_manifold"] and abs(t["signed_volume_m3"] - expected) < .1
    rejected(c, "mesh.reconstruct_volume", id=a, mode="union", operand=a)
    created = c.boolean(a, b, "difference", resolution=36, apply=True)
    assert len(call("scene.inspect")["objects"]) == 3 and created["applied"]
    call("history.undo")
    assert c.bevel(a, .04, adaptive=True)["attempts"] == 1
    call("scene.new", reset_history=True)
    a = call("mesh.add", type="sphere", dimensions=[1]*3)["id"]
    for i in range(1, 6):
        c.instance(a, [i*1.1, 0, 0])
    budget = call("scene.budget")
    assert budget["unique_meshes"] == 1 and budget["triangles"] == 6*budget["unique_triangles"]
    rejected(c, "mesh.generate_lods", ids=[a], ratios=[.6, .25], distances=[25, 10])
    chain = c.generate_lods([a], [.6, .25], distances=[11, 20])["levels"]
    scene = folder / "Levels.meshshade"
    call("scene.save", path=str(scene))
    call("scene.open", path=str(scene))
    counts = [budget["unique_triangles"]] + [level["triangles"] for level in chain]
    for distance, expected in zip([7, 15, 24], counts):
        rendered = call("render.image", path=str(folder / f"distance{distance}.png"),
                        width=320, height=180, samples=1, mode="raster",
                        view=dict(target=[2.6, 0, .5], pitch=.3, yaw=-1.52, distance=distance))
        assert rendered["raster_draws"] <= 2 and rendered["triangles"] == 6 * expected
    call("scene.new", reset_history=True)
    a = call("mesh.add", type="box", dimensions=[1]*3)["id"]
    result = c.finish_asset(a, folder / "Asset", volume=dict(resolution=18, smooth=1),
                            resolution=128, rays=4, front=.1, back=.1, nearest_distance=1)
    assert result["bake"]["attached"] and result["audit"]["passed"]
    assert (folder / "Asset/surface.glb").is_file() and (folder / "Asset/report.json").is_file()
    assert c.audit_asset(result["target"], triangles=1)["issues"] == ["triangles"]
    # Unreal package: stable names, relief data, nothing written when the request is invalid.
    call("scene.new", reset_history=True)
    maps = {}
    for role, color in dict(base_color=(200, 90, 40), normal=(128, 128, 255), orm=(255, 180, 0), height=(90, 90, 90)).items():
        maps[role] = folder / f"{role}.png"
        Image.new("RGB", (16, 16), color).save(maps[role])
    labels = ("Dalle été n°4", "SM_dalle_ete n 4", "Œuvre SM_", "漢字")
    ids = [call("mesh.create", **dict(quad, name=label), position=[i*2, 0, 0])["id"] for i, label in enumerate(labels)]
    for obj in ids[:2]:
        call("material.shaderixel_textures", id=obj, maps={k: str(maps[k]) for k in ("base_color", "normal", "orm")})
        c.parallax(obj, .02 if obj == ids[0] else 0, height=maps["height"], min_steps=6, max_steps=20)
    kit = folder / "Kit"
    for bad in ({ids[0]: "MN_004"}, {ids[0]: "SM_SM_A"}, {ids[0]: "SM_é"}, {ids[0]: "SM_"}, {ids[0]: "SM_a/b"}, {ids[0]: "SM_" + "a" * 49}, {999: "SM_A"},
                {ids[0]: "SM_Same", ids[1]: "SM_SAME"}):
        try:
            c.export_unreal_assembly(kit, names=bad)
        except ValueError:
            assert not kit.exists()
        else:
            raise AssertionError(f"Accepted {bad}")
    hidden = maps["height"].rename(folder / "moved.png")
    try:
        c.export_unreal_assembly(kit)
    except ValueError as error:
        assert "missing height" in str(error) and not kit.exists()
    else:
        raise AssertionError("Exported without its height map")
    hidden.rename(maps["height"])
    package = c.export_unreal_assembly(kit)
    assert [s["name"] for s in package["sources"]] == ["SM_Dalle_ete_n_4", "SM_dalle_ete_n_4_2", "SM_OEuvre_SM", f"SM_Mesh_{ids[3]}"]
    assert [s["label"] for s in package["sources"]] == list(labels)
    assert all((kit / (s["name"] + ".fbx")).is_file() for s in package["sources"])
    slots = [group["materials"][0] for group in package["groups"]]
    assert abs(slots[0]["parallax"]["depth"] - .02) < 1e-6
    assert (slots[0]["parallax"]["min_steps"], slots[0]["parallax"]["max_steps"]) == (6, 20)
    assert (kit / slots[0]["height"]).read_bytes() == maps["height"].read_bytes()
    assert slots[1]["height"] == slots[0]["height"] and slots[1]["parallax"]["depth"] == 0
    assert "parallax" not in slots[2] and "height" not in slots[2]
    assert len(package["warnings"]) == 1 and "relief stays disabled" in package["warnings"][0]
    package = c.export_unreal_assembly(folder / "Named", objects=ids[:2], names={ids[0]: "SM_" + "a" * 48, ids[1]: "SM_MN_004"},
                                       ucx={ids[0]: [{"centre": [0, 0, 0], "size": [1, 1, 1]}]})
    assert [s["name"] for s in package["sources"]] == ["SM_" + "a" * 48, "SM_MN_004"]
    # Unreal reads the shared maps only, so nothing is embedded or copied beside the meshes.
    assert all(p.name.startswith("T_") for p in (folder / "Named").glob("*.png"))
    print("Transfer, cage fallback, coverage guard, CSG, bevel, instancing, LODs, delivery and Unreal package passed")
