# SPDX-License-Identifier: GPL-3.0-or-later
"""Material and assembly interchange for the Blender worker. No Blender state here."""
import base64
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
from urllib.parse import unquote, urlsplit


CHANNELS = {"base_color": "baseColorTexture", "orm": "metallicRoughnessTexture",
            "normal": "normalTexture", "occlusion": "occlusionTexture", "emissive": "emissiveTexture"}
EXTENSIONS = {"KHR_materials_clearcoat", "KHR_materials_iridescence", "KHR_materials_emissive_strength",
              "KHR_materials_ior", "KHR_materials_specular", "KHR_materials_unlit",
              "KHR_materials_transmission", "KHR_materials_sheen", "KHR_materials_volume"}


def read_gltf(path):
    if path.suffix.lower() == ".gltf":
        return json.loads(path.read_bytes()), b""
    with path.open("rb") as stream:
        magic, version, size, length, kind = struct.unpack("<4sIII4s", stream.read(20))
        if (magic, version, kind) != (b"glTF", 2, b"JSON") or size != path.stat().st_size or length > size - 20:
            raise ValueError("Invalid GLB 2.0 header")
        doc = json.loads(stream.read(length))
        if stream.tell() == size:
            return doc, b""
        length, kind = struct.unpack("<I4s", stream.read(8))
        if kind != b"BIN\0" or length > size - stream.tell():
            raise ValueError("Invalid GLB buffer")
        return doc, stream.read(length)


def write_glb(path, doc, binary):
    header = json.dumps(doc, allow_nan=False, separators=(",", ":")).encode()
    header += b" " * (-len(header) % 4)
    padding = b"\0" * (-len(binary) % 4)
    size = 28 + len(header) + len(binary) + len(padding)
    if size >= 2**32:
        raise ValueError("GLB exceeds 4 GiB")
    with path.open("wb") as stream:
        stream.write(struct.pack("<4sIII4s", b"glTF", 2, size, len(header), b"JSON"))
        stream.write(header)
        stream.write(struct.pack("<I4s", len(binary) + len(padding), b"BIN\0"))
        stream.write(binary)
        stream.write(padding)


def local_bytes(root, uri):
    if uri.startswith("data:"):
        encoding, data = uri.split(",", 1)
        if not encoding.endswith(";base64"):
            raise ValueError("Expected base64 data URI")
        return base64.b64decode(data, validate=True)
    parsed = urlsplit(uri)
    relative = Path(unquote(parsed.path))
    if parsed.scheme or parsed.netloc or relative.anchor or ".." in relative.parts:
        raise ValueError("glTF dependencies must be local to the source directory")
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root):
        raise ValueError("External glTF path escapes the source directory")
    return path.read_bytes()


def image_type(data):
    if data.startswith(b"\x89PNG\r\n\x1a\n"):
        return ".png", "image/png"
    if data.startswith(b"\xff\xd8\xff"):
        return ".jpg", "image/jpeg"
    raise ValueError("Expected a PNG or JPEG texture")


def expose_morphs(doc):
    """Carry raw accessor values through Blender's vertex splits, including normal-only shapes.

    The temporary geometry uses custom point attributes. Blender shape keys alone
    recompute normals and clamp weights, losing authored corrective deltas.
    """
    for mesh in doc.get("meshes", []):
        count = len(mesh["primitives"][0].get("targets", []))
        if not count:
            continue
        extras = mesh.setdefault("extras", {})
        names = extras.pop("targetNames", [f"Target_{i}" for i in range(count)])
        weights = mesh.pop("weights", [0.0] * count)
        if len(names) != count or len(weights) != count:
            raise ValueError("Inconsistent morph names or weights")
        categories = extras.pop("MeshShadeCategories", ["AnatomicalSlider"] * count)
        if len(categories) != count:
            raise ValueError("Inconsistent morph categories")
        extras["MeshShadeMorphs"] = json.dumps([names, weights, categories])
        for prim in mesh["primitives"]:
            targets = prim.pop("targets", [])
            if len(targets) != count:
                raise ValueError("Inconsistent morph count between primitives")
            for i, target in enumerate(targets):
                for channel in ("POSITION", "NORMAL"):
                    if channel in target:
                        prim["attributes"][f"_MS_{channel}_{i}"] = target[channel]
    for node in doc.get("nodes", []):
        if "weights" in node:
            node.setdefault("extras", {})["MeshShadeWeights"] = json.dumps(node.pop("weights"))
    # MeshShade stores current weights. Leave transform and skeletal tracks intact.
    for clip in doc.get("animations", []):
        clip["channels"] = [c for c in clip["channels"] if c["target"].get("path") != "weights"]
    if "animations" in doc:
        doc["animations"] = [c for c in doc["animations"] if c["channels"]]
        if not doc["animations"]:
            del doc["animations"]


