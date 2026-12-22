# SPDX-License-Identifier: GPL-3.0-or-later
"""Principled materials and their textures, between Blender and MeshShade."""

import hashlib
import os
from pathlib import Path
import re
import tempfile

import bpy
import numpy as np

from meshshade_exchange import image_type

CHANNELS = ("Red", "Green", "Blue")
SUFFIXES = {"base_color": "BaseColor", "normal": "Normal", "emissive": "Emissive", "orm": "ORM"}


def unit_range(values):
    return tuple(max(0., min(1., float(v))) for v in values)


def store_bytes(data, extension, folder):
    """Name the file after its content, as the project format expects."""
    path = Path(folder) / (hashlib.sha256(data).hexdigest() + extension)
    if not path.exists():
        with tempfile.NamedTemporaryFile(dir=folder, delete=False) as file:
            file.write(data)
        os.replace(file.name, path)
    return str(path)


def png_bytes(image):
    """Encode an image of any format that Blender reads. The source stays untouched."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "image.png"
        copy = image.copy()
        try:
            copy.pixels[0]  # Decode before changing the path.
            copy.file_format = "PNG"
            copy.filepath_raw = str(path)
            copy.save()
            return path.read_bytes()
        finally:
            bpy.data.images.remove(copy)


def pixels(image):
    values = np.empty(len(image.pixels), dtype=np.float32)
    image.pixels.foreach_get(values)
    return values.reshape(image.size[1], image.size[0], image.channels)


def write_png(path, values):
    """Write linear data (rows from the bottom, like Blender) without colour management."""
    height, width = values.shape[:2]
    image = bpy.data.images.new("MeshShade map", width, height, alpha=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        rgba = np.ones((height, width, 4), dtype=np.float32)
        rgba[..., :3] = values
        image.pixels.foreach_set(rgba.ravel())
        image.file_format = "PNG"
        image.filepath_raw = str(path)
        image.save()
    finally:
        bpy.data.images.remove(image)


def decode_png(data):
    """Convert encoded bytes of another format, such as WebP, to PNG."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "image"
        path.write_bytes(data)
        image = bpy.data.images.load(str(path))
        try:
            return png_bytes(image)
        finally:
            bpy.data.images.remove(image)


