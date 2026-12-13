# SPDX-License-Identifier: GPL-3.0-or-later
"""Run in Unreal Editor with MESHSHADE_INSTANCES set to the exported manifest.

Requires an existing opaque Default Lit parent and imported linear mask / normal
textures in its sibling Textures directory or MESHSHADE_TEXTURES. Creates assets
only in /Game/MeshShade/<manifest>, leaving the parent and meshes untouched.
"""
import hashlib
import json
import time
import os
from pathlib import Path
import re

import unreal as ue


def asset(path, expected):
    value = ue.EditorAssetLibrary.load_asset(path)
    if not isinstance(value, expected):
        raise ValueError(f"Missing or incompatible asset {path}")
    return value


def sync(source, live=False):
    data = json.loads(source.read_text(encoding="utf-8"))
    if live and not data.get("live"):
        raise ValueError("Choose Link Unreal in MeshShade to write a live manifest")
    if data["format"] != "MeshShade.Coatings.1":
        raise ValueError("Expected a MeshShade coating manifest")
    folder = "/Game/MeshShade/" + re.sub(r"[^a-zA-Z0-9_]", "_", source.stem)
    library = ue.EditorAssetLibrary
    edit = ue.MaterialEditingLibrary
    tools = ue.AssetToolsHelpers.get_asset_tools()
    ready = []
    parents = {}
    seen = set()
    for index, spec in enumerate(data["instances"]):
        parent = asset(spec["parent"], ue.Material)
        if (parent.get_editor_property("blend_mode") != ue.BlendMode.BLEND_OPAQUE or
                parent.get_editor_property("shading_model") != ue.MaterialShadingModel.MSM_DEFAULT_LIT):
            raise ValueError(f"Expected an opaque Default Lit parent for instance {index}")
        if parent not in parents:
            parents[parent] = ({str(k) for k in edit.get_scalar_parameter_names(parent)},
                               {str(k) for k in edit.get_vector_parameter_names(parent)})
        scalars, vectors = parents[parent]
        params = dict(spec["parameters"])
        if "VertexWear" not in scalars and not params.get("VertexWear", 0):
            params.pop("VertexWear", None)
        for key, value in params.items():
            if key not in (vectors if isinstance(value, list) else scalars):
                raise ValueError(f"{spec['parent']} is missing {key}. Use a compatible Shaderixel coating parent.")
        root = os.environ.get("MESHSHADE_TEXTURES", spec["parent"].rsplit("/", 2)[0] + "/Textures")
        textures = {}
        for key, ref in spec["textures"].items():
            stem = Path(data["textures"][ref].replace("\\", "/")).stem
            texture = asset(root.rstrip("/") + "/" + stem, ue.Texture2D)
            normal = texture.get_editor_property("compression_settings") == ue.TextureCompressionSettings.TC_NORMALMAP
            if texture.get_editor_property("srgb") or normal != (key == "DetailNormal"):
                raise ValueError(f"Check sRGB and normal map compression for {stem}")
            textures[key] = texture
        binding = spec.get("binding")
        if binding is not None and not re.fullmatch(r"[0-9]{1,16}_[0-9]{1,10}", binding):
            raise ValueError("Invalid live slot identity")
        name = f"MI_MeshShade_{binding}" if binding else f"MI_MeshShade_{index:03d}"
        if name in seen:
            raise ValueError("Duplicate instance name")
        seen.add(name)
        path = folder + "/" + name
        mi = None
        if library.does_asset_exist(path):
            mi = asset(path, ue.MaterialInstanceConstant)
            if (mi.get_editor_property("parent") != parent or
                    str(library.get_metadata_tag(mi, "MeshShadeSource")) != source.name):
                raise ValueError(f"Unrelated existing material at {path}. Choose a new manifest name.")
        payload = [params, {k: v.get_path_name() for k, v in textures.items()}]
        fingerprint = hashlib.sha256(json.dumps(payload, sort_keys=True).encode()).hexdigest()
        ready.append((name, mi, parent, textures, params, fingerprint))

    changed = 0
    for name, mi, parent, textures, params, fingerprint in ready:
        if live and mi and str(library.get_metadata_tag(mi, "MeshShadeValues")) == fingerprint:
            continue
        if mi is None:
            mi = tools.create_asset(name, folder, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
            if not mi:
                raise RuntimeError(f"Cannot create {name}")
            edit.set_material_instance_parent(mi, parent)
            library.set_metadata_tag(mi, "MeshShadeSource", source.name)
        for key, value in textures.items():
            edit.set_material_instance_texture_parameter_value(mi, key, value)
        for key, value in params.items():
            if isinstance(value, list):
                edit.set_material_instance_vector_parameter_value(mi, key, ue.LinearColor(*value, 1))
            else:
                edit.set_material_instance_scalar_parameter_value(mi, key, float(value))
        edit.update_material_instance(mi)
        for key, texture in textures.items():
            if edit.get_material_instance_texture_parameter_value(mi, key) != texture:
                raise ValueError(f"Check texture parameter {key} on {name}")
        for key, value in params.items():
            if isinstance(value, list):
                rgb = edit.get_material_instance_vector_parameter_value(mi, key)
                error = max(abs(a - b) for a, b in zip(value, (rgb.r, rgb.g, rgb.b)))
            else:
                error = abs(edit.get_material_instance_scalar_parameter_value(mi, key) - value)
            if error > 1e-5:
                raise ValueError(f"Check parameter {key} on {name}")
        library.set_metadata_tag(mi, "MeshShadeValues", fingerprint)
        changed += 1
        if not library.save_loaded_asset(mi, only_if_is_dirty=False):
            library.remove_metadata_tag(mi, "MeshShadeValues")
            raise RuntimeError(f"Cannot save {name}")
    if live:
        ue.log(f"MeshShade Live updated {changed} of {len(ready)} instances")
        return
    for slot in data["slots"]:
        instance = ready[slot["instance"]][0]
        ue.log(f"{slot['object']} #{slot['id']} slot {slot['slot']} {slot['name']} -> {folder}/{instance}")
    ue.log(f"MeshShade verified {len(ready)} opaque instances and {len(data['slots'])} slot bindings")


def start_watch(source):
    """Run on the editor thread. Ignore half-written files and retry transient failures."""
    if hasattr(ue, "_meshshade_tick"):
        ue.unregister_slate_post_tick_callback(ue._meshshade_tick)
    source = Path(source).resolve()
    source.parent.mkdir(parents=True, exist_ok=True)
    last = pending = None
    next_tick = 0.0
    failure = ""

    def tick(_delta):
        nonlocal last, pending, next_tick, failure
        now = time.monotonic()
        if now < next_tick:
            return
        next_tick = now + .25
        try:
            if not source.is_file():
                pending = last = None
                return
            stat = source.stat()
            current = stat.st_mtime_ns, stat.st_size
            if current == last:
                return
            if current != pending:
                pending = current
                return
            if ue.AssetRegistryHelpers.get_asset_registry().is_loading_assets():
                return
            sync(source, live=True)
            last, failure = current, ""
        except Exception as exc:
            if str(exc) != failure:
                ue.log_warning(f"MeshShade Live waiting for a valid update: {exc}")
                failure = str(exc)
            next_tick = now + 2.0

    ue._meshshade_tick = ue.register_slate_post_tick_callback(tick)
    ue.log(f"MeshShade Live watching {source}")


if __name__ == "__main__":
    sync(Path(os.environ["MESHSHADE_INSTANCES"]).resolve())
