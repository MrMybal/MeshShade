# SPDX-License-Identifier: GPL-3.0-or-later
"""One check per exchange defect fixed after 0.15. Generated fixtures only.

Usage: exchange_regressions.py <meshshade-cli> [name of a check ...]
Blender comes from MESHSHADE_BLENDER or from the detection of the CLI under test.
"""
from io import BytesIO
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import traceback
import types
import urllib.request

try:
    from PIL import Image
except ImportError:
    print("skipped: this Python has no Pillow, which generates the textures")
    sys.exit(0)

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
sys.dont_write_bytecode = True
import meshshade_sdk
from meshshade_sdk import Client, MeshShadeError
from meshshade_exchange import read_gltf, write_glb

FIXTURES = r'''
import bpy, math, sys
from pathlib import Path
folder = Path(sys.argv[sys.argv.index("--") + 1])

def clear():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for action in list(bpy.data.actions):
        bpy.data.actions.remove(action)

def cube(name, **options):
    bpy.ops.mesh.primitive_cube_add(size=1, **options)
    bpy.context.object.name = name
    return bpy.context.object

def link(obj):
    bpy.context.scene.collection.objects.link(obj)
    return obj

def rig(names, scale=1):
    armature = bpy.data.armatures.new("Arm")
    skeleton = link(bpy.data.objects.new("Arm", armature))
    bpy.context.view_layer.objects.active = skeleton
    bpy.ops.object.mode_set(mode="EDIT")
    for i, name in enumerate(names):
        bone = armature.edit_bones.new(name)
        bone.head, bone.tail = (0, 0, i), (0, 0, i + 1)
    bpy.ops.object.mode_set(mode="OBJECT")
    obj = cube("Body")
    for name in names:
        obj.vertex_groups.new(name=name).add(range(8), 1, "REPLACE")
    obj.modifiers.new("Armature", "ARMATURE").object = skeleton
    obj.parent = skeleton
    return skeleton, obj

def glb(name):
    bpy.ops.export_scene.gltf(filepath=str(folder / name), export_format="GLB")

# A flat, red and metallic cube without UVs, and an instance of its collection.
clear()
obj = cube("Flat", calc_uvs=False)
material = bpy.data.materials.new("Red")
shader = material.node_tree.nodes["Principled BSDF"]
shader.inputs["Base Color"].default_value = (1, 0, 0, 1)
shader.inputs["Roughness"].default_value = .1
shader.inputs["Metallic"].default_value = 1
obj.data.materials.append(material)
bpy.ops.wm.stl_export(filepath=str(folder / "flat.stl"))
collection = bpy.data.collections.new("Kit")
collection.objects.link(bpy.data.objects.new("Part", obj.data))
instance = link(bpy.data.objects.new("Placed", None))
instance.instance_type, instance.instance_collection, instance.location = "COLLECTION", collection, (5, 0, 0)
bpy.ops.wm.save_as_mainfile(filepath=str(folder / "red.blend"))

# Named layers, and an FBX whose vertex colors are encoded, as Blender writes them by default.
clear()
obj = cube("Layers")
obj.data.uv_layers[0].name = "Paint"
layer = obj.data.color_attributes.new("Dirt", "BYTE_COLOR", "CORNER")
for item in layer.data:
    item.color = (.5, .25, .1, 1)
bpy.ops.wm.save_as_mainfile(filepath=str(folder / "layers.blend"))
bpy.ops.export_scene.fbx(filepath=str(folder / "encoded.fbx"), colors_type="SRGB")

# A textured material: separate roughness and metallic images, normal map and tint.
clear()
obj = cube("Textured")
material = bpy.data.materials.new("Maps")
nodes, links = material.node_tree.nodes, material.node_tree.links
shader = nodes["Principled BSDF"]
def texture(name, color_space="Non-Color"):
    node = nodes.new("ShaderNodeTexImage")
    node.image = bpy.data.images.load(str(folder / (name + ".png")))
    node.image.colorspace_settings.name = color_space
    return node.outputs["Color"]
links.new(texture("base", "sRGB"), shader.inputs["Base Color"])
links.new(texture("rough"), shader.inputs["Roughness"])
links.new(texture("metal"), shader.inputs["Metallic"])
normal = nodes.new("ShaderNodeNormalMap")
links.new(texture("normal"), normal.inputs["Color"])
links.new(normal.outputs["Normal"], shader.inputs["Normal"])
obj.data.materials.append(material)
bpy.ops.wm.save_as_mainfile(filepath=str(folder / "maps.blend"), relative_remap=False)
bpy.ops.export_scene.fbx(filepath=str(folder / "maps.fbx"))
bpy.ops.wm.obj_export(filepath=str(folder / "maps.obj"), export_pbr_extensions=True)

# The motion belongs to the parent only.
clear()
pivot = link(bpy.data.objects.new("Pivot", None))
child = cube("Child")
child.parent, child.location = pivot, (2, 0, 0)
pivot.keyframe_insert("rotation_euler", frame=1)
pivot.rotation_euler = (0, 0, math.pi / 2)
pivot.keyframe_insert("rotation_euler", frame=20)
glb("pivot.glb")

clear()
rig(["A", "B"])
glb("skin.glb")

clear()
skeleton, obj = rig(["Bone"])
bone = skeleton.pose.bones["Bone"]
bone.rotation_mode = "XYZ"
skeleton.animation_data_create()
for name, angle in (("Idle", .2), ("Run", 1.2)):
    action = bpy.data.actions.new(name)
    skeleton.animation_data.action = action
    for frame, value in ((1, 0), (10, angle)):
        bone.rotation_euler = (value, 0, 0)
        bone.keyframe_insert("rotation_euler", frame=frame)
    track = skeleton.animation_data.nla_tracks.new()
    track.name = name
    track.strips.new(name, 1, action)
    skeleton.animation_data.action = None
glb("clips.glb")
bpy.ops.export_scene.fbx(filepath=str(folder / "clips.fbx"), bake_anim_use_nla_strips=False)

clear()
obj = cube("Mirrored")
obj.scale = (-1, 1, 1)
for frame, x in ((1, 0), (5, 1)):
    obj.location = (x, 0, 0)
    obj.keyframe_insert("location", frame=frame)
glb("mirror.glb")

clear()
obj = cube("Face")
obj.shape_key_add(name="Basis")
key = obj.shape_key_add(name="Smile")
key.data[0].co.z += 1
key.value = .25
bpy.ops.export_scene.fbx(filepath=str(folder / "shape.fbx"))
bpy.ops.wm.save_as_mainfile(filepath=str(folder / "shape.blend"))

clear()
cube("Shown")
for name, x in (("Disabled", 3), ("Excluded", 9)):
    obj = cube(name, location=(x, 0, 0))
    obj.modifiers.new("Subsurf", "SUBSURF").levels = 1
backup = bpy.data.collections.new("Backup")
bpy.context.scene.collection.children.link(backup)
obj.users_collection[0].objects.unlink(obj)
backup.objects.link(obj)
bpy.data.objects["Disabled"].hide_viewport = True
bpy.context.view_layer.layer_collection.children["Backup"].exclude = True
bpy.ops.wm.save_as_mainfile(filepath=str(folder / "hidden.blend"))
'''