class MaterialReader:
    def __init__(self, folder, warn):
        self.folder, self.warn = folder, warn
        self.images, self.materials = {}, {}

    def store(self, image):
        if image.name_full not in self.images:
            try:
                self.images[image.name_full] = self.encode(image)
            except (OSError, RuntimeError, IndexError, ValueError) as error:
                self.warn(f"Texture {image.name} could not be read: {error}")
                self.images[image.name_full] = None
        return self.images[image.name_full]

    def encode(self, image):
        if image.source not in ("FILE", "GENERATED"):
            raise ValueError(f"{image.source.lower()} images are not supported")
        if image.source == "FILE" and not image.is_dirty:
            if image.packed_file:
                data = image.packed_file.data
            else:
                data = Path(bpy.path.abspath(image.filepath, library=image.library)).read_bytes()
            try:
                return store_bytes(data, image_type(data)[0], self.folder)
            except ValueError:
                pass
        return store_bytes(png_bytes(image), ".png", self.folder)

    def trace(self, socket, label):
        """Follow a socket to (image, channel, factor). A constant has no image."""
        factor = np.ones(4)
        channel = None
        for _ in range(64):
            if not socket.is_linked:
                value = getattr(socket, "default_value", 1.)
                value = np.array([*value, 1.][:4] if hasattr(value, "__len__") else [value] * 4, dtype=float)
                return None, None, factor * value
            link = socket.links[0]
            node, output = link.from_node, link.from_socket
            if node.type == "TEX_IMAGE":
                if node.image is None:
                    return None, None, factor * (0, 0, 0, 1)
                if node.inputs["Vector"].is_linked and self.moved(node.inputs["Vector"]):
                    self.warn(f"{label}: the texture mapping is ignored, UV0 is used")
                return node.image, "Alpha" if output.name == "Alpha" else channel, factor
            if node.type in ("RGB", "VALUE"):
                value = output.default_value
                return None, None, factor * np.array(value if hasattr(value, "__len__") else [value] * 4, dtype=float)
            if node.type == "REROUTE":
                socket = node.inputs[0]
                continue
            if node.type in ("SEPARATE_COLOR", "SEPRGB"):
                channel = {"R": "Red", "G": "Green", "B": "Blue"}.get(output.name, output.name)
                socket = node.inputs[0]
                continue
            if node.type == "NORMAL_MAP":
                socket = node.inputs["Color"]
                continue
            multiply = (node.type == "MATH" and node.operation == "MULTIPLY" or
                        node.type in ("MIX", "MIX_RGB") and node.blend_type == "MULTIPLY")
            colors = [s for s in node.inputs if s.enabled and s.name not in ("Factor", "Fac", "Clamp Factor")]
            linked = [s for s in colors if s.is_linked]
            constants = [s for s in colors if not s.is_linked]
            strength = next((s for s in node.inputs if s.enabled and s.name in ("Factor", "Fac")), None)
            if (multiply and len(linked) == 1 and len(constants) >= 1 and
                    (strength is None or not strength.is_linked and strength.default_value == 1)):
                value = constants[0].default_value
                factor = factor * np.array(value if hasattr(value, "__len__") else [value] * 4, dtype=float)
                socket = linked[0]
                continue
            linked = [s for s in node.inputs if s.is_linked]
            if not linked:
                self.warn(f"{label}: the procedural node {node.name} is not supported")
                return None, None, None
            self.warn(f"{label}: the node {node.name} is ignored")
            socket = linked[0]
        return None, None, None

    @staticmethod
    def moved(socket):
        node = socket.links[0].from_node
        if node.type != "MAPPING":
            return node.type not in ("UVMAP", "TEX_COORD", "REROUTE")
        values = [tuple(node.inputs[name].default_value) for name in ("Location", "Rotation", "Scale")]
        return values != [(0, 0, 0), (0, 0, 0), (1, 1, 1)]

    @staticmethod
    def principled(material):
        output = material.node_tree.get_output_node("ALL") if material.node_tree else None
        socket = output.inputs["Surface"] if output else None
        while socket is not None and socket.is_linked and socket.links[0].from_node.type == "REROUTE":
            socket = socket.links[0].from_node.inputs[0]
        if socket is not None and socket.is_linked and socket.links[0].from_node.type == "BSDF_PRINCIPLED":
            return socket.links[0].from_node
        return None

    def read(self, material):
        if material is None:
            return {"color": (.8, .8, .8), "roughness": .5, "metallic": 0}
        if material.name_full not in self.materials:
            self.materials[material.name_full] = self.convert(material)
        return self.materials[material.name_full]

    def convert(self, material):
        result = {"name": material.name, "color": unit_range(material.diffuse_color[:3]),
                  "roughness": unit_range([material.roughness])[0], "metallic": unit_range([material.metallic])[0]}
        if not material.node_tree or not material.use_nodes:
            return result
        shader = self.principled(material)
        if shader is None:
            self.warn(f"Material {material.name}: only the Principled BSDF is supported, the viewport colour is used")
            return result
        maps, meta, bindings = {}, {}, {}

        def follow(name):
            return self.trace(shader.inputs[name], f"Material {material.name}, {name}")

        image, _, factor = follow("Base Color")
        if factor is not None:
            result["color"] = unit_range(factor[:3])
        if image and (path := self.store(image)):
            maps["base_color"] = path
        elif image:
            result["color"] = (.8, .8, .8)
        self.read_orm(material, follow, maps, result)

        normal = shader.inputs["Normal"]
        if normal.is_linked:
            node = normal.links[0].from_node
            if node.type == "NORMAL_MAP" and node.space == "TANGENT":
                color = node.inputs["Color"]
                source = color.links[0].from_node if color.is_linked else None
                directx = source is not None and source.type == "COMBINE_COLOR" and self.flips_green(source)
                image = self.trace(source.inputs["Red"] if directx else color, f"Material {material.name}, Normal")[0]
                if image and (path := self.store(image)):
                    maps.update(normal=path, directx_normal=directx)
                    if not node.inputs["Strength"].is_linked and abs(node.inputs["Strength"].default_value - 1) > 1e-6:
                        bindings["normal"] = {"scale": node.inputs["Strength"].default_value}
            else:
                self.warn(f"Material {material.name}: {node.name} is not a tangent space normal map, it is ignored")

        strength = shader.inputs["Emission Strength"]
        strength = strength.default_value if not strength.is_linked else 1.
        if strength > 0:
            image, _, factor = follow("Emission Color")
            factor = np.zeros(3) if factor is None else factor[:3] * strength
            if image and (path := self.store(image)):
                maps["emissive"] = path
            if factor.max() > 0 and (image is None or "emissive" in maps):
                peak = max(1., float(factor.max()))
                meta["emissiveFactor"] = unit_range(factor / peak)
                if peak > 1:
                    meta.setdefault("extensions", {})["KHR_materials_emissive_strength"] = {"emissiveStrength": peak}
                if image is None:
                    self.warn(f"Material {material.name}: a uniform emission is kept for GLB export only")

        image, _, factor = follow("Alpha")
        if image or (factor is not None and factor[3] < 1):
            meta.update(alphaMode="BLEND", alpha=1. if image else unit_range(factor[3:])[0])
            if image and maps.get("base_color") != self.store(image):
                self.warn(f"Material {material.name}: opacity must be the alpha of the base colour texture")
        coat = shader.inputs["Coat Weight"]
        if not coat.is_linked and coat.default_value > 0:
            meta.setdefault("extensions", {})["KHR_materials_clearcoat"] = {
                "clearcoatFactor": unit_range([coat.default_value])[0],
                "clearcoatRoughnessFactor": unit_range([shader.inputs["Coat Roughness"].default_value])[0]}
        transmission = shader.inputs["Transmission Weight"]
        if not transmission.is_linked and transmission.default_value > 0:
            meta.setdefault("extensions", {})["KHR_materials_transmission"] = {
                "transmissionFactor": unit_range([transmission.default_value])[0]}
        kept = [name for name, key in (("Coat", "KHR_materials_clearcoat"), ("Transmission", "KHR_materials_transmission"))
                if key in meta.get("extensions", {})]
        if kept:
            self.warn(f"Material {material.name}: {' and '.join(kept)} kept for GLB export only")
        ignored = [name for name in ("Coat Weight", "Transmission Weight", "Subsurface Weight", "Sheen Weight")
                   if shader.inputs[name].is_linked or
                   (name[0] == "S" and shader.inputs[name].default_value > 0)]
        if ignored:
            self.warn(f"Material {material.name}: {', '.join(ignored)} not supported")
        if maps:
            result["textures"] = maps
        if meta or bindings:
            meta.setdefault("alpha", 1.)
            result["gltf"] = dict(meta, bindings=bindings)
        return result

    @staticmethod
    def flips_green(node):
        green = node.inputs["Green"]
        source = green.links[0].from_node if green.is_linked else None
        return bool(source and source.type == "MATH" and source.operation == "SUBTRACT" and source.inputs[1].is_linked)

    def read_orm(self, material, follow, maps, result):
        found = {}
        for index, name in ((1, "Roughness"), (2, "Metallic")):
            image, channel, factor = follow(name)
            if factor is not None:
                result[name.lower()] = unit_range(factor[:1])[0]
            if image:
                if self.store(image):
                    found[index] = image, channel
                else:
                    result[name.lower()] = .5 if index == 1 else 0
        group = next((node for node in material.node_tree.nodes if node.type == "GROUP" and node.node_tree and
                      node.node_tree.name.startswith("glTF Material Output") and "Occlusion" in node.inputs and
                      node.inputs["Occlusion"].is_linked), None)
        if group:
            image, channel, _ = self.trace(group.inputs["Occlusion"], f"Material {material.name}, Occlusion")
            if image and self.store(image):
                found[0] = image, channel
        if not found:
            return
        sources = {image.name_full for image, _ in found.values()}
        if len(sources) == 1 and {1, 2} <= found.keys() and all(c == CHANNELS[i] for i, (_, c) in found.items()):
            maps["orm"] = self.store(found[1][0])
            if 0 not in found:
                maps["mr_only"] = True
            return
        # Pack separate images in one. MeshShade multiplies it by the roughness and metallic factors.
        width, height = (max(image.size[i] for image, _ in found.values()) for i in (0, 1))
        packed = np.ones((height, width, 3), dtype=np.float32)
        for index, (image, channel) in found.items():
            values = pixels(image)
            layer = CHANNELS.index(channel) if channel in CHANNELS else 3 if channel == "Alpha" else 0
            layer = min(layer, values.shape[2] - 1)
            rows = np.arange(height) * values.shape[0] // height
            columns = np.arange(width) * values.shape[1] // width
            packed[..., index] = values[rows[:, None], columns, layer]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "orm.png"
            write_png(path, packed)
            maps["orm"] = store_bytes(path.read_bytes(), ".png", self.folder)


