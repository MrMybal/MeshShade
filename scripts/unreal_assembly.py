# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the packaged copy in Unreal Editor with Python and Editor Scripting Utilities.

Creates a Blueprint with instanced static meshes. No map changes or asset replacement.
Use an empty destination. Renderers using Interchange may need legacy FBX import enabled.
"""
import json
from pathlib import Path
import re
import unreal as u


def transform(p):
    x, y, z = p["location"]
    roll, pitch, yaw = p["rotation"]
    return u.Transform(location=u.Vector(100*x, -100*y, 100*z),
                       rotation=u.Rotator(roll=roll, pitch=-pitch, yaw=-yaw),
                       scale=u.Vector(*p["scale"]))


def build(package, destination):
    root = Path(package).resolve()
    data = json.loads((root / "assembly.json").read_bytes())
    if data["format"] != "MeshShade.Assembly.1" or data["unit"] != "m":
        raise ValueError("Unsupported assembly")
    if not re.fullmatch(r"/Game/(?:[A-Za-z0-9_]+/)*[A-Za-z0-9_]+", destination):
        raise ValueError("Choose a new folder under /Game")
    library = u.EditorAssetLibrary
    if library.does_directory_exist(destination):
        raise FileExistsError(destination)
    tools = u.AssetToolsHelpers.get_asset_tools()
    edit = u.MaterialEditingLibrary
    if hasattr(u, "load_module"):
        u.load_module("StaticMeshEditor")
    subsystem = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    if not subsystem:
        raise RuntimeError("Enable Static Mesh Editor")
    textures, instances, parents, models = {}, {}, {}, {}

    def local(name, ext):
        if not re.fullmatch(r"[A-Za-z0-9_]+", name):
            raise ValueError("Invalid asset name")
        src = (root / (name + ext)).resolve()
        if src.parent != root or not src.is_file():
            raise ValueError(str(src))
        return str(src)

    def import_one(name, src, factory, cls, options=None):
        task = u.AssetImportTask()
        task.automated = True
        task.destination_path = destination
        task.destination_name = name
        task.filename = src
        task.factory = factory
        if options:
            task.options = options
        tools.import_asset_tasks([task])
        result = [x for x in task.get_objects() if isinstance(x, cls)]
        if len(result) != 1:
            raise RuntimeError("Failed to import " + src)
        return result[0]

    for src in data["sources"]:
        name = src["name"]
        opts = u.FbxImportUI()
        opts.automated_import_should_detect_type = False
        opts.mesh_type_to_import = u.FBXImportType.FBXIT_STATIC_MESH
        opts.import_mesh, opts.import_as_skeletal = True, False
        opts.import_materials, opts.import_textures = False, False
        static = opts.static_mesh_import_data
        static.combine_meshes = True
        static.auto_generate_collision = False
        static.generate_lightmap_u_vs = False
        static.one_convex_hull_per_ucx = True
        static.vertex_color_import_option = u.VertexColorImportOption.REPLACE
        static.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
        mesh = import_one(name, local(name, ".fbx"), u.FbxFactory(), u.StaticMesh, opts)
        for level, lod in enumerate(src["lods"], 1):
            if subsystem.import_lod(mesh, level, local(lod["name"], ".fbx")) != level:
                raise RuntimeError("LOD import failed")
        models[src["id"]] = mesh
        library.save_loaded_asset(mesh, False)

    def image(spec, role):
        name = spec[role]
        if not re.fullmatch(r"T_[0-9a-f]{64}\.png", name):
            raise ValueError("Invalid texture filename")
        usage = "Color" if role in ("base_color", "emissive") else "ORM" if role == "orm" else (
            "DX" if spec["directx"] else "GL")
        key = (name, usage)
        if key not in textures:
            tex = import_one("T_" + usage + "_" + name[2:18], local(name[:-4], ".png"),
                             u.TextureFactory(), u.Texture2D)
            if role == "normal":
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_NORMALMAP)
                tex.set_editor_property("flip_green_channel", not spec["directx"])
            elif role == "orm":
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_MASKS)
            else:
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_DEFAULT)
            tex.set_editor_property("srgb", usage == "Color")
            library.save_loaded_asset(tex, False)
            textures[key] = tex
        return textures[key]

    def material(spec):
        key = json.dumps(spec, sort_keys=True)
        if key in instances:
            return instances[key]
        images = {k: image(spec, k) for k in ("base_color", "orm", "normal", "emissive") if k in spec}
        signature = tuple(images) + (spec["mr_only"],)
        if signature not in parents:
            parent = tools.create_asset("M_Surface_" + str(len(parents)), destination, u.Material, u.MaterialFactoryNew())
            props = u.MaterialProperty
            def node(cls, x, y):
                return edit.create_material_expression(parent, cls, x, y)

            def output(expr, channel, prop):
                if not edit.connect_material_property(expr, channel, prop):
                    raise RuntimeError("Material connection failed")

            samplers = {}
            for j, (role, tex) in enumerate(images.items()):
                sample = node(u.MaterialExpressionTextureSampleParameter2D, -900, j*300)
                sample.set_editor_property("parameter_name", role)
                sample.set_editor_property("texture", tex)
                sample.set_editor_property("sampler_type", dict(normal=u.MaterialSamplerType.SAMPLERTYPE_NORMAL,
                    orm=u.MaterialSamplerType.SAMPLERTYPE_MASKS).get(role, u.MaterialSamplerType.SAMPLERTYPE_COLOR))
                samplers[role] = sample
            for j, (param, role, channel, prop) in enumerate((
                    ("color", "base_color", "RGB", props.MP_BASE_COLOR),
                    ("roughness", "orm", "G", props.MP_ROUGHNESS),
                    ("metallic", "orm", "B", props.MP_METALLIC))):
                cls = u.MaterialExpressionVectorParameter if not j else u.MaterialExpressionScalarParameter
                value = node(cls, -580, 200*j)
                value.set_editor_property("parameter_name", param)
                value.set_editor_property("default_value", 1.0 if j else u.LinearColor(1, 1, 1, 1))
                if role in samplers:
                    mul = node(u.MaterialExpressionMultiply, -280, j*200)
                    if not (edit.connect_material_expressions(value, "", mul, "A") and
                            edit.connect_material_expressions(samplers[role], channel, mul, "B")):
                        raise RuntimeError("Texture multiplier connection failed")
                    value = mul
                output(value, "", prop)
            if "orm" in samplers and not spec["mr_only"]:
                output(samplers["orm"], "R", props.MP_AMBIENT_OCCLUSION)
            if "normal" in samplers:
                output(samplers["normal"], "RGB", props.MP_NORMAL)
            if "emissive" in samplers:
                output(samplers["emissive"], "RGB", props.MP_EMISSIVE_COLOR)
            usage = next(getattr(u.MaterialUsage, k) for k in dir(u.MaterialUsage)
                         if k.replace("_", "").endswith("INSTANCEDSTATICMESHES"))
            edit.set_material_usage(parent, usage)
            edit.recompile_material(parent)
            library.save_loaded_asset(parent, False)
            parents[signature] = parent
        mi = tools.create_asset("MI_Surface_" + str(len(instances)), destination,
                                u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi, parents[signature])
        edit.set_material_instance_vector_parameter_value(mi, "color", u.LinearColor(*spec["color"], 1))
        for param in ("roughness", "metallic"):
            edit.set_material_instance_scalar_parameter_value(mi, param, spec[param])
        for role, tex in images.items():
            edit.set_material_instance_texture_parameter_value(mi, role, tex)
        edit.update_material_instance(mi)
        library.save_loaded_asset(mi, False)
        instances[key] = mi
        return mi

    factory = u.BlueprintFactory()
    factory.set_editor_property("parent_class", u.Actor)
    bp = tools.create_asset("BP_Assembly", destination, u.Blueprint, factory)
    sub = u.get_engine_subsystem(u.SubobjectDataSubsystem)
    parent = sub.k2_gather_subobject_data_for_blueprint(bp)[0]
    api = u.SubobjectDataBlueprintFunctionLibrary
    component_type = (u.HierarchicalInstancedStaticMeshComponent if data["component"] == "HISM"
                      else u.InstancedStaticMeshComponent)
    for group in data["groups"]:
        mesh = models[group["source"]]
        handle, error = sub.add_new_subobject(params=u.AddNewSubobjectParams(
            parent_handle=parent, new_class=component_type, blueprint_context=bp))
        if not api.is_handle_valid(handle):
            raise RuntimeError(str(error))
        component = api.get_object_for_blueprint(api.get_data(handle), bp)
        component.set_static_mesh(mesh)
        for slot, spec in enumerate(group["materials"]):
            component.set_material(slot, material(spec))
        for placement in group["placements"]:
            component.add_instance(transform(placement))
        if component.get_instance_count() != len(group["placements"]):
            raise RuntimeError("Instance count mismatch")
    u.BlueprintEditorLibrary.compile_blueprint(bp)
    if not library.save_loaded_asset(bp, False):
        raise RuntimeError("Blueprint save failed")
    return bp


if __name__ == "__main__":
    build(Path(__file__).parent, "/Game/MeshShade/" + re.sub(r"[^A-Za-z0-9_]", "_", Path(__file__).parent.name))