def pixel(path, at=(3, 3)):
    return Image.open(path).convert("RGB").getpixel(at)


def near(a, b, tolerance=2):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


def objects(client):
    return client.invoke("scene.inspect")["objects"]


def textures(client, folder):
    """The texture files of the first object, through a saved project."""
    path = folder / "maps.meshshade"
    client.invoke("scene.save", path=str(path))
    maps = json.loads(path.read_text(encoding="utf-8"))["objects"][0].get("material", {}).get("textures", {})
    return {key: path.parent / value for key, value in maps.items() if isinstance(value, str)}


def accessor(doc, blob, index, kind):
    import struct
    item = doc["accessors"][index]
    view = doc["bufferViews"][item["bufferView"]]
    width = {"VEC3": 3, "VEC2": 2}[item["type"]]
    start = view.get("byteOffset", 0) + item.get("byteOffset", 0)
    stride = view.get("byteStride", 4 * width)
    return [struct.unpack_from(f"<{width}{kind}", blob, start + i * stride) for i in range(item["count"])]


def seam_angle(mesh):
    """The largest angle between normals at the same position."""
    groups = {}
    for position, normal in zip(mesh["positions"], mesh["normals"]):
        groups.setdefault(tuple(round(v, 5) for v in position), []).append(normal)
    worst = 1.
    for group in groups.values():
        for normal in group[1:]:
            worst = min(worst, sum(a * b for a, b in zip(group[0], normal)))
    return math.degrees(math.acos(max(-1, min(1, worst))))


def sphere(segments=16, rings=8):
    positions, indices = [(0, 0, 1)], []
    for i in range(1, rings):
        for j in range(segments):
            a, b = math.pi * i / rings, 2 * math.pi * j / segments
            positions.append((math.sin(a) * math.cos(b), math.sin(a) * math.sin(b), math.cos(a)))
    positions.append((0, 0, -1))
    ring = lambda i, j: 1 + (i - 1) * segments + j % segments
    for j in range(segments):
        indices += [0, ring(1, j), ring(1, j + 1), len(positions) - 1, ring(rings - 1, j + 1), ring(rings - 1, j)]
        for i in range(1, rings - 1):
            indices += [ring(i, j), ring(i + 1, j), ring(i + 1, j + 1), ring(i, j), ring(i + 1, j + 1), ring(i, j + 1)]
    return dict(name="Sphere", positions=positions, indices=indices)


QUAD = dict(name="Panel", positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]], indices=[0, 1, 2, 0, 2, 3],
            uv=[[0, 0], [1, 0], [1, 1], [0, 1]])


def panel(client, root, *names):
    obj = client.invoke("mesh.create", **QUAD)["id"]
    client.invoke("material.shaderixel_textures", id=obj, maps={
        key: str(root / f"{file}.png") for key, file in names})
    return obj


def bone_widgets(root, work):
    """The icosphere that represents bones in Blender is not geometry."""
    with Client(str(cli)) as c:
        assert c.invoke("scene.import_file", path=str(root / "skin.glb"))["imported"] == 1
        c.invoke("scene.export_file", path=str(work / "again.glb"))
    with Client(str(cli)) as c:
        assert c.invoke("scene.import_file", path=str(work / "again.glb"))["imported"] == 1
        assert [obj["name"] for obj in objects(c)] == ["Body"]


