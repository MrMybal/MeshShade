# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the packaged copy in Unreal Editor with Python and Editor Scripting Utilities.

Creates a Blueprint with instanced static meshes. No map changes or asset replacement.
Use an empty destination. Renderers using Interchange may need legacy FBX import enabled.
"""
import json
from pathlib import Path
import re
import unreal as u


# Same trace as shaders/parallax.slang. White is the surface, black is Depth UV units below it.
# V points down here and up in MeshShade, and so does the bitangent: the offset keeps its sign.
RELIEF = """
if (Depth <= 0 || EyeTS.z <= 0) return UV0;
int steps = clamp((int)ceil(lerp(MaxSteps, MinSteps, saturate(EyeTS.z))), 1, 128);
float2 stepUV = EyeTS.xy * (Depth / (steps * max(0.12, EyeTS.z)));
float2 uv = UV0;
float gap = 1 - Texture2DSampleGrad(Height, HeightSampler, uv, DX, DY).r;
[loop] for (int i = 1; i <= steps && gap > 0; ++i) {
    float2 next = uv - stepUV;
    float below = 1 - Texture2DSampleGrad(Height, HeightSampler, next, DX, DY).r - (float)i / steps;
    if (below <= 0) return lerp(uv, next, saturate(gap / max(gap - below, 1e-6)));
    uv = next;
    gap = below;
}
return uv;
"""


def transform(p):
    x, y, z = p["location"]
    roll, pitch, yaw = p["rotation"]
    return u.Transform(location=u.Vector(100*x, -100*y, 100*z),
                       rotation=u.Rotator(roll=roll, pitch=-pitch, yaw=-yaw),
                       scale=u.Vector(*p["scale"]))


def build(package, destination, *, separate=False):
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
            "Height" if role == "height" else "DX" if spec["directx"] else "GL")
        key = (name, usage)
        if key not in textures:
            tex = import_one("T_" + usage + "_" + name[2:18], local(name[:-4], ".png"),
                             u.TextureFactory(), u.Texture2D)
            if role == "normal":
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_NORMALMAP)
                tex.set_editor_property("flip_green_channel", not spec["directx"])
            elif role == "orm":
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_MASKS)
            elif role == "height":
                # Uncompressed: block compression would turn smooth slopes into steps.
                tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_GRAYSCALE)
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
        # Zero depth means disabled: no relief graph and no height texture.
        relief = spec.get("parallax", {}) if "height" in spec else {}
        images = {k: image(spec, k) for k in ("base_color", "orm", "normal", "emissive", "height")
                  if k in spec and (k != "height" or relief.get("depth", 0) > 0)}
        signature = tuple(images) + (spec["mr_only"],)
        if signature not in parents:
            parent = tools.create_asset("M_Surface_" + str(len(parents)), destination, u.Material, u.MaterialFactoryNew())
            props = u.MaterialProperty
            def node(cls, x, y):
                return edit.create_material_expression(parent, cls, x, y)

            def output(expr, channel, prop):
                if not edit.connect_material_property(expr, channel, prop):
                    raise RuntimeError("Material connection failed")

            def wire(source, target, pin, channel=""):
                if not edit.connect_material_expressions(source, channel, target, pin):
                    raise RuntimeError("Material connection failed: " + pin)

            offset = []
            if "height" in images:
                coord = node(u.MaterialExpressionTextureCoordinate, -2000, -200)
                eye = node(u.MaterialExpressionTransform, -1700, 200)
                eye.set_editor_property("transform_source_type",
                                        u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
                eye.set_editor_property("transform_type", u.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
                wire(node(u.MaterialExpressionCameraVectorWS, -2000, 200), eye, "")
                height = node(u.MaterialExpressionTextureObjectParameter, -1700, 400)
                height.set_editor_property("parameter_name", "height")
                height.set_editor_property("texture", images["height"])
                height.set_editor_property("sampler_type", u.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
                # Taken before the offset, whose own derivatives jump at every relief edge.
                gradients = [node(cls, -1700, y) for cls, y in ((u.MaterialExpressionDDX, -100),
                                                                (u.MaterialExpressionDDY, 50))]
                for gradient in gradients:
                    wire(coord, gradient, "")
                inputs = dict(UV0=coord, EyeTS=eye, Height=height, DX=gradients[0], DY=gradients[1])
                for j, (pin, param) in enumerate((("Depth", "depth"), ("MinSteps", "min_steps"), ("MaxSteps", "max_steps"))):
                    inputs[pin] = node(u.MaterialExpressionScalarParameter, -1700, 700 + 120*j)
                    inputs[pin].set_editor_property("parameter_name", "parallax_" + param)
                    inputs[pin].set_editor_property("default_value", float(relief[param]))
                pins = []
                for pin in inputs:
                    pins.append(u.CustomInput())
                    pins[-1].set_editor_property("input_name", pin)
                trace = node(u.MaterialExpressionCustom, -1300, 200)
                trace.set_editor_property("description", "Parallax occlusion")
                trace.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT2)
                trace.set_editor_property("inputs", pins)
                trace.set_editor_property("code", RELIEF)
                for pin, source in inputs.items():
                    wire(source, trace, pin)
                offset = [trace, *gradients]
            samplers = {}
            for j, (role, tex) in enumerate(images.items()):
                if role == "height":
                    continue
                sample = node(u.MaterialExpressionTextureSampleParameter2D, -900, j*300)
                sample.set_editor_property("parameter_name", role)
                sample.set_editor_property("texture", tex)
                sample.set_editor_property("sampler_type", dict(normal=u.MaterialSamplerType.SAMPLERTYPE_NORMAL,
                    orm=u.MaterialSamplerType.SAMPLERTYPE_MASKS).get(role, u.MaterialSamplerType.SAMPLERTYPE_COLOR))
                if offset:
                    sample.set_editor_property("mip_value_mode", u.TextureMipValueMode.TMVM_DERIVATIVE)
                    pins = [str(pin) for pin in edit.get_material_expression_input_names(sample)]
                    if len(pins) < 3:
                        raise RuntimeError("Texture sample without derivative pins")
                    for source, pin in zip(offset, pins):
                        wire(source, sample, pin)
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
        if "height" in images:
            for param in ("depth", "min_steps", "max_steps"):
                edit.set_material_instance_scalar_parameter_value(mi, "parallax_" + param, relief[param])
        for role, tex in images.items():
            edit.set_material_instance_texture_parameter_value(mi, role, tex)
        edit.update_material_instance(mi)
        library.save_loaded_asset(mi, False)
        instances[key] = mi
        return mi

    # A test level or mechanical assembly may need individually movable actors.
    # Keep the same import and PBR path as the instanced blueprint in this case.
    if separate:
        return [(models[g["source"]], [material(m) for m in g["materials"]], g["placements"])
                for g in data["groups"]]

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