def attach_morphs(doc, binary, slots):
    """Map sparse rest indices to each exported primitive via a temporary scalar attribute."""
    def view(data):
        binary.extend(b"\0" * (-len(binary) % 4))
        doc["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
        binary.extend(data)
        return len(doc["bufferViews"]) - 1

    def accessor(count, rows, position):
        item = {"type": "VEC3", "componentType": 5126, "count": count}
        if position:
            values = [v for _, v in rows]
            if len(values) < count:
                values.append((0, 0, 0))
            item.update(min=list(map(min, zip(*values))), max=list(map(max, zip(*values))))
        if rows:
            indices = view(b"".join(struct.pack("<I", i) for i, _ in rows))
            values = view(b"".join(struct.pack("<3f", *v) for _, v in rows))
            item["sparse"] = {"count": len(rows), "indices": {"bufferView": indices, "componentType": 5125},
                              "values": {"bufferView": values}}
        doc["accessors"].append(item)
        return len(doc["accessors"]) - 1

    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            if "material" not in prim:
                continue
            targets = slots.get(doc["materials"][prim["material"]]["name"])
            if not targets:
                continue
            mesh.setdefault("extras", {})["targetNames"] = [m["name"] for m in targets]
            mesh["extras"]["MeshShadeVertexOrder"] = True
            mesh["extras"]["MeshShadeCategories"] = [m["category"] for m in targets]
            mesh["weights"] = [m["weight"] for m in targets]
            mapping = doc["accessors"][prim["attributes"]["_MS_VERTEX"]]
            source = doc["bufferViews"][mapping["bufferView"]]
            if mapping["componentType"] != 5126 or mapping["type"] != "SCALAR":
                raise ValueError("Unexpected morph vertex mapping")
            count = mapping["count"]
            start = source.get("byteOffset", 0) + mapping.get("byteOffset", 0)
            reverse = {}
            for i in range(count):
                original, = struct.unpack_from("<f", binary, start + i * source.get("byteStride", 4))
                reverse.setdefault(int(original), []).append(i)
            prim["targets"] = []
            for morph in targets:
                target = {}
                for channel, field in (("POSITION", 1), ("NORMAL", 2)):
                    rows = []
                    for row in morph["deltas"]:
                        x, y, z = row[field]
                        if x or y or z:
                            rows.extend((i, (x, z, -y)) for i in reverse.get(row[0], ()))
                    if rows or channel == "POSITION":
                        target[channel] = accessor(count, sorted(rows), channel == "POSITION")
                prim["targets"].append(target)


def embedded_gltf(source, target):
    doc, binary = read_gltf(source)
    raw = binary[:doc["buffers"][0]["byteLength"]]
    doc["buffers"][0]["uri"] = "data:application/octet-stream;base64," + base64.b64encode(raw).decode("ascii")
    target.write_text(json.dumps(doc, allow_nan=False, separators=(",", ":")), encoding="utf-8")


def select_animation(doc, clip, warnings):
    clips = doc.get("animations", [])
    names = [item.get("name", f"Animation {i}") for i, item in enumerate(clips)]
    if clip is not None and clip not in names:
        raise ValueError(f"No clip named {clip}. Available: {', '.join(names) or 'none'}")
    if len(clips) > 1:
        chosen = names.index(clip) if clip is not None else 0
        doc["animations"] = [clips[chosen]]
        ignored = [name for i, name in enumerate(names) if i != chosen]
        warnings.add("Animation clips not imported (choose one with clip): " + ", ".join(ignored))


def prepare_import(source, folder, assets, clip=None, convert=None):
    """Use unique slot keys, even for unnamed or identically named materials.
    Blender handles geometry and animation. Preserve image bytes independently of
    its Principled shader graph, colour management and packed file lifetimes.

    clip selects one animation, the first by default. convert turns the bytes of
    another image format into PNG.
    """
    doc, binary = read_gltf(source)
    warnings = set()
    select_animation(doc, clip, warnings)
    expose_morphs(doc)
    root = source.resolve().parent
    buffers = []
    for i, buf in enumerate(doc.get("buffers", [])):
        if "uri" in buf:
            data = local_bytes(root, buf["uri"])
            buf["uri"] = f"buffer-{i}.bin"
            (folder / buf["uri"]).write_bytes(data)
        else:
            data = binary
        if len(data) < buf["byteLength"]:
            raise ValueError("Truncated glTF buffer")
        buffers.append(data)
    images, entries = {}, {}

    def store_image(i):
        if i not in images:
            image = doc["images"][i]
            if "uri" in image:
                data = local_bytes(root, image["uri"])
            else:
                view = doc["bufferViews"][image["bufferView"]]
                start, size = view.get("byteOffset", 0), view["byteLength"]
                data = buffers[view["buffer"]][start:start + size]
                if start < 0 or len(data) != size:
                    raise ValueError("Truncated glTF image")
            try:
                image_type(data)
            except ValueError:
                if convert is None:
                    raise
                data = convert(data)
            path = assets / (hashlib.sha256(data).hexdigest() + image_type(data)[0])
            if not path.exists():
                with tempfile.NamedTemporaryFile(dir=assets, delete=False) as tmp:
                    tmp.write(data)
                os.replace(tmp.name, path)
            images[i] = str(path)
        return images[i]

    for i, mat in enumerate(doc.get("materials", [])):
        label = f"{source.name} / slot {i} ({mat.get('name', 'unnamed')})"
        key = f"MSlot_{i:08d}"
        relief = take_relief(mat)
        pbr = mat.get("pbrMetallicRoughness", {})
        rgba = pbr.get("baseColorFactor", [1] * 4)
        meta = {k: mat[k] for k in ("alphaMode", "alphaCutoff", "doubleSided", "emissiveFactor", "extras") if k in mat}
        meta["alpha"] = rgba[3]
        meta["bindings"] = {}
        maps = {}
        for ext, params in mat.get("extensions", {}).items():
            if ext not in EXTENSIONS:
                warnings.add(f"{label}: unsupported extension {ext}")
                continue
            preserved = {}
            for field, value in params.items():
                if field.endswith("Texture"):
                    warnings.add(f"{label}: unsupported {ext}.{field}")
                else:
                    preserved[field] = value
            meta.setdefault("extensions", {})[ext] = preserved
        for channel, field in CHANNELS.items():
            ref = (pbr if channel in ("base_color", "orm") else mat).get(field)
            if ref is None:
                continue
            transform = ref.get("extensions", {}).get("KHR_texture_transform")
            uv = (transform or {}).get("texCoord", ref.get("texCoord", 0))
            if uv > 3:
                warnings.add(f"{label} / {field}: skipped, it needs UV{uv} and only UV0 to UV3 are supported")
                continue
            texture = doc["textures"][ref["index"]]
            image = texture.get("source", texture.get("extensions", {}).get("EXT_texture_webp", {}).get("source"))
            if image is None:
                warnings.add(f"{label} / {field}: skipped, its image format is not supported")
                continue
            try:
                maps[channel] = store_image(image)
            except (OSError, ValueError, RuntimeError, KeyError, IndexError) as error:
                warnings.add(f"{label} / {field}: skipped, its image cannot be read ({error})")
                continue
            info = {k: ref[k] for k in ("texCoord", "scale", "strength") if k in ref}
            if transform is not None:
                info["extensions"] = {"KHR_texture_transform": transform}
                warnings.add(f"{label} / {field}: texture transform preserved for GLB exchange only")
            if uv:
                warnings.add(f"{label} / {field}: UV{uv} preserved for exchange, viewport samples UV0")
            if "sampler" in texture:
                info["sampler"] = doc["samplers"][texture["sampler"]]
            meta["bindings"][channel] = info
        parallax = None
        if relief is not None:
            try:
                maps["height"] = store_image(doc["textures"][relief["texture"]]["source"])
                parallax = {k: relief[k] for k in ("depth", "min_steps", "max_steps") if k in relief}
            except (OSError, ValueError, RuntimeError, KeyError, IndexError, TypeError) as error:
                warnings.add(f"{label}: its height map cannot be read ({error})")
        if "occlusion" in maps:
            maps["occlusion_strength"] = mat["occlusionTexture"].get("strength", 1)
        elif "orm" in maps:
            maps["mr_only"] = True
        if "normal" in maps:
            maps["directx_normal"] = False
        entry = {"name": mat.get("name", f"Material {i}"), "color": rgba[:3],
                 "metallic": pbr.get("metallicFactor", 1), "roughness": pbr.get("roughnessFactor", 1),
                 "gltf": meta}
        if maps:
            entry["textures"] = maps
        if parallax:
            entry["parallax"] = parallax
        entries[key] = entry
        doc["materials"][i] = {"name": key}
    for key in ("images", "textures", "samplers"):
        doc.pop(key, None)
    for key in ("extensionsUsed", "extensionsRequired"):
        if key in doc:
            doc[key] = [name for name in doc[key] if name not in ("EXT_texture_webp", "KHR_texture_basisu")]
    if binary:
        target = folder / "geometry.glb"
        write_glb(target, doc, binary)
    else:
        target = folder / "geometry.gltf"
        target.write_text(json.dumps(doc), encoding="utf-8")
    return target, entries, {"images": len(set(images.values())), "warnings": sorted(warnings),
                             "bindings": sum(len(e["gltf"]["bindings"]) for e in entries.values())}


def take_relief(material):
    """Remove and return the MeshShade parallax record of a glTF material. Its texture index is only valid in that file."""
    extras = material.get("extras")
    own = extras.get("MeshShade") if isinstance(extras, dict) else None
    relief = own.get("relief") if isinstance(own, dict) else None
    if not isinstance(relief, dict):
        return None
    own = {k: v for k, v in own.items() if k != "relief"}
    extras = {k: v for k, v in extras.items() if k != "MeshShade"}
    if own:
        extras["MeshShade"] = own
    if extras:
        material["extras"] = extras
    else:
        material.pop("extras")
    return relief


def finish_glb(path, materials, morphs=None):
    """Rebuild bindings for the actual exported slot order, after mesh edits."""
    doc, raw = read_gltf(path)
    buf = doc["buffers"][0]
    binary = bytearray(raw[:buf["byteLength"]])
    del raw
    if morphs:
        attach_morphs(doc, binary, morphs)
    images, files, samplers, textures = {}, {}, {}, {}
    used = set(doc.get("extensionsUsed", []))
    conversions = bindings = 0
    reliefs = set()

    def texture(file, sampler):
        if file not in files:
            data = Path(file).read_bytes()
            digest = hashlib.sha256(data).digest()
            if digest not in images:
                binary.extend(b"\0" * (-len(binary) % 4))
                views = doc.setdefault("bufferViews", [])
                views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
                binary.extend(data)
                table = doc.setdefault("images", [])
                images[digest] = len(table)
                table.append({"bufferView": len(views) - 1, "mimeType": image_type(data)[1]})
            files[file] = images[digest]
        item = {"source": files[file]}
        if sampler is not None:
            code = json.dumps(sampler, sort_keys=True)
            if code not in samplers:
                table = doc.setdefault("samplers", [])
                samplers[code] = len(table)
                table.append(sampler)
            item["sampler"] = samplers[code]
        key = (item["source"], item.get("sampler"))
        if key not in textures:
            table = doc.setdefault("textures", [])
            textures[key] = len(table)
            table.append(item)
        return textures[key]

    for index, old in enumerate(doc.get("materials", [])):
        source = materials[old["name"]]
        meta = source.get("gltf", {})
        maps = dict(source.get("maps", {}))
        mat = {k: meta[k] for k in ("alphaMode", "alphaCutoff", "doubleSided", "emissiveFactor",
                                     "extensions", "extras") if k in meta}
        mat["name"] = source.get("name") or f"Material {index}"
        baked = source.get("flattened", False)
        pbr = mat["pbrMetallicRoughness"] = {
            "baseColorFactor": [*([1, 1, 1] if baked else source["color"]), meta.get("alpha", 1)],
            "roughnessFactor": 1 if baked else source["roughness"],
            "metallicFactor": 1 if baked else source["metallic"]}
        if "decal_opacity" in source:
            mat.update(alphaMode="BLEND", doubleSided=True)
            pbr["baseColorFactor"][3] *= source["decal_opacity"]
        if "orm" in maps and not maps.get("mr_only"):
            maps.setdefault("occlusion", maps["orm"])
        # An emissive map is black without a factor. Keep the factor of an imported binding only.
        if "emissive" in maps and (baked or ("emissive" not in meta.get("bindings", {}) and
                                             not any(mat.get("emissiveFactor", ())))):
            mat["emissiveFactor"] = [1, 1, 1]
            strength = source.get("emissive_strength", 1)
            if strength != 1:
                mat.setdefault("extensions", {})["KHR_materials_emissive_strength"] = {"emissiveStrength": strength}
        if maps.get("directx_normal") and "normal" in maps:
            raise ValueError("Unconverted DirectX normal")
        conversions += int(source.get("normal_converted", False))
        used.update(mat.get("extensions", {}))
        for channel, field in CHANNELS.items():
            if channel not in maps:
                continue
            info = {} if baked else dict(meta.get("bindings", {}).get(channel, {}))
            info["index"] = texture(maps[channel], info.pop("sampler", None))
            used.update(info.get("extensions", {}))
            (pbr if channel in ("base_color", "orm") else mat)[field] = info
            bindings += 1
        relief = source.get("parallax")
        if relief and "height" in maps and isinstance(mat.get("extras", {}), dict):
            # glTF has no parallax. The height map and its settings travel in extras.
            extras = dict(mat.get("extras", {}))
            extras["MeshShade"] = {**extras.get("MeshShade", {}), "relief": {**relief, "texture": texture(maps["height"], None)}}
            mat["extras"] = extras
            if relief.get("depth", 0) > 0:
                reliefs.add(mat["name"])
        doc["materials"][index] = mat
    if used:
        doc["extensionsUsed"] = sorted(used)
    buf["byteLength"] = len(binary)
    primitives = [p for mesh in doc["meshes"] for p in mesh["primitives"]]
    warnings = set()
    if reliefs:
        warnings.add("glTF has no parallax. The height map and its settings are in extras.MeshShade.relief, "
                     "read by MeshShade and shaderixel.exchange only: " + ", ".join(sorted(reliefs)))
    for prim in primitives:
        if "material" not in prim:
            continue
        surface = doc["materials"][prim["material"]]
        for field in CHANNELS.values():
            ref = surface.get(field, surface["pbrMetallicRoughness"].get(field))
            if ref is not None:
                transform = ref.get("extensions", {}).get("KHR_texture_transform", {})
                uv = transform.get("texCoord", ref.get("texCoord", 0))
                if f"TEXCOORD_{uv}" not in prim["attributes"]:
                    warnings.add(f"{surface['name']} has no UV{uv} for {field}")
        if "normalTexture" in surface and "TANGENT" not in prim["attributes"]:
            warnings.add(f"{surface['name']} has no tangents")
    write_glb(path, doc, binary)
    return {"images": len(images), "bindings": bindings, "directx_conversions": conversions,
            "tangent_primitives": sum("TANGENT" in p["attributes"] for p in primitives),
            "warnings": sorted(warnings)}