def exported_textures(root, work):
    """FBX and OBJ travel with their textures, after MeshShade closes."""
    for extension in ("fbx", "obj"):
        folder = work / extension
        folder.mkdir()
        with Client(str(cli)) as c:
            panel(c, root, ("base_color", "base"), ("orm", "orm"), ("normal", "normal"))
            result = c.invoke("scene.export_file", path=str(folder / ("model." + extension)))
        assert any("occlusion" in text for text in result["warnings"]), result
        if extension == "obj":
            names = [line.split()[-1] for line in (folder / "model.mtl").read_text().splitlines() if line.startswith("map_")]
            assert len(names) >= 4 and all("/" not in n and "\\" not in n and (folder / n).is_file() for n in names), names
        moved = folder.with_name(extension + " moved")
        folder.rename(moved)
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(moved / ("model." + extension)))
            maps = textures(c, moved)
            assert near(pixel(maps["base_color"]), (200, 40, 40)) and near(pixel(maps["normal"]), (120, 130, 250))
            assert near(pixel(maps["orm"])[1:], (90, 180)), pixel(maps["orm"])


def exported_paint(root, work):
    """Paint layers are flattened for the formats without layers."""
    for extension in ("fbx", "obj"):
        with Client(str(cli)) as c:
            obj = panel(c, root, ("base_color", "base"))
            c.invoke("paint.resolution", id=obj, resolution=64)
            c.invoke("paint.fill", id=obj, channel="base_color", value=[0, 0, 1])
            c.invoke("scene.export_file", path=str(work / ("paint." + extension)))
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(work / ("paint." + extension)))
            assert near(pixel(textures(c, work)["base_color"]), (0, 0, 255))


def shading_after_edits(root, work):
    """UV seams stay smooth and hard edges stay hard."""
    with Client(str(cli)) as c:
        ball = c.invoke("mesh.create", **sphere())["id"]
        c.invoke("mesh.blender_edit", id=ball, method="uv")
        mesh = c.invoke("mesh.read", id=ball)
        assert len(mesh["positions"]) > len(sphere()["positions"]) and seam_angle(mesh) < 1, seam_angle(mesh)
        c.invoke("mesh.blender_edit", id=ball, method="decimate", value=.5)
        assert seam_angle(c.invoke("mesh.read", id=ball)) < 1
        box = c.invoke("mesh.add", type="box", dimensions=[1, 1, 1])["id"]
        c.invoke("mesh.blender_edit", id=box, method="subdivision", value=2)
        assert seam_angle(c.invoke("mesh.read", id=box)) < 1
        # Without UVs, a welded box used to come back with averaged corners.
        corners = [(x, y, z) for x in (0, 1) for y in (0, 1) for z in (0, 1)]
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
        hard = dict(name="Hard", positions=[corners[i] for face in faces for i in face],
                    indices=[4 * f + i for f in range(6) for i in (0, 1, 2, 0, 2, 3)])
        for method, options in (("extrude", dict(faces=[0, 1], value=.5)), ("solidify", dict(value=.1)),
                                ("bisect", dict(axis="z", offset=.5, side="positive"))):
            box = c.invoke("mesh.create", **hard)["id"]
            c.invoke("mesh.blender_edit", id=box, method=method, **options)
            normals = c.invoke("mesh.read", id=box)["normals"]
            assert all(max(map(abs, n)) > .999 for n in normals), method


def authored_normals(root, work):
    """Custom normals survive the MSF1 surfaces used by asset.open and asset.export."""
    tilted = [0, .6, .8]
    with Client(str(cli)) as c:
        obj = c.invoke("mesh.create", **QUAD, normals=[tilted] * 4)["id"]
        c.invoke("mesh.surface.save", id=obj, keep_uv=True, path=str(work / "normals.msf"))
        c.invoke("mesh.surface.save", id=obj, path=str(work / "bare.msf"))
        assert (work / "bare.msf").read_bytes()[4] == 1  # The format before normals still loads.
        c.invoke("mesh.surface.load", path=str(work / "bare.msf"))
        new = c.invoke("mesh.surface.load", path=str(work / "normals.msf"))["id"]
        for normal in c.invoke("mesh.read", id=new)["normals"]:
            assert near(normal, tilted, 1e-5), normal
        c.invoke("material.shaderixel_textures", id=obj, maps={"base_color": str(root / "base.png")})
        c.invoke("scene.export_file", id=obj, path=str(work / "tilted.glb"))
    # The Python side of asset.open and asset.export. The operations need the optional AI component.
    try:
        import numpy
    except ImportError:
        return
    from reconstruction_engines import pack_asset, unpack_asset
    plan = dict(ram_budget_mb=4096)
    unpacked = unpack_asset(dict(input=str(work / "tilted.glb"), maps=True), work, plan)
    surface = work / unpacked["output"]
    assert surface.read_bytes()[4] == 4
    material = dict(unpacked["material"], maps={"base_color": str(root / "base.png")})
    packed = pack_asset(dict(input=str(surface), material=material, profile="color"), work, plan)
    doc, blob = read_gltf(work / packed["output"])
    normals = accessor(doc, blob, doc["meshes"][0]["primitives"][0]["attributes"]["NORMAL"], "f")
    assert all(near(normal, (0, .8, -.6), 1e-4) for normal in normals), normals


