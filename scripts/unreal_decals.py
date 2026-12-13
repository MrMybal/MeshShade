# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the copy next to Decals.json in Unreal Editor with Python and Editor Scripting Utilities.

Creates a dedicated content folder per package and adds actors to the current
level. Does not save the level, overwrite existing assets or execute manifest code.
"""
import hashlib
import json
from pathlib import Path
import unreal as u


def load_package(root):
    data = json.loads((root / "Decals.json").read_text(encoding="utf-8"))
    if data["format"] != "MeshShade.Decals.1" or data["units"] != "metre" or data["up"] != "Z":
        raise ValueError("Expected MeshShade.Decals.1 in metres, Z up")
    digest = hashlib.sha256(json.dumps(data, sort_keys=True).encode("utf-8"))
    files = set()
    for entry in data["decals"]:
        paths = [(file, ".png") for file in entry["maps"].values() if isinstance(file, str)]
        if entry["mode"] == "mesh":
            paths.append((entry["fbx"], ".fbx"))
        for file, suffix in paths:
            src = (root / file).resolve()
            if src.parent != root or src.suffix.lower() != suffix or not src.is_file():
                raise ValueError("Use the self-contained SDK export with unreal=True")
            if src not in files:
                digest.update(src.read_bytes())
                files.add(src)
    return data["decals"], digest.hexdigest()[:16]


E = u.EditorAssetLibrary
M = u.MaterialEditingLibrary
tools = u.AssetToolsHelpers.get_asset_tools()


def props(obj, **values):
    for k, v in values.items():
        obj.set_editor_property(k, v)
    return obj


def save(obj):
    if not E.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError("Cannot save " + obj.get_path_name())


def create(folder, name, cls, factory):
    asset = tools.create_asset(name, folder, cls, factory)
    if not asset:
        raise RuntimeError("Cannot create " + name)
    return asset


def import_file(path, folder, kind, directx=False):
    mesh = kind == "mesh"
    task = props(u.AssetImportTask(), filename=str(path), destination_path=folder,
                 destination_name=path.stem, automated=True, replace_existing=False, save=False)
    if mesh:
        opts = props(u.FbxImportUI(), automated_import_should_detect_type=False,
                     mesh_type_to_import=u.FBXImportType.FBXIT_STATIC_MESH, import_mesh=True,
                     import_textures=False, import_materials=False, import_as_skeletal=False, import_animations=False)
        props(opts.get_editor_property("static_mesh_import_data"), combine_meshes=True, build_nanite=False,
              generate_lightmap_u_vs=False, auto_generate_collision=False, transform_vertex_to_absolute=True,
              normal_import_method=u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
        props(task, options=opts, factory=u.FbxFactory())
    tools.import_asset_tasks([task])
    obj = next((v for v in task.get_objects() if isinstance(v, u.StaticMesh if mesh else u.Texture2D)), None)
    if not obj:
        raise RuntimeError("Import failed for " + path.name)
    if not mesh:
        if kind == "normal":
            props(obj, compression_settings=u.TextureCompressionSettings.TC_NORMALMAP,
                  flip_green_channel=not directx)
        elif kind == "orm":
            props(obj, compression_settings=u.TextureCompressionSettings.TC_MASKS)
        else:
            props(obj, compression_settings=u.TextureCompressionSettings.TC_DEFAULT)
        # Interchange may guess that a blue emission or albedo map is a normal map.
        # Set the transfer function only after changing its compression.
        color = kind in ("base_color", "emissive")
        props(obj, srgb=color, address_x=u.TextureAddress.TA_CLAMP, address_y=u.TextureAddress.TA_CLAMP)
        if obj.get_editor_property("srgb") != color:
            raise RuntimeError("Invalid color space after import of " + path.name)
    save(obj)
    return obj


def build_parent(folder, textures, signature):
    mat = create(folder, "M_Decal_" + signature, u.Material, u.MaterialFactoryNew())
    props(mat, blend_mode=u.BlendMode.BLEND_TRANSLUCENT,
          material_domain=u.MaterialDomain.MD_DEFERRED_DECAL, two_sided=True)

    def node(op, **properties):
        return props(M.create_material_expression(mat, getattr(u, "MaterialExpression" + op)), **properties)

    def connect(a, output, b, pin):
        if not M.connect_material_expressions(a, output, b, pin):
            raise RuntimeError("Cannot connect " + pin)

    def bind(a, output, pin):
        if not M.connect_material_property(a, output, getattr(u.MaterialProperty, "MP_" + pin)):
            raise RuntimeError("Cannot bind " + pin)

    kinds = u.MaterialSamplerType
    samples = {}
    for key, texture in textures.items():
        sampler = {"normal": kinds.SAMPLERTYPE_NORMAL, "orm": kinds.SAMPLERTYPE_MASKS}.get(key, kinds.SAMPLERTYPE_COLOR)
        samples[key] = node("TextureSampleParameter2D", parameter_name=key, texture=texture, sampler_type=sampler)

    for param, output, key, pin in [("Tint", "RGB", "base_color", "BASE_COLOR"),
                                    ("Opacity", "A", "base_color", "OPACITY"),
                                    ("Roughness", "G", "orm", "ROUGHNESS"),
                                    ("Metallic", "B", "orm", "METALLIC")]:
        factor = (node("VectorParameter", parameter_name=param, default_value=u.LinearColor(1, 1, 1, 1))
                  if param == "Tint" else node("ScalarParameter", parameter_name=param, default_value=1.))
        if key in samples:
            mul = node("Multiply")
            connect(samples[key], output, mul, "A")
            connect(factor, "", mul, "B")
            factor = mul
        bind(factor, "", pin)
    if "normal" in samples:
        bind(samples["normal"], "RGB", "NORMAL")
    if "emissive" in samples:
        bind(samples["emissive"], "RGB", "EMISSIVE_COLOR")
    M.layout_material_expressions(mat)
    M.recompile_material(mat)
    save(mat)
    return mat


def world_vector(values, scale=1.):
    x, y, z = values
    return u.Vector(x*scale, -y*scale, z*scale)


def import_decals(root):
    entries, key = load_package(root)
    folder = "/Game/MeshShade/Decals/D_" + key
    base, suffix = folder, 1
    while E.does_directory_exist(folder):
        folder = base + "_" + str(suffix)
        suffix += 1
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    old = {str(tag) for actor in actors.get_all_level_actors() for tag in actor.tags}
    prepared, textures, parents, meshes = {}, {}, {}, set()
    count = 0
    for entry in entries:
        obj = int(entry["id"])
        projected = entry["mode"] == "projected"
        # Blender bakes transforms and repetitions into one FBX per mesh object.
        if not projected and obj in meshes:
            continue
        meshes.add(obj)
        tag = f"MeshShade_{key}_{obj}_{int(entry['copy'])}"
        if tag in old:
            continue
        if obj not in prepared:
            maps = {}
            for channel, filename in entry["maps"].items():
                if channel not in ("base_color", "normal", "emissive", "orm"):
                    continue
                directx = channel == "normal" and entry["maps"].get("directx_normal", False)
                ref = (channel, filename, directx)
                if ref not in textures:
                    sub = folder + "/" + channel + ("_DX" if directx else "")
                    textures[ref] = import_file(root / filename, sub, channel, directx)
                maps[channel] = textures[ref]
            signature = "_".join(sorted(maps))
            if signature not in parents:
                parents[signature] = build_parent(folder, maps, signature)
            mi = create(folder, "MI_Decal_" + str(obj), u.MaterialInstanceConstant,
                        u.MaterialInstanceConstantFactoryNew())
            M.set_material_instance_parent(mi, parents[signature])
            for name, image in maps.items():
                M.set_material_instance_texture_parameter_value(mi, name, image)
            M.set_material_instance_vector_parameter_value(mi, "Tint", u.LinearColor(*entry["color"], 1))
            for param in ("Opacity", "Roughness", "Metallic"):
                M.set_material_instance_scalar_parameter_value(mi, param, float(entry[param.lower()]))
            M.update_material_instance(mi)
            save(mi)
            prepared[obj] = mi
        mi = prepared[obj]
        if projected:
            # UE samples local Z as texture U and Y as texture V. FBX flips world Y.
            rot = u.MathLibrary.make_rot_from_xz(world_vector(entry["normal"], -1), world_vector(entry["axis_u"]))
            actor = actors.spawn_actor_from_class(u.DecalActor, world_vector(entry["position"], 100), rot)
            comp = actor.get_component_by_class(u.DecalComponent)
            w, h, depth = entry["dimensions"]
            props(comp, decal_size=u.Vector(depth*50, h*50, w*50))
            comp.set_sort_order(int(entry["order"]))
            comp.set_decal_material(mi)
        else:
            mesh = import_file(root / entry["fbx"], folder + "/Meshes", "mesh")
            actor = actors.spawn_actor_from_class(u.StaticMeshActor, u.Vector(), u.Rotator())
            comp = actor.static_mesh_component
            comp.set_static_mesh(mesh)
            comp.set_material(0, mi)
            comp.set_cast_shadow(False)
            comp.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
            props(comp, translucency_sort_priority=int(entry["order"]))
        actor.set_actor_label("MeshShade - " + entry["name"])
        props(actor, tags=[u.Name(tag)])
        count += 1
    u.log(f"MeshShade Decals created {count} actors under {folder}. Review and save the level.")
    return count


if __name__ == "__main__":
    import_decals(Path(__file__).resolve().parent)