class TextureExport:
    """Texture files written beside an FBX or OBJ, with the names and channels those formats use."""
    def __init__(self, folder, stem, warn):
        self.folder, self.stem, self.warn = Path(folder), stem, warn
        self.files, self.names = {}, set()

    def prefix(self, material):
        base = re.sub(r"[^\w.-]+", "_", f"{self.stem}_{material}").strip("._") or "Material"
        name, index = base, 1
        while name.lower() in self.names:
            index += 1
            name = f"{base}_{index}"
        self.names.add(name.lower())
        return name

    def copy(self, source, prefix, suffix):
        if source not in self.files:
            data = Path(source).read_bytes()
            target = self.folder / f"{prefix}_{suffix}{image_type(data)[0]}"
            target.write_bytes(data)
            self.files[source] = target
        return self.files[source]

    def split_orm(self, source, prefix, packed_ao):
        """Return a file or a constant for roughness and metallic."""
        if ("split", source) not in self.files:
            image = bpy.data.images.load(source)
            try:
                image.colorspace_settings.name = "Non-Color"
                values = pixels(image)
            finally:
                bpy.data.images.remove(image)
            result = {}
            for index, name in ((1, "Roughness"), (2, "Metallic")):
                layer = values[..., index] if values.shape[2] > index else values[..., 0]
                if layer.min() == layer.max():
                    result[name] = float(layer.flat[0])
                    continue
                target = self.folder / f"{prefix}_{name}.png"
                write_png(target, layer[..., None])
                result[name] = target
            if packed_ao and values[..., 0].min() < 1:
                file = self.copy(source, prefix, "ORM")
                self.warn(f"This format has no ambient occlusion channel. It is in the red channel of {file.name}")
            self.files["split", source] = result
        return self.files["split", source]

    def written(self):
        return sorted(path for path in self.folder.iterdir() if path.suffix.lower() in (".png", ".jpg"))