def accented_path(root, work):
    """A folder outside the ANSI code page in PATH does not hide the programs."""
    folder = work / "R\u00e9mi \u65e5\u672c"
    folder.mkdir()
    fake = folder / ("blender.exe" if os.name == "nt" else "blender")
    fake.write_bytes(b"")
    fake.chmod(0o755)
    environment = {k: v for k, v in os.environ.items() if k.upper() not in ("MESHSHADE_BLENDER", "PATH")}
    environment["PATH"] = os.pathsep.join([str(folder), os.environ["PATH"]])
    process = subprocess.run([str(cli), "jsonl"], input=json.dumps({"method": "invoke", "name": "scene.exchange_info",
                             "arguments": {}}) + "\n", capture_output=True, text=True, encoding="utf-8", env=environment)
    answer = json.loads(process.stdout.splitlines()[0])
    assert str(folder) in json.dumps(answer, ensure_ascii=False).replace("\\\\", "\\"), answer


def imported_textures(root, work):
    """BLEND, FBX and OBJ textures are imported, with a warning for a missing one."""
    for name in ("maps.blend", "maps.fbx", "maps.obj"):
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(root / name))
            maps = textures(c, work)
            assert near(pixel(maps["base_color"]), (200, 40, 40)), name
            assert near(pixel(maps["orm"])[1:], (90, 180)), (name, pixel(maps["orm"]))
            assert near(pixel(maps["normal"]), (120, 130, 250)), name
    with Client(str(cli)) as c:
        text = (root / "maps.mtl").read_text().replace("base.png", "missing.png")
        (work / "maps.mtl").write_text(text)
        (work / "maps.obj").write_bytes((root / "maps.obj").read_bytes())
        result = c.invoke("scene.import_file", path=str(work / "maps.obj"))
        assert any("missing" in text for text in result["warnings"]), result


def imported_values(root, work):
    """Principled values, not the viewport colour."""
    for operation in ("scene.import_file", "scene.import_blender"):
        with Client(str(cli)) as c:
            c.invoke(operation, path=str(root / "red.blend"))
            material = next(o for o in objects(c) if o["name"] == "Flat")["material"]
            assert near(material["color"], (1, 0, 0), 1e-4) and near(
                [material["metallic"], material["roughness"]], (1, .1), 1e-4), material


def animation_clips(root, work):
    """Ignored clips are listed and can be chosen."""
    def angle(client):
        obj = objects(client)[0]["id"]
        client.invoke("scene.export_file", id=obj, path=str(work / "pose.glb"))
        doc, blob = read_gltf(work / "pose.glb")
        assert len(doc["animations"]) == 1
        import struct
        turn = 0
        for channel in doc["animations"][0]["channels"]:
            if channel["target"]["path"] == "rotation":
                item = doc["accessors"][doc["animations"][0]["samplers"][channel["sampler"]]["output"]]
                start = doc["bufferViews"][item["bufferView"]].get("byteOffset", 0) + item.get("byteOffset", 0)
                keys = [struct.unpack_from("<4f", blob, start + 16 * i) for i in range(item["count"])]
                turn = max(turn, *(2 * math.acos(min(1, abs(sum(a * b for a, b in zip(keys[0], k))))) for k in keys))
        return turn

    for name in ("clips.glb", "clips.fbx"):
        for clip, ignored, expected in (("Idle", "Run", .2), ("Run", "Idle", 1.2)):
            with Client(str(cli)) as c:
                result = c.invoke("scene.import_file", path=str(root / name), clip=clip)
                assert any(ignored in text for text in result["warnings"]), result
                assert abs(angle(c) - expected) < .01, (name, clip, angle(c))
    with Client(str(cli)) as c:
        assert "Run" in str(c.invoke("scene.import_file", path=str(root / "clips.glb"))["warnings"])
        assert abs(angle(c) - .2) < .01


def animated_parents(root, work):
    with Client(str(cli)) as c:
        result = c.invoke("scene.import_file", path=str(root / "pivot.glb"))
        assert result["timeline"]["last"] == 20
        c.invoke("scene.save", path=str(work / "pivot.meshshade"))
        keys = json.loads((work / "pivot.meshshade").read_text(encoding="utf-8"))["objects"][0]["keyframes"]
        assert near(keys[0]["position"], (2, 0, 0), 1e-3) and near(keys[-1]["position"], (0, 2, 0), 1e-3), keys[-1]


def shape_keys(root, work):
    for name in ("shape.blend", "shape.fbx"):
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(root / name))
            c.invoke("scene.save", path=str(work / "shape.meshshade"))
            obj = json.loads((work / "shape.meshshade").read_text(encoding="utf-8"))["objects"][0]
            morph, = obj["morphs"]
            assert morph["name"] == "Smile" and abs(morph["weight"] - .25) < 1e-4, name
            assert len(morph["deltas"]) >= 3 and abs(max(max(map(abs, d[1])) for d in morph["deltas"]) - 1) < 1e-3
            assert max(max(p) for p in obj["mesh"]["positions"]) < .51  # The basis, without the weight.


def collection_instances(root, work):
    with Client(str(cli)) as c:
        assert c.invoke("scene.import_file", path=str(root / "red.blend"))["imported"] == 2
        assert any(near(obj["position"], (5, 0, 0), 1e-4) for obj in objects(c))


def hidden_objects(root, work):
    """Blender does not evaluate disabled objects. They keep their place and modifiers, and stay hidden."""
    with Client(str(cli)) as c:
        assert c.invoke("scene.import_file", path=str(root / "hidden.blend"))["imported"] == 3
        found = {o["name"]: o for o in objects(c)}
        assert [found[n]["position"][0] for n in ("Shown", "Disabled", "Excluded")] == [0, 3, 9]
        assert [found[n].get("visible", True) for n in ("Shown", "Disabled", "Excluded")] == [True, False, False]
        assert found["Shown"]["triangles"] == 12 and found["Disabled"]["triangles"] == found["Excluded"]["triangles"] == 48


def collapsed_triangles(root, work):
    """Blender never finished on a face that names a vertex twice."""
    corners = [[x, y, z] for x in (0, 1) for y in (0, 1) for z in (0, 1)]
    quads = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    box = dict(name="Box", positions=corners, indices=[0, 1, 1] + [q[i] for q in quads for i in (0, 1, 2, 0, 2, 3)] + [0, 0, 0],
               face_sizes=[3] + [4] * 6 + [3], face_materials=[1, 0, 1, 0, 0, 0, 0, 1], materials=[{"name": "A"}, {"name": "B"}])
    with Client(str(cli)) as c:
        for method, options, triangles in (("uv", {}, 12), ("extrude", dict(faces=[1, 2], value=.5), 20), ("delete_faces", dict(faces=[3, 4]), 10)):
            i = c.invoke("mesh.create", **box)["id"]
            c.invoke("mesh.blender_edit", id=i, method=method, **options)
            mesh = c.invoke("mesh.read", id=i)
            assert len(mesh["indices"]) == 3 * triangles, (method, len(mesh["indices"]) // 3)
            # The selection and the slots follow the faces that remain.
            assert (1 in mesh.get("face_materials", [])) == (method != "delete_faces"), method


def extruded_region(root, work):
    """The original faces used to stay inside the solid, and could turn some of the others."""
    corners = [[x, y, z] for x in (0, 1) for y in (0, 1) for z in (0, 1)]
    quads = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    with Client(str(cli)) as c:
        for faces, value, volume in (([0, 1], .5, 1.5), ([2, 3], .5, 1.5), ([2, 3], -.2, .8), ([0], .5, 1.25)):
            i = c.invoke("mesh.create", name="Box", positions=corners, indices=[q[k] for q in quads for k in (0, 1, 2, 0, 2, 3)],
                         face_sizes=[4] * 6)["id"]
            c.invoke("mesh.blender_edit", id=i, method="extrude", faces=faces, value=value)
            mesh = c.invoke("mesh.read", id=i)
            points = [tuple(round(v, 5) for v in p) for p in mesh["positions"]]
            solid = [[points[k] for k in mesh["indices"][t:t + 3]] for t in range(0, len(mesh["indices"]), 3)]
            edges = [tuple(sorted((t[a], t[a - 1]))) for t in solid for a in range(3)]
            assert all(edges.count(edge) == 2 for edge in edges), (faces, value)
            total = sum(p[0] * (q[1] * r[2] - q[2] * r[1]) + p[1] * (q[2] * r[0] - q[0] * r[2]) + p[2] * (q[0] * r[1] - q[1] * r[0])
                        for p, q, r in solid) / 6
            assert abs(total - volume) < 1e-4, (faces, value, total)


def sheet_orientation(root, work):
    """An open sheet has no inside: an edit keeps the side its faces already show."""
    with Client(str(cli)) as c:
        for bend in (1, -1):
            for up in (True, False):
                points = [[x / 4, y / 4, bend * ((x / 4 - .5) ** 2 + (y / 4 - .5) ** 2)] for y in range(5) for x in range(5)]
                indices = []
                for a in (y * 5 + x for y in range(4) for x in range(4)):
                    quad = (a, a + 1, a + 6, a + 5) if up else (a, a + 5, a + 6, a + 1)
                    indices += [quad[i] for i in (0, 1, 2, 0, 2, 3)]
                i = c.invoke("mesh.create", name="Sheet", positions=points, indices=indices, face_sizes=[4] * 16)["id"]
                c.invoke("mesh.blender_edit", id=i, method="subdivision", value=1)
                mean = sum(n[2] for n in c.invoke("mesh.read", id=i)["normals"])
                assert (mean > 0) == up, (bend, up, mean)


def flat_shading(root, work):
    for name in ("red.blend", "flat.stl"):
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(root / name))
            normals = c.invoke("mesh.read", id=objects(c)[0]["id"])["normals"]
            assert len(normals) == 24 and all(max(map(abs, n)) > .999 for n in normals), name


def emissive_factor(root, work):
    """An emissive map added to an imported material is visible."""
    with Client(str(cli)) as c:
        panel(c, root, ("base_color", "base"))
        c.invoke("scene.export_file", path=str(work / "plain.glb"))
    with Client(str(cli)) as c:
        c.invoke("scene.import_file", path=str(work / "plain.glb"))
        c.invoke("material.shaderixel_textures", id=objects(c)[0]["id"], maps={
            "base_color": str(root / "base.png"), "emissive": str(root / "base.png")})
        c.invoke("scene.export_file", path=str(work / "lit.glb"))
    material = read_gltf(work / "lit.glb")[0]["materials"][0]
    assert "emissiveTexture" in material and material.get("emissiveFactor") == [1, 1, 1], material


def tolerant_import(root, work):
    """One unsupported element does not reject the file."""
    with Client(str(cli)) as c:
        c.invoke("scene.import_file", path=str(root / "mirror.glb"))
        c.invoke("scene.export_file", path=str(work / "mirror.glb"))
    with Client(str(cli)) as c:
        panel(c, root, ("base_color", "base"))
        c.invoke("scene.export_file", path=str(work / "plain.glb"))
    doc, blob = read_gltf(work / "plain.glb")
    webp = BytesIO()
    Image.new("RGB", (8, 8), (10, 200, 30)).save(webp, "WEBP", lossless=True)
    blob = blob[:doc["buffers"][0]["byteLength"]]
    blob += b"\0" * (-len(blob) % 4)
    doc["bufferViews"].append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(webp.getvalue())})
    blob += webp.getvalue()
    doc["buffers"][0]["byteLength"] = len(blob)
    doc["images"] = [{"bufferView": len(doc["bufferViews"]) - 1, "mimeType": "image/webp"}]
    doc["textures"] = [{"extensions": {"EXT_texture_webp": {"source": 0}}}]
    doc["extensionsUsed"] = doc["extensionsRequired"] = ["EXT_texture_webp"]
    write_glb(work / "webp.glb", doc, blob)
    with Client(str(cli)) as c:
        c.invoke("scene.import_file", path=str(work / "webp.glb"))
        assert near(pixel(textures(c, work)["base_color"]), (10, 200, 30))
    doc["textures"] = [{"extensions": {"KHR_texture_basisu": {"source": 0}}}]
    doc["extensionsUsed"] = doc["extensionsRequired"] = ["KHR_texture_basisu"]
    write_glb(work / "ktx.glb", doc, blob)
    with Client(str(cli)) as c:
        result = c.invoke("scene.import_file", path=str(work / "ktx.glb"))
        assert result["imported"] == 1 and result["warnings"]


def tolerant_ifc(root, work):
    """A product without valid geometry is skipped. IfcOpenShell is replaced by a stub."""
    class Product(types.SimpleNamespace):
        def is_a(self, kind=None):
            return self.kind if kind is None else self.kind == kind

    def create_shape(_, product):
        if product.Name == "Broken":
            raise RuntimeError("Failed to process shape")
        return types.SimpleNamespace(geometry=types.SimpleNamespace(verts=[0, 0, 0, 1, 0, 0, 0, 1, 0], faces=[0, 1, 2]))

    products = [Product(kind="IfcFurniture", Name=name, GlobalId=name, Representation=True) for name in ("Broken", "Chair")]
    stubs = {name: types.ModuleType(name) for name in ("ifcopenshell", "ifcopenshell.geom", "ifcopenshell.util",
                                                       "ifcopenshell.util.element", "ifcopenshell.util.unit")}
    stubs["ifcopenshell"].geom = stubs["ifcopenshell.geom"]
    stubs["ifcopenshell"].open = lambda path: types.SimpleNamespace(by_type=lambda kind: products)
    stubs["ifcopenshell.geom"].settings = lambda: types.SimpleNamespace(set=lambda *_: None)
    stubs["ifcopenshell.geom"].create_shape = create_shape
    stubs["ifcopenshell.util.element"].get_container = lambda *_, **__: None
    stubs["ifcopenshell.util.element"].get_pset = lambda *_: None
    stubs["ifcopenshell.util.unit"].calculate_unit_scale = lambda _: 1
    previous = {name: sys.modules.get(name) for name in stubs}
    sys.modules.update(stubs)
    try:
        from bim_exchange import import_ifc
        result = import_ifc({"path": "stub.ifc"})
    finally:
        for name, module in previous.items():
            if module is None:
                del sys.modules[name]
            else:
                sys.modules[name] = module
    assert [entry["name"] for entry in result["objects"]] == ["Chair"]
    assert len(result["warnings"]) == 1 and "Broken" in result["warnings"][0]


def client_timeouts(root, work):
    """The client waits longer than the four minutes of a worker, and reports its own error."""
    waited = []

    def expire(self, request, timeout):
        waited.append(timeout)
        raise TimeoutError("timed out")

    original = urllib.request.OpenerDirector.open
    urllib.request.OpenerDirector.open = lambda self, request, data=None, timeout=None: expire(self, request, timeout)
    try:
        client = Client(port=9, token="test")
        for name in ("scene.export_file", "asset.export"):
            try:
                client.invoke(name)
            except MeshShadeError as error:
                assert error.code == "Timeout"
    finally:
        urllib.request.OpenerDirector.open = original
    assert waited[0] > 240 and waited[1] > 180 * 60, waited


def cancelled_export(root, work):
    """Cancelling leaves no staging folder beside the destination."""
    folder = work / "destination"
    folder.mkdir()
    process = subprocess.Popen([str(cli), "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, text=True, encoding="utf-8")

    def send(**message):
        process.stdin.write(json.dumps(dict(jsonrpc="2.0", **message)) + "\n")
        process.stdin.flush()

    def staged():
        return [path for path in folder.iterdir() if path.name.startswith(".meshshade-")]

    try:
        send(id=1, method="initialize", params=dict(protocolVersion="2025-06-18", capabilities={},
                                                   clientInfo=dict(name="test", version="1")))
        process.stdout.readline()
        send(method="notifications/initialized")
        size = 500
        mesh = dict(name="Large", positions=[(x, y, 0) for y in range(size) for x in range(size)],
                    indices=[i for y in range(size - 1) for x in range(size - 1) for a in [y * size + x]
                             for i in (a, a + 1, a + size + 1, a, a + size + 1, a + size)])
        (work / "large.json").write_text(json.dumps(mesh))
        send(id=2, method="tools/call", params=dict(name="mesh.create_file", arguments=dict(path=str(work / "large.json"))))
        answer = json.loads(process.stdout.readline())
        assert not answer["result"].get("isError"), answer
        send(id=3, method="tools/call", params=dict(name="scene.export_file", arguments=dict(path=str(folder / "large.fbx"))))
        limit = time.monotonic() + 120
        while not staged():
            assert time.monotonic() < limit, "The export did not start"
            time.sleep(.005)
        time.sleep(.3)
        send(method="notifications/cancelled", params=dict(requestId=3))
        limit = time.monotonic() + 10
        while staged() and time.monotonic() < limit:
            time.sleep(.05)
        assert not list(folder.iterdir()), list(folder.iterdir())
    finally:
        process.stdin.close()
        try:
            process.wait(20)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def obj_with_materials(root, work):
    """An OBJ that cannot be replaced keeps its MTL."""
    target = work / "model.obj"
    with Client(str(cli)) as c:
        obj = c.invoke("mesh.create", **QUAD)["id"]
        c.invoke("material.set", id=obj, name="First", color=[1, 0, 0], roughness=.5, metallic=0)
        c.invoke("scene.export_file", path=str(target))
        before = {path.name: path.read_bytes() for path in work.iterdir()}
        c.invoke("material.set", id=obj, name="Second", color=[0, 1, 0], roughness=.5, metallic=0)
        if os.name == "nt":  # Elsewhere an open file can be replaced.
            with target.open("rb"):
                try:
                    c.invoke("scene.export_file", path=str(target))
                    raise AssertionError("Replaced a file in use")
                except MeshShadeError as error:
                    assert "model.obj" in str(error), error
            assert {path.name: path.read_bytes() for path in work.iterdir()} == before
        c.invoke("scene.export_file", path=str(target))
        assert b"Second" in target.read_bytes() and b"Second" in target.with_suffix(".mtl").read_bytes()
        assert len(list(work.iterdir())) == 2


def missing_folder(root, work):
    with Client(str(cli)) as c:
        c.invoke("mesh.create", **QUAD)
        for name in ("absent/model.glb", "absent/model.obj"):
            try:
                c.invoke("scene.export_file", path=str(work / name))
                raise AssertionError("Exported to a missing folder")
            except MeshShadeError as error:
                assert error.code == "WriteError" and "absent" in str(error) and ".meshshade-" not in str(error), error


def children(parent):
    """Process identifiers started by a process."""
    if os.name != "nt":
        found = subprocess.run(["ps", "-A", "-o", "pid=,ppid="], capture_output=True, text=True, check=True).stdout
        return {int(pid) for pid, owner in map(str.split, found.splitlines()) if int(owner) == parent}
    import ctypes
    from ctypes import wintypes

    class Entry(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD), ("pid", wintypes.DWORD),
                    ("heap", ctypes.c_size_t), ("module", wintypes.DWORD), ("threads", wintypes.DWORD),
                    ("parent", wintypes.DWORD), ("priority", wintypes.LONG), ("flags", wintypes.DWORD),
                    ("name", ctypes.c_wchar * 260)]

    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel.Process32FirstW.argtypes = kernel.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    snapshot = kernel.CreateToolhelp32Snapshot(2, 0)
    entry, found = Entry(size=ctypes.sizeof(Entry)), set()
    more = kernel.Process32FirstW(snapshot, ctypes.byref(entry))
    while more:
        if entry.parent == parent and "blender" in entry.name.lower():
            found.add(entry.pid)
        more = kernel.Process32NextW(snapshot, ctypes.byref(entry))
    kernel.CloseHandle(snapshot)
    return found


def warm_blender(root, work):
    """Repeated edits share a process and return exactly what a new process returns."""
    steps = [("uv", {}), ("extrude", dict(faces=[0], value=.2)), ("bevel", dict(value=.02)),
             ("subdivision", dict(value=1)), ("decimate", dict(value=.5)), ("remesh", dict(value=.05))]

    def run():
        results, idle = [], []
        with Client(str(cli)) as c:
            for method, options in steps:
                obj = c.invoke("mesh.create", **sphere())["id"]
                c.invoke("mesh.blender_edit", id=obj, method=method, **options)
                results.append(c.invoke("mesh.read", id=obj))
                idle.append(children(c.process.pid))
            # An error does not affect the next job.
            try:
                c.invoke("mesh.blender_edit", id=obj, method="delete_edges", edges=[[0, 100]])
                raise AssertionError("Accepted an invalid edge")
            except MeshShadeError:
                pass
            obj = c.invoke("mesh.create", **sphere())["id"]
            c.invoke("mesh.blender_edit", id=obj, method="uv")
            assert c.invoke("mesh.read", id=obj)["uv"] == results[0]["uv"]
        return results, idle

    warm, idle = run()
    os.environ["MESHSHADE_WARM_BLENDER"] = "0"
    try:
        cold, separate = run()
    finally:
        del os.environ["MESHSHADE_WARM_BLENDER"]
    assert warm == cold
    assert len(idle[0]) == 1 and all(processes == idle[0] for processes in idle), idle
    assert not any(separate), separate


def shared_instances(root, work):
    """Linked objects are one glTF mesh, unless their materials differ."""
    with Client(str(cli)) as c:
        source = c.invoke("mesh.create", **sphere())["id"]
        c.invoke("material.set", id=source, name="Red", color=[1, 0, 0], roughness=.5, metallic=0)
        copies = [c.invoke("object.duplicate", id=source, linked=True, offset=[3 * i, 0, 0])["id"] for i in range(1, 5)]
        c.invoke("material.set", id=copies[-1], name="Blue", color=[0, 0, 1], roughness=.5, metallic=0)
        c.invoke("mesh.array", id=copies[0], count=2, step=[0, 5, 0])
        assert c.invoke("scene.export_file", path=str(work / "scene.glb"))["exported"] == 6
        c.invoke("scene.export_file", path=str(work / "scene.fbx"))
        c.invoke("scene.export_file", path=str(work / "scene.obj"))
    doc, _ = read_gltf(work / "scene.glb")
    nodes = [node for node in doc["nodes"] if "mesh" in node]
    colors = [doc["materials"][doc["meshes"][n["mesh"]]["primitives"][0]["material"]]["name"] for n in nodes]
    assert len(nodes) == 6 and len(doc["meshes"]) == 2 and sorted(colors) == ["Blue"] + ["Red"] * 5, colors
    for name in ("scene.glb", "scene.fbx", "scene.obj"):
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(work / name))
            found = objects(c)
            assert len(found) == 6
            assert sum(near(o["material"]["color"], (0, 0, 1), .01) for o in found) == 1, name
            size = len(sphere()["indices"])
            assert all(len(c.invoke("mesh.read", id=o["id"])["indices"]) == size for o in found)


def named_layers(root, work):
    """Names, linear colors and welded vertices survive a file and a round trip."""
    wanted = (.5, .25, .1)

    def first(c):
        item = objects(c)[-1]
        return item.get("layer_names"), c.invoke("mesh.read", id=item["id"])
    with Client(str(cli)) as c:
        c.invoke("scene.import_blender", path=str(root / "layers.blend"))
        names, mesh = first(c)
        assert names == {"uv": "Paint", "colors": "Dirt"} and near(mesh["colors"][0][:3], wanted, .01), (names, mesh["colors"][0])
        for suffix in ("fbx", "glb"):
            c.invoke("scene.export_file", path=str(work / f"layers.{suffix}"))
        count = len(mesh["positions"])
    for suffix in ("fbx", "glb"):
        with Client(str(cli)) as c:
            c.invoke("scene.import_file", path=str(work / f"layers.{suffix}"))
            names, mesh = first(c)
            assert near(mesh["colors"][0][:3], wanted, .01), (suffix, mesh["colors"][0])
            assert len(mesh["positions"]) == count, (suffix, len(mesh["positions"]), count)
            assert suffix != "fbx" or names == {"uv": "Paint", "colors": "Dirt"}, names
    # An FBX does not say how its colors are encoded: warn, and accept the answer.
    for options, expected in ({}, False), ({"vertex_colors": "srgb"}, True):
        with Client(str(cli)) as c:
            result = c.invoke("scene.import_file", path=str(root / "encoded.fbx"), **options)
            assert any("vertex_colors=srgb" in text for text in result.get("warnings", ())) != expected, result.get("warnings")
            assert near(first(c)[1]["colors"][0][:3], wanted, .01) == expected


CHECKS = [bone_widgets, exported_textures, exported_paint, shading_after_edits, authored_normals, accented_path,
          imported_textures, imported_values, animation_clips, animated_parents, shape_keys, collection_instances,
          hidden_objects, collapsed_triangles, extruded_region, sheet_orientation,
          flat_shading, emissive_factor, tolerant_import, tolerant_ifc, client_timeouts, cancelled_export,
          obj_with_materials, missing_folder, warm_blender, shared_instances, named_layers]


def main():
    try:
        with Client(str(cli)) as c:
            info = c.invoke("scene.exchange_info")
    except MeshShadeError:
        info = {}
    blender = os.getenv("MESHSHADE_BLENDER") or info.get("blender") or info.get("path")
    if not blender or not Path(blender).is_file():
        print("skipped: Blender was not found. Set MESHSHADE_BLENDER to run the exchange regressions")
        return 0
    os.environ["MESHSHADE_BLENDER"] = str(blender)
    wanted = sys.argv[2:]
    failures = 0
    with tempfile.TemporaryDirectory(prefix="meshshade-exchange-") as directory:
        root = Path(directory) / "fixtures"
        root.mkdir()
        for name, color in dict(base=(200, 40, 40), rough=(90, 90, 90), metal=(180, 180, 180), normal=(120, 130, 250),
                                orm=(100, 90, 180)).items():
            image = Image.new("RGB", (8, 8), color)
            if name in ("rough", "metal", "orm"):
                image.putpixel((0, 0), (10, 20, 30))  # Not a constant.
            image.save(root / f"{name}.png")
        script = root / "fixtures.py"
        script.write_text(FIXTURES, encoding="utf-8")
        result = subprocess.run([str(blender), "--background", "--factory-startup", "--python-exit-code", "7",
                                 "--python", str(script), "--", str(root)], capture_output=True, text=True, errors="replace")
        assert result.returncode == 0, result.stderr
        for check in CHECKS:
            if wanted and check.__name__ not in wanted:
                continue
            work = Path(directory) / check.__name__
            work.mkdir()
            start = time.perf_counter()
            try:
                check(root, work)
                print(f"passed  {check.__name__} ({time.perf_counter() - start:.1f} s)", flush=True)
            except Exception as error:
                failures += 1
                print(f"FAILED  {check.__name__}: {type(error).__name__}: {str(error)[:300]}", flush=True)
                if wanted:
                    traceback.print_exc()
    print(f"{failures} exchange regressions failed" if failures else "Exchange regressions verified")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
