# SPDX-License-Identifier: GPL-3.0-or-later
"""MeshShade's access to Blender's BMesh, modifiers, sculpt remesher and format readers."""

import hashlib
import itertools
import json
import math
import os
import re
from pathlib import Path
import shutil
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from meshshade_exchange import prepare_import, finish_glb, embedded_gltf
from blender_materials import SUFFIXES, MaterialReader, TextureExport, decode_png
import blender_surface as surface_data

import bpy
import bmesh
from mathutils import Matrix, Quaternion, Vector
import numpy as np

GEOMETRY = {"MESH", "CURVE", "SURFACE", "FONT", "META"}
OBJECT_LIMIT = 512
LAYER_NAMES = {"uv": "UVMap", "uv1": "UVMap.001", "uv2": "UVMap.002", "uv3": "UVMap.003", "colors": "Color"}
FRAME_LIMIT, SAMPLE_LIMIT = 2400, 48_000
warnings = []
# Shape key weights of the imported objects, while their meshes show the basis.
source_weights = {}


def warn(message):
    if message not in warnings:
        warnings.append(message)


def clear_scene():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)


def select(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def create_material(material, name, glb_slots=None, textures=None):
    if glb_slots is not None:
        surface = bpy.data.materials.new(f"MSlot_{len(glb_slots):08d}")
        glb_slots[surface.name] = material
        return surface
    surface = bpy.data.materials.new(material.get("name") or name)
    surface.diffuse_color = (*material["color"], 1)
    surface.roughness = material["roughness"]
    surface.metallic = material["metallic"]
    surface.use_nodes = True
    nodes, links = surface.node_tree.nodes, surface.node_tree.links
    principled = nodes.get("Principled BSDF")
    principled.inputs["Base Color"].default_value = surface.diffuse_color
    principled.inputs["Roughness"].default_value = surface.roughness
    principled.inputs["Metallic"].default_value = surface.metallic
    maps = {} if textures is False else material.get("maps") or {}
    if material.get("missing_textures"):
        warn(f"{name}: the textures of {surface.name} are missing, only its colour is exported")
    prefix = textures.prefix(material.get("name") or name) if textures and maps else None

    def texture(channel, color_space="Non-Color", file=None):
        node = nodes.new("ShaderNodeTexImage")
        if textures and file is None:
            file = textures.copy(maps[channel], prefix, SUFFIXES[channel])
        node.image = bpy.data.images.load(str(file or maps[channel]), check_existing=True)
        node.image.colorspace_settings.name = color_space
        if not textures:
            node.image.pack()
        return node.outputs["Color"]

    if "base_color" in maps:
        base_color = texture("base_color", "sRGB")
        links.new(base_color, principled.inputs["Base Color"])
        if "decal_opacity" in material:
            alpha = base_color.node.outputs["Alpha"]
            if material["decal_opacity"] != 1:
                factor = nodes.new("ShaderNodeMath")
                factor.operation = "MULTIPLY"
                links.new(alpha, factor.inputs[0])
                factor.inputs[1].default_value = material["decal_opacity"]
                alpha = factor.outputs[0]
            links.new(alpha, principled.inputs["Alpha"])
            if hasattr(surface, "surface_render_method"):
                surface.surface_render_method = "BLENDED"
            else:
                surface.blend_method = "BLEND"
            surface.use_backface_culling = False
    if "emissive" in maps:
        links.new(texture("emissive", "sRGB"), principled.inputs["Emission Color"])
        principled.inputs["Emission Strength"].default_value = material.get("emissive_strength", 1)
    if "orm" in maps and textures:
        for name, value in textures.split_orm(maps["orm"], prefix, not maps.get("mr_only")).items():
            if isinstance(value, float):
                principled.inputs[name].default_value = value
            else:
                links.new(texture(name, file=value), principled.inputs[name])
    elif "orm" in maps:
        channels = nodes.new("ShaderNodeSeparateColor")
        links.new(texture("orm"), channels.inputs["Color"])
        links.new(channels.outputs["Green"], principled.inputs["Roughness"])
        links.new(channels.outputs["Blue"], principled.inputs["Metallic"])
        # Blender's glTF exporter reads occlusion from this named group input.
        group = bpy.data.node_groups.get("glTF Material Output")
        if group is None:
            group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
            group.interface.new_socket(name="Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
        output = nodes.new("ShaderNodeGroup")
        output.node_tree = group
        links.new(channels.outputs["Red"], output.inputs["Occlusion"])
    if "normal" in maps:
        normal = nodes.new("ShaderNodeNormalMap")
        color = texture("normal")
        if maps.get("directx_normal", False):
            separate = nodes.new("ShaderNodeSeparateColor")
            combine = nodes.new("ShaderNodeCombineColor")
            inverse = nodes.new("ShaderNodeMath")
            inverse.operation = "SUBTRACT"
            inverse.inputs[0].default_value = 1
            links.new(color, separate.inputs["Color"])
            links.new(separate.outputs["Green"], inverse.inputs[1])
            links.new(inverse.outputs[0], combine.inputs["Green"])
            for channel in ("Red", "Blue"):
                links.new(separate.outputs[channel], combine.inputs[channel])
            color = combine.outputs[0]
        links.new(color, normal.inputs["Color"])
        links.new(normal.outputs["Normal"], principled.inputs["Normal"])
    return surface


def entry_materials(entry):
    return [entry["material"], *entry.get("extra_materials", ())] if "material" in entry else []


def place(obj, entry):
    obj.location = entry.get("position", (0, 0, 0))
    if "rotation_quaternion" in entry:
        obj.rotation_mode = "QUATERNION"
        obj.rotation_quaternion = entry["rotation_quaternion"]
        obj.scale = entry.get("scale", (1, 1, 1))


def polygon_arrays(entry, use_polygons):
    """Corners and first corner of each polygon. A quad is stored as two triangles: abc acd."""
    indices = np.asarray(entry["indices"], dtype=np.int32)
    if not use_polygons or entry.get("face_sizes") is None:
        return indices, np.arange(0, len(indices), 3)
    sizes = np.asarray(entry["face_sizes"], dtype=np.int64)
    widths = np.where(sizes == 4, 6, 3)
    start = np.cumsum(sizes) - sizes
    corner = np.arange(sizes.sum()) - np.repeat(start, sizes)
    source = np.repeat(np.cumsum(widths) - widths, sizes) + corner + 2 * (corner == 3)
    return indices[source], start


def drop_collapsed(entry, selected=()):
    """Remove triangles that name a vertex twice: BMesh never finishes on them. Also moves the selected triangle numbers."""
    corners = np.asarray(entry["indices"], dtype=np.int32).reshape(-1, 3)
    good = (corners[:, 0] != corners[:, 1]) & (corners[:, 1] != corners[:, 2]) & (corners[:, 2] != corners[:, 0])
    sizes = entry.get("face_sizes")
    quads = np.asarray(sizes) == 4 if sizes is not None else np.zeros(len(corners), dtype=bool)
    owner = np.repeat(np.arange(len(quads)), np.where(quads, 2, 1))
    first = np.r_[0, np.cumsum(np.where(quads, 2, 1))[:-1]] if len(quads) else owner
    # A quad is stored as abc acd. It stays one when its four corners differ.
    whole = quads.copy()
    whole[quads] = good[first[quads]] & good[first[quads] + 1] & (corners[first[quads], 1] != corners[first[quads] + 1, 2])
    if good.all() and (whole == quads).all():
        return entry, selected
    whole = whole[owner]
    kept = good | whole
    starts = np.where(whole, np.arange(len(corners)) == first[owner], good)
    entry = dict(entry, indices=corners[kept].ravel())
    if sizes is not None:
        entry["face_sizes"] = np.where(whole, 4, 3)[starts]
    if "face_materials" in entry:
        entry["face_materials"] = np.asarray(entry["face_materials"])[owner[starts]]
    number = np.cumsum(kept) - 1
    if any(not 0 <= i < len(corners) for i in selected):
        raise ValueError("Face selection is out of range")
    return entry, [int(number[i]) for i in selected if kept[i]]


def orient_faces(bm):
    """Give neighbouring faces the same winding. An open sheet has no inside: it keeps the side most of it already showed."""
    bm.normal_update()
    before = [face.normal.copy() for face in bm.faces]
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    turned = {face for face, normal in zip(bm.faces, before) if face.normal.dot(normal) < 0}
    seen, back = set(), []
    for start in turned:
        if start in seen:
            continue
        seen.add(start)
        island, is_open, balance = [start], False, 0.0
        for face in island:
            balance += face.calc_area() * (1 if face in turned else -1)
            for edge in face.edges:
                is_open |= len(edge.link_faces) == 1
                for other in edge.link_faces:
                    if other not in seen:
                        seen.add(other)
                        island.append(other)
        if is_open and balance > 0:
            back += island
    if back:
        bmesh.ops.reverse_faces(bm, faces=back)


def mesh_object(entry, weld=False, use_polygons=False, glb_slots=None, textures=None, shading=False,
                keep_winding=False, join=False):
    """Create an object. With shading, hard edges come from the normals so they survive an edit.

    join: share the vertices split along seams and hard edges. Normals, UVs and colours stay on the corners.
    """
    name = entry.get("name", "MeshShade Mesh")
    mesh = bpy.data.meshes.new(name)
    entry = drop_collapsed(entry)[0]
    source, start = polygon_arrays(entry, use_polygons)
    corners = source
    positions = np.asarray(entry["positions"], dtype=np.float32)
    if weld and keep_winding:
        # Split vertices have equal positions: join them without BMesh, unless a triangle collapses.
        kept, group = surface_data.first_unique([positions + np.float32(0)])
        following = np.roll(group[source], -1)
        end = np.r_[start[1:], len(source)] - 1
        following[end] = group[source[start]]
        if (following != group[source]).all():
            positions, corners, weld = positions[kept], group[source].astype(np.int32), False
    # Skins, morph targets and wear are stored per vertex, in the order of the document.
    if join and not weld and not entry.get("morphs") and "rig" not in entry and "vertex_wear" not in entry:
        kept, group = surface_data.first_unique([positions + np.float32(0)])
        if len(kept) < len(positions):
            positions, corners = positions[kept], group[source].astype(np.int32)
    joined = corners is not source
    mesh.vertices.add(len(positions))
    mesh.vertices.foreach_set("co", positions.ravel())
    mesh.loops.add(len(corners))
    mesh.loops.foreach_set("vertex_index", corners)
    mesh.polygons.add(len(start))
    mesh.polygons.foreach_set("loop_start", start.astype(np.int32))
    mesh.shade_flat()
    mesh.update(calc_edges=True)
    if "normals" in entry and shading:
        surface_data.record_shading(mesh, np.asarray(entry["normals"], dtype=np.float32)[source])
    elif "normals" in entry and not weld:
        mesh.shade_smooth()
        normals = np.asarray(entry["normals"], dtype=np.float32)
        if joined:
            mesh.normals_split_custom_set(normals[source])
        else:
            mesh.normals_split_custom_set_from_vertices(normals)
        mesh.update()
    obj = bpy.data.objects.new(entry.get("name", "Mesh"), mesh)
    bpy.context.collection.objects.link(obj)
    place(obj, entry)
    names = {**LAYER_NAMES, **entry.get("layer_names", {})}
    for key in ("uv", "uv1", "uv2", "uv3"):
        if key in entry:
            layer = mesh.uv_layers.new(name=names[key])
            layer.uv.foreach_set("vector", np.asarray(entry[key], dtype=np.float32)[source].ravel())
            mesh.uv_layers.active_index = 0
    if "colors" in entry:
        colors = mesh.color_attributes.new(name=names["colors"], type="FLOAT_COLOR", domain="CORNER")
        colors.data.foreach_set("color", np.asarray(entry["colors"], dtype=np.float32)[source].ravel())
        mesh.color_attributes.active_color = colors
    elif "vertex_wear" in entry:
        colors = mesh.color_attributes.new(name="EdgeWear", type="FLOAT_COLOR", domain="POINT")
        rgba = np.zeros((len(positions), 4), dtype=np.float32)
        rgba[:, 0], rgba[:, 3] = entry["vertex_wear"], 1
        colors.data.foreach_set("color", rgba.ravel())
        mesh.color_attributes.active_color = colors
    materials = entry_materials(entry)
    for material in materials:
        mesh.materials.append(create_material(material, name, glb_slots, textures))
    if "face_materials" in entry:
        slots = np.asarray(entry["face_materials"], dtype=np.int32)
        if not use_polygons and entry.get("face_sizes") is not None:
            slots = np.repeat(slots, np.asarray(entry["face_sizes"]) - 2)
        if len(slots) != len(mesh.polygons):
            raise ValueError("Material assignments do not match polygons")
        # Blender edits need real slots for BMesh and evaluated modifiers to retain the indices.
        if not materials:
            for i in range(slots.max() + 1):
                mesh.materials.append(bpy.data.materials.new(f"Slot {i}"))
        mesh.polygons.foreach_set("material_index", slots)
        mesh.update()
    if weld:
        bm = bmesh.new()
        try:
            bm.from_mesh(mesh)
            bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
            if not keep_winding:
                orient_faces(bm)
            bm.to_mesh(mesh)
        finally:
            bm.free()
    return obj


def linked_object(entry, source, original, glb_slots, textures):
    """Another placement of the same mesh data. Different materials belong to the object."""
    obj = bpy.data.objects.new(entry.get("name", "Mesh"), source.data)
    bpy.context.collection.objects.link(obj)
    place(obj, entry)
    materials = entry_materials(entry)
    if materials != entry_materials(original):
        for slot, material in zip(obj.material_slots, materials):
            slot.link = "OBJECT"
            slot.material = create_material(material, entry.get("name", "Mesh"), glb_slots, textures)
    return obj


def polygon_corners(mesh):
    """Corners of each exported face (a triangle or a quad), their count, and the material slots."""
    triangles = surface_data.read(mesh.loop_triangles, "loops", 3, np.int32)
    slots = surface_data.read(mesh.loop_triangles, "material_index", dtype=np.int32)
    total = surface_data.read(mesh.polygons, "loop_total", dtype=np.int32)
    polygon = surface_data.read(mesh.loop_triangles, "polygon_index", dtype=np.int32)
    quads = total[polygon] == 4
    if not quads.any():
        return triangles.ravel(), np.full(len(triangles), 3), slots
    first = np.flatnonzero(quads)[::2]
    corners = surface_data.read(mesh.polygons, "loop_start", dtype=np.int32)[polygon[first]][:, None] + np.arange(4)
    # Start from the diagonal Blender chose.
    shared = (triangles[first] == corners[:, :1]).any(axis=1) & (triangles[first + 1] == corners[:, :1]).any(axis=1)
    corners[~shared] = np.roll(corners[~shared], -1, axis=1)
    keep = np.ones(len(triangles), dtype=bool)
    keep[first + 1] = False
    sizes = np.where(quads, 4, 3)[keep]
    start = np.cumsum(sizes) - sizes
    result = np.empty(sizes.sum(), dtype=np.int32)
    single = sizes == 3
    result[(start[single][:, None] + np.arange(3))] = triangles[~quads]
    result[(start[~single][:, None] + np.arange(4))] = corners
    return result, sizes, slots[keep]


def shape_keys(source, mesh, loops, linear, unit):
    """Read shape keys as offsets from the basis. The mesh must show the basis."""
    keys = source.data.shape_keys
    normal_matrix = np.array(linear.inverted_safe().transposed())
    linear = np.array(linear)
    vertices = surface_data.read(mesh.loops, "vertex_index", dtype=np.int32)[loops]
    shapes = {}

    def shape(key):
        if key.name not in shapes:
            normals = np.array(key.normals_split_get(), dtype=np.float32).reshape(-1, 3)[loops]
            shapes[key.name] = surface_data.read(key.data, "co", 3)[vertices], normals
        return shapes[key.name]

    result, names = [], set()
    for key in keys.key_blocks:
        if key == keys.reference_key:
            continue
        points, normals = shape(key)
        base, base_normals = shape(key.relative_key)
        points = (points - base) @ linear.T * unit
        normals = (surface_data.unit(normals @ normal_matrix.T) - surface_data.unit(base_normals @ normal_matrix.T))
        points[np.abs(points) < 1e-7] = 0
        normals[np.abs(normals) < 1e-4] = 0
        rows = np.flatnonzero(points.any(axis=1) | normals.any(axis=1))
        name, index = key.name[:120], 1
        while name in names:
            index += 1
            name = f"{key.name[:120]} {index}"
        names.add(name)
        result.append({"name": name, "category": "AnatomicalSlider", "weight": source_weights[source.name_full][key.name],
                       "deltas": [[i, p, n] for i, p, n in zip(rows.tolist(), points[rows].tolist(), normals[rows].tolist())]})
    return result


def extract(source, use_uv=True, original=False, transform=None, materials=None, edge_limit=None, normals=None,
            evaluated=None):
    """Describe a mesh for MeshShade.

    edge_limit: the mesh was edited, so shade it again from the recorded hard edges.
    normals: one normal per source vertex, for an edit that keeps the geometry.
    evaluated: an instance from the dependency graph.
    """
    if evaluated is None and not original:
        evaluated = source.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = source.data if original else evaluated.to_mesh()
    if mesh is None:
        return None
    try:
        mesh.calc_loop_triangles()
        if not mesh.loop_triangles:
            return None
        if len(mesh.loop_triangles) * 3 > 0xFFFFFFFF:
            raise ValueError(f"Mesh exceeds the document limit: {source.name}")
        matrix = transform if transform is not None else evaluated.matrix_world
        linear = matrix.to_3x3()
        unit = bpy.context.scene.unit_settings.scale_length
        reverse = linear.determinant() < 0
        entry = {"name": source.name, "position": tuple(matrix.translation * unit)}
        loops, sizes, slots = polygon_corners(mesh)
        if reverse:
            start = np.cumsum(sizes) - sizes
            last = np.repeat(start + sizes, sizes) - (np.arange(len(loops)) - np.repeat(start, sizes))
            last[start] = start
            loops = loops[last]
        vertices = surface_data.read(mesh.loops, "vertex_index", dtype=np.int32)[loops]
        channels, layer_names = {}, {}
        if use_uv:
            for key, layer in zip(("uv", "uv1", "uv2", "uv3"), mesh.uv_layers):
                channels[key] = surface_data.read(layer.uv, "vector", 2)[loops]
                layer_names[key] = layer.name
            if len(mesh.uv_layers) > 4:
                warn(f"{source.name}: UV layers after the fourth are left out: " +
                     ", ".join(layer.name for layer in list(mesh.uv_layers)[4:]))
        colors = mesh.color_attributes.active_color
        if colors is not None:
            values = surface_data.read(colors.data, "color", 4)
            channels["colors"] = np.clip(values[loops if colors.domain == "CORNER" else vertices], 0, 1)
            layer_names["colors"] = colors.name
        layer_names = {key: name[:128] for key, name in layer_names.items() if name and name != LAYER_NAMES[key]}
        if layer_names:
            entry["layer_names"] = layer_names
        authored = edge_limit is None and normals is None and mesh.has_custom_normals
        if normals is not None:
            shading = normals[vertices]
        elif edge_limit is not None:
            shading = surface_data.fan_normals(mesh, lambda m, corners, a, b:
                surface_data.hard_edges(m, corners, a, b, edge_limit))[loops]
        elif authored:
            shading = surface_data.read(mesh.corner_normals, "vector", 3)[loops]
        elif mesh.normals_domain != "POINT" or channels:
            shading = surface_data.fan_normals(mesh, surface_data.flagged_edges)[loops]
        else:
            shading = None
        if shading is not None:
            normal_matrix = np.array(linear.inverted_safe().transposed())
            channels["normals"] = surface_data.unit(shading @ normal_matrix.T).astype(np.float32)
        if channels:
            for key in channels:
                channels[key] = channels[key] + np.float32(0)  # Negative zeros compare equal.
            corner, indices = surface_data.first_unique([vertices, *channels.values()])
            for key, values in channels.items():
                entry[key] = values[corner]
            source_indices = vertices[corner]
        else:
            source_indices, indices = np.arange(len(mesh.vertices)), vertices
            corner = None
        points = surface_data.read(mesh.vertices, "co", 3)[source_indices].astype(np.float64)
        positions = (points @ np.array(linear).T * unit).astype(np.float32)
        quads = sizes == 4
        if quads.any():
            start = np.cumsum(sizes) - sizes
            width = np.where(quads, 6, 3)
            position = np.arange(width.sum()) - np.repeat(np.cumsum(width) - width, width)
            indices = indices[np.repeat(start, width) + np.array((0, 1, 2, 0, 2, 3))[position]]
            entry["face_sizes"] = sizes
        if "normals" in entry and not authored and not surface_data.needs_normals(positions, indices, entry["normals"]):
            del entry["normals"]
        entry.update(positions=positions, indices=indices)
        if len(positions) > 0xFFFFFFFF:
            raise ValueError(f"Mesh exceeds the document limit after splitting UV seams: {source.name}")
        if "MeshShadeMorphs" in source.data:
            # Loop order and material primitives can reorder (or split) vertices.
            # Restore the author's index order before remapping weights and morphs.
            order = mesh.attributes.get("_MS_VERTEX") if source.data.get("MeshShadeVertexOrder") else None
            if order is not None:
                original_ids = surface_data.read(order.data, "value")[source_indices].astype(np.int64).tolist()
                columns = [k for k in ("positions", "normals", "uv", "uv1", "uv2", "uv3", "colors") if k in entry]
                rows = {k: entry[k].tolist() for k in columns}
                permutation, remap = [], [0] * len(source_indices)
                previous = None
                for i in sorted(range(len(source_indices)), key=original_ids.__getitem__):
                    key = (original_ids[i], *(rows[k][i] for k in columns))
                    if key != previous:
                        permutation.append(i)
                        previous = key
                    remap[i] = len(permutation) - 1
                for k in columns:
                    entry[k] = entry[k][permutation]
                source_indices = source_indices[permutation]
                entry["indices"] = np.array(remap)[indices]
            names, weights, categories = json.loads(source.data["MeshShadeMorphs"])
            if "MeshShadeWeights" in source:
                weights = json.loads(source["MeshShadeWeights"])
            if len(names) != len(weights):
                raise ValueError("Inconsistent morph weights on glTF node")
            entry["morphs"] = []
            normal_matrix = np.array(linear.inverted_safe().transposed())
            rest = surface_data.read(mesh.vertex_normals, "vector", 3)[source_indices]
            # Deltas share the normalization factor of the transformed rest normal.
            lengths = np.maximum(1e-10, np.linalg.norm(rest @ normal_matrix.T, axis=1))[:, None]

            def offsets(name, matrix):
                layer = mesh.attributes.get(name)
                if layer is None:
                    return np.zeros((len(source_indices), 3))
                values = surface_data.read(layer.data, "vector", 3)[source_indices].astype(np.float64)
                return np.column_stack((values[:, 0], -values[:, 2], values[:, 1])) @ matrix.T

            for k, (name, weight) in enumerate(zip(names, weights)):
                shift = offsets(f"_MS_POSITION_{k}", np.array(linear)) * unit
                turn = offsets(f"_MS_NORMAL_{k}", normal_matrix) / lengths
                rows = np.flatnonzero(shift.any(axis=1) | turn.any(axis=1))
                entry["morphs"].append({"name": name, "category": categories[k], "weight": weight, "deltas": [
                    [i, p, n] for i, p, n in zip(rows.tolist(), shift[rows].tolist(), turn[rows].tolist())]})
        elif source.name_full in source_weights:
            if corner is None:
                # Any corner of a vertex has its normal.
                corner = np.zeros(len(source_indices), dtype=np.int64)
                corner[vertices] = np.arange(len(vertices))
            entry["morphs"] = shape_keys(source, mesh, loops[corner], linear, unit)
        if original:
            entry["_source_indices"] = source_indices
        if mesh.materials:
            table = evaluated.material_slots if evaluated is not None and len(evaluated.material_slots) else mesh.materials
            table = [slot.material if hasattr(slot, "material") else slot for slot in table]
            described = [materials.read(mat) if materials else
                         {"name": mat.name, "color": (.8, .8, .8), "roughness": .5, "metallic": 0} if mat else
                         {"color": (.8, .8, .8), "roughness": .5, "metallic": 0} for mat in table]
            entry["material"] = described[0]
            if len(described) > 1:
                entry["extra_materials"] = described[1:]
                entry["face_materials"] = np.minimum(slots, len(described) - 1)
        return entry
    finally:
        if evaluated is not None:
            evaluated.to_mesh_clear()


MIRROR = Matrix.Diagonal((-1, 1, 1, 1))


def pose_values(matrix, units, label):
    position, rotation, scale = matrix.decompose()
    if min(scale) < .001 or max(scale) > 1000:
        warn(f"{label}: negative, collapsed or oversized animated scale limited to .001-1000")
        scale = Vector(min(1000, max(.001, abs(v))) for v in scale)
    return {"position": tuple(position * units), "rotation": tuple(math.degrees(v) for v in rotation.to_euler("XYZ")),
            "scale": tuple(scale)}


def influences(target):
    """The object, its parents and the targets of its constraints."""
    found, pending = [], [target]
    while pending:
        obj = pending.pop()
        if obj is None or obj in found:
            continue
        found.append(obj)
        pending.append(obj.parent)
        bones = obj.pose.bones if obj.type == "ARMATURE" and obj.pose else ()
        for owner in (obj, *bones):
            pending.extend(getattr(constraint, "target", None) for constraint in owner.constraints if not constraint.mute)
    return found


def own_ranges(obj):
    data = obj.animation_data
    if not data:
        return []
    ranges = [tuple(data.action.frame_range)] if data.action else []
    for track in data.nla_tracks:
        if not track.mute:
            ranges.extend((strip.frame_start, strip.frame_end) for strip in track.strips if not strip.mute)
    return ranges


def motion_ranges(target):
    return [times for obj in influences(target) for times in own_ranges(obj)]


def used_actions(objects):
    actions = set()
    for obj in objects:
        blocks = [obj, obj.data.shape_keys if obj.type == "MESH" else None]
        for data in (block.animation_data for block in blocks if block is not None):
            if data:
                actions.add(data.action)
                actions.update(strip.action for track in data.nla_tracks if not track.mute for strip in track.strips)
    return actions - {None}


def clip_name(action, objects):
    """FBX names its actions object|clip|layer, and Blender repeats the object in the clip."""
    parts = action.name.split("|")
    if parts[0] not in objects:
        return action.name
    while len(parts) > 1 and parts[0] in objects:
        parts.pop(0)
    return parts[0]


def select_clip(scene, wanted):
    """Assign the requested clip, and list those that stay out of the single MeshShade timeline."""
    objects = {obj.name: obj for obj in scene.objects}
    clips = {}
    for action in bpy.data.actions:
        clips.setdefault(clip_name(action, objects), []).append(action)
    if wanted is not None:
        if wanted not in clips:
            raise ValueError(f"No clip named {wanted}. Available: {', '.join(sorted(clips)) or 'none'}")
        for action in clips[wanted]:
            owner = objects.get(action.name.split("|")[0]) if "|" in action.name else None
            owners = [owner] if owner else [o for o in scene.objects if o.type == "ARMATURE"] or [
                o for o in scene.objects if own_ranges(o)]
            for obj in owners:
                data = obj.animation_data or obj.animation_data_create()
                for track in data.nla_tracks:
                    track.mute = True
                data.action = action
                if data.action_slot is None and data.action_suitable_slots:
                    data.action_slot = data.action_suitable_slots[0]
    used = {clip_name(action, objects) for action in used_actions(scene.objects)}
    ignored = sorted(set(clips) - used)
    if ignored:
        warn("Animation clips not imported (choose one with clip): " + ", ".join(ignored))


def import_armature(obj, skeleton, units, materials):
    relative = skeleton.matrix_world.inverted_safe() @ obj.matrix_world
    # Preserve the rest surface and loop UVs so sampled poses and weights use the same vertex indices.
    entry = extract(obj, original=True, transform=relative, materials=materials)
    if not entry:
        return None
    bones = list(skeleton.data.bones)
    identifiers = {bone.name: index + 1 for index, bone in enumerate(bones)}
    rig = {"bones": []}
    for bone in bones:
        y = (bone.tail_local - bone.head_local).normalized()
        reference = Vector((0, 0, 1) if abs(y.z) < .95 else (1, 0, 0))
        z = y.cross(reference).normalized().cross(y)
        wanted = bone.matrix_local.to_3x3().col[2]
        roll = math.degrees(math.atan2(y.dot(z.cross(wanted)), z.dot(wanted)))
        rig["bones"].append({"bone": identifiers[bone.name], "parent": identifiers[bone.parent.name] if bone.parent else 0,
            "name": bone.name, "head": tuple(bone.head_local * units), "tail": tuple(bone.tail_local * units), "roll": roll})
    source_indices = entry.pop("_source_indices")
    groups = {group.index: identifiers[group.name] for group in obj.vertex_groups if group.name in identifiers}
    if groups:
        weights = []
        for index in source_indices:
            strongest = sorted(((item.weight, groups[item.group]) for item in obj.data.vertices[int(index)].groups
                                if item.group in groups and item.weight > 0), reverse=True)[:8]
            total = sum(weight for weight, _ in strongest)
            weights.append([value for weight, bone in strongest for value in (bone, weight / total)])
        rig["weights"] = weights
    entry["rig"] = rig
    return entry


def sample_import_motion(scene, targets, frames, units, offset, mirrored):
    def append(track, value, frame):
        track.append(dict(value, frame=frame + offset, interpolation="linear"))

    def motion(track):
        first = track[0]
        return any(any(abs(a - b) > 1e-5 for a, b in zip(key[field], first[field]))
                   for key in track[1:] for field in ("position", "rotation", "scale"))

    collected = {target: ([], {bone.name: [] for bone in target.data.bones} if target.type == "ARMATURE" else {})
                 for target in targets}
    for frame in frames:
        scene.frame_set(frame)
        depsgraph = bpy.context.evaluated_depsgraph_get()
        for target, (placement, tracks) in collected.items():
            evaluated = target.evaluated_get(depsgraph)
            matrix = evaluated.matrix_world @ MIRROR if target in mirrored else evaluated.matrix_world
            append(placement, pose_values(matrix, units, target.name), frame)
            for name, track in tracks.items():
                joint = evaluated.pose.bones[name]
                rest = joint.bone.matrix_local
                relative = joint.matrix
                if joint.parent:
                    relative = joint.parent.bone.matrix_local @ joint.parent.matrix.inverted_safe() @ relative
                append(track, pose_values(rest.inverted_safe() @ relative, units, f"{target.name}, bone {name}"), frame)
    return {target: (placement[0], placement if motion(placement) else [],
                     {name: (track[0], track if motion(track) else []) for name, track in tracks.items()})
            for target, (placement, tracks) in collected.items()}


def fbx_module(obj, sockets, boxes, single):
    module = {"name": obj.name, "sockets": sockets, "ucx": boxes}
    # Unreal replaces socket names when importing a separate LOD file.
    # Use the same namespace as the base mesh for every level of that chain.
    prefix = re.sub(r"(?<=.)_LOD[1-9][0-9]*$", "", obj.name) if single else obj.name
    for socket in sockets:
        n, up = Vector(socket["normal"]), Vector(socket["up"])
        node = bpy.data.objects.new(f"SOCKET_{prefix}_{socket['name']}", None)
        bpy.context.collection.objects.link(node)
        node.parent = obj
        node.matrix_local = Matrix.Translation(socket["position"]) @ Matrix((up.cross(n), up, n)).transposed().to_4x4()
        node["MeshShadeSocket"] = json.dumps(socket, separators=(",", ":"))
    for index, box in enumerate(boxes):
        axes = Matrix(box.get("axes", Matrix.Identity(3))).transposed()
        if (any(abs(axis.length - 1) > 1e-4 for axis in axes.col)
                or abs(abs(axes.determinant()) - 1) > 1e-4):
            raise ValueError("UCX axes must form an orthonormal basis")
        name = f"UCX_{obj.name}_{index:02d}"
        mesh = bpy.data.meshes.new(name)
        points = [Vector(box["centre"]) + axes @ Vector([v * length * .5 for v, length in zip(signs, box["size"])])
                  for signs in itertools.product((-1, 1), repeat=3)]
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (1, 5, 7, 3), (0, 2, 6, 4)]
        mesh.from_pydata(points, [], faces if axes.determinant() > 0 else [f[::-1] for f in faces])
        hull = bpy.data.objects.new(name, mesh)
        hull["MeshShadeUCX"] = obj.name
        bpy.context.collection.objects.link(hull)
        hull.parent = obj
    return module


def read_assembly(path, result, nodes):
    report = {"warnings": [], "sockets": 0, "ucx": sum(bool(n.get("MeshShadeUCX")) for n in nodes)}
    manifest = path.with_suffix(".meshshade.json")
    modules = {}
    if manifest.is_file():
        data = json.loads(manifest.read_bytes())
        if data.get("schema") == "meshshade.fbx.v1" and data.get("sha256") == hashlib.sha256(path.read_bytes()).hexdigest():
            modules = {m["name"]: m for m in data["modules"]}
            report["manifest"] = str(manifest)
            report["modules"] = data["modules"]
        else:
            report["warnings"].append("Ignoring mismatched FBX manifest")
    for entry in result["objects"]:
        module = modules.get(entry["name"])
        if module:
            sockets = module["sockets"]
        else:
            sockets = [json.loads(o["MeshShadeSocket"]) for o in nodes if o.type == "EMPTY" and
                       o.parent and o.parent.name == entry["name"] and "MeshShadeSocket" in o]
        if sockets:
            entry["sockets"] = sockets
            report["sockets"] += len(sockets)
    result["exchange"] = report


def import_scene(request):
    path = Path(request["path"]).absolute()
    kind = path.suffix.lower()
    if kind in (".glb", ".gltf"):
        with tempfile.TemporaryDirectory() as work:
            target, slots, report = prepare_import(path, Path(work), Path(request["image_directory"]),
                                                   clip=request.get("clip"), convert=decode_png)
            for message in report["warnings"]:
                warn(message)
            result = read_scene(dict(request, path=str(target), clip=None))
            for entry in result["objects"]:
                def restore(value):
                    key = value.get("name", "").split(".")[0]
                    if key.startswith("MSlot_") and key not in slots:
                        raise ValueError(f"Unknown glTF material {key}")
                    return slots.get(key, value)
                if "material" in entry:
                    entry["material"] = restore(entry["material"])
                if "extra_materials" in entry:
                    entry["extra_materials"] = [restore(m) for m in entry["extra_materials"]]
            result["exchange"] = report
    else:
        result = read_scene(request)
        if kind == ".fbx":
            read_assembly(path, result, bpy.context.scene.objects)
    if warnings:
        result["warnings"] = result.setdefault("exchange", {})["warnings"] = sorted(
            {*warnings, *result.get("exchange", {}).get("warnings", ())})
    elif result.get("exchange", {}).get("warnings"):
        result["warnings"] = result["exchange"]["warnings"]
    return result


def smooth_by_angle(mesh):
    """Shade a format without smoothing data. Small angles belong to curved surfaces."""
    mesh.shade_smooth()
    mesh.set_sharp_from_angle(angle=math.radians(30))


def show_basis(objects):
    """Reset the shape keys that can be imported, so that their meshes are read at rest."""
    for obj in objects:
        keys = obj.data.shape_keys if obj.type == "MESH" else None
        if keys is None or len(keys.key_blocks) < 2:
            continue
        if not keys.use_relative:
            warn(f"{obj.name}: absolute shape keys are not supported, the current shape is imported")
            continue
        evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        mesh = evaluated.to_mesh()
        same = len(mesh.vertices) == len(obj.data.vertices) and len(mesh.loops) == len(obj.data.loops)
        evaluated.to_mesh_clear()
        if not same:
            warn(f"{obj.name}: shape keys are applied, a modifier changes the topology")
            continue
        if keys.animation_data and (keys.animation_data.action or keys.animation_data.drivers or keys.animation_data.nla_tracks):
            warn(f"{obj.name}: the animation of shape keys is not imported, only their current weight")
        source_weights[obj.name_full] = {key.name: 0. if key.mute else key.value for key in keys.key_blocks}
        keys.animation_data_clear()
        for key in keys.key_blocks:
            key.value = 0
        obj.show_only_shape_key = False


def read_instances(limit, materials):
    """Meshes placed by collection instances and geometry nodes."""
    entries, ignored = [], 0
    for instance in bpy.context.evaluated_depsgraph_get().object_instances:
        obj = instance.object
        if not instance.is_instance or obj.type not in GEOMETRY:
            continue
        if len(entries) >= limit:
            ignored += 1
            continue
        parent = instance.parent.name if instance.parent else "Instance"
        entry = read_object(obj.original, materials, evaluated=obj, transform=instance.matrix_world.copy())
        if entry:
            entry["name"] = f"{parent} {obj.name}"
            entries.append(entry)
        if instance.parent and motion_ranges(instance.parent.original):
            warn(f"{parent}: the animation of an instance is not imported")
    if ignored:
        warn(f"{ignored} instances exceed the limit of {OBJECT_LIMIT} objects")
    return entries


def read_object(obj, materials, reader=extract, **options):
    try:
        return reader(obj, materials=materials, **options)
    except (ValueError, RuntimeError, ArithmeticError) as error:
        warn(f"{obj.name} was skipped: {error}")
        return None


def adopt_loose_objects(scene):
    """Objects that no scene uses are invisible in Blender. Import them when the open scene has no geometry."""
    if any(obj.type in GEOMETRY or obj.is_instancer for obj in scene.objects):
        return
    loose = [obj for obj in bpy.data.objects if obj.type in GEOMETRY and not obj.users_scene and not obj.library]
    if loose:
        for obj in loose:
            scene.collection.objects.link(obj)
        bpy.context.view_layer.update()
        warn(f"{len(loose)} objects are not linked to any scene of the file. They were imported all the same")
        return
    others = [f"{other.name} ({count})" for other in bpy.data.scenes if other != scene and
              (count := sum(obj.type in GEOMETRY for obj in other.objects))]
    if others:
        raise ValueError(f"The open scene {scene.name} has no mesh. Save the file with one of these scenes open: {', '.join(others)}")


def reveal(scene):
    """Blender does not evaluate disabled objects: show all of them, and return those that were not visible."""
    layer = bpy.context.view_layer
    hidden = {obj for obj in scene.objects if not obj.visible_get(view_layer=layer)}
    if hidden:
        pending = list(layer.layer_collection.children)
        for collection in pending:
            collection.exclude = False
            collection.collection.hide_viewport = False
            pending += collection.children
        for obj in hidden:
            obj.hide_viewport = False
        layer.update()
    return hidden


def read_scene(request):
    path = str(Path(request["path"]).absolute())
    kind = Path(path).suffix.lower()
    gltf = kind in (".glb", ".gltf")
    if kind == ".blend":
        bpy.ops.wm.open_mainfile(filepath=path, load_ui=False, use_scripts=False)
    else:
        clear_scene()
        readers = {".obj": bpy.ops.wm.obj_import, ".stl": bpy.ops.wm.stl_import,
                   ".ply": bpy.ops.wm.ply_import, ".fbx": bpy.ops.import_scene.fbx,
                   ".gltf": bpy.ops.import_scene.gltf, ".glb": bpy.ops.import_scene.gltf}
        if kind not in readers:
            raise ValueError("Unsupported format. Choose BLEND, GLB, glTF, OBJ, STL, PLY or FBX")
        opts = {"colors_type": request.get("vertex_colors", "linear").upper()} if kind == ".fbx" else {}
        if gltf and "disable_bone_shape" in readers[kind].get_rna_type().properties:
            opts["disable_bone_shape"] = True
        if "FINISHED" not in readers[kind](filepath=path, **opts):
            raise ValueError("Blender could not import the file")
    scene = bpy.context.scene
    if kind == ".blend":
        adopt_loose_objects(scene)
    elif kind == ".fbx" and "vertex_colors" not in request:
        # Files written by MeshShade carry a mark. The format itself says nothing about the encoding.
        unknown = [obj.name for obj in scene.objects if obj.type == "MESH" and len(obj.data.color_attributes) and
                   obj.get("MeshShadeColors") != "linear"]
        if unknown:
            warn(f"{unknown[0]}{f' and {len(unknown) - 1} others' if len(unknown) > 1 else ''}: an FBX does not state how its vertex "
                 "colours are encoded. They were read as linear. Import with vertex_colors=srgb if Blender wrote it with its default settings")
    hidden = reveal(scene) if kind == ".blend" else set()
    widgets = {bone.custom_shape for obj in scene.objects if obj.type == "ARMATURE" and obj.pose
               for bone in obj.pose.bones if bone.custom_shape}
    actors = [obj for obj in scene.objects if obj.type in GEOMETRY and obj not in widgets and
              not (kind == ".fbx" and obj.get("MeshShadeUCX"))]
    if kind in (".obj", ".stl", ".ply"):
        for obj in actors:
            if obj.type == "MESH" and not obj.data.has_custom_normals and (
                    kind != ".obj" or not surface_data.read(obj.data.polygons, "use_smooth", dtype=bool).any()):
                smooth_by_angle(obj.data)
    materials = None if gltf else MaterialReader(request["image_directory"], warn)
    animation = request.get("animation", True)
    if animation:
        select_clip(scene, request.get("clip"))
    driven = [(obj, skeleton) for obj in actors if obj.type == "MESH" and (skeleton := obj.find_armature())] if animation else []
    for obj, skeleton in list(driven):
        problem = ("the armature is mirrored" if skeleton.matrix_world.determinant() < 0 else
                   f"the armature has {len(skeleton.data.bones)} bones, the limit is 512" if len(skeleton.data.bones) > 512 else
                   "the armature has no bones" if not skeleton.data.bones else None)
        if problem:
            warn(f"{obj.name} was imported without its rig: {problem}")
            driven.remove((obj, skeleton))
    skeletal_meshes = {obj for obj, _ in driven}
    static = {obj for obj in actors if animation and obj.find_armature()} - skeletal_meshes
    animated_objects = [obj for obj in actors if animation and obj not in skeletal_meshes | static and motion_ranges(obj)]
    targets = {skeleton for _, skeleton in driven} | set(animated_objects)
    ranges = [times for target in targets for times in motion_ranges(target)]
    first = math.floor(min(begin for begin, _ in ranges)) if ranges else scene.frame_current
    last = math.ceil(max(end for _, end in ranges)) if ranges else first
    if kind == ".blend" and ranges:
        # The scene preview range may include held frames outside the first and last keyed channels.
        first, last = min(first, scene.frame_start), max(last, scene.frame_end)
    offset = max(0, 1 - first)
    if ranges:
        count = sum(1 + (len(target.data.bones) if target.type == "ARMATURE" else 0) for target in targets)
        end = min(last, FRAME_LIMIT - offset, first + SAMPLE_LIMIT // count - 1)
        if end < first:
            warn(f"The animation starts after frame {FRAME_LIMIT} and was not imported")
            ranges, last = [], first
        elif end < last:
            warn(f"The animation was cut at frame {end} of {last}")
            last = end
    if targets:
        scene.frame_set(first)
    show_basis(actors)
    units = scene.unit_settings.scale_length
    depsgraph = bpy.context.evaluated_depsgraph_get()
    mirrored = {obj for obj in animated_objects if obj.evaluated_get(depsgraph).matrix_world.determinant() < 0}
    entries = []
    for obj, skeleton in driven:
        entry = read_object(obj, materials, lambda source, materials: import_armature(source, skeleton, units, materials))
        if entry:
            entry["visible"] = obj not in hidden
            entries.append((entry, skeleton))
    for obj in actors:
        if obj not in skeletal_meshes:
            rest = (MIRROR if obj in mirrored else Matrix.Identity(4)) if obj in targets else None
            entry = read_object(obj, materials, transform=rest)
            if entry:
                entry["visible"] = obj not in hidden
                entries.append((entry, obj))
    placed = read_instances(OBJECT_LIMIT - len(entries), materials)
    if targets:
        samples = sample_import_motion(scene, targets, range(first, last + 1), units, offset, mirrored)
        for entry, target in entries:
            if target not in samples:
                continue
            placement, keys, tracks = samples[target]
            entry["placement"] = placement
            if keys:
                entry["keyframes"] = keys
            for bone in entry.get("rig", {}).get("bones", ()):
                pose, keys = tracks[bone["name"]]
                bone["pose"] = pose
                if keys:
                    bone["keys"] = keys
    result = {"objects": [*(entry for entry, _ in entries), *placed]}
    if ranges:
        fps = min(120, max(1, round(scene.render.fps / scene.render.fps_base)))
        result["timeline"] = {"first": first + offset, "last": last + offset, "fps": fps}
    return result


def set_pose(target, pose, previous=None):
    orientation = Quaternion(pose["rotation"])
    if previous is not None and orientation.dot(previous) < 0:
        orientation.negate()
    target.rotation_mode = "QUATERNION"
    target.location = pose["position"]
    target.rotation_quaternion = orientation
    target.scale = pose["scale"]
    return orientation


def animate(target, keys):
    previous = None
    for key in keys:
        previous = set_pose(target, key, previous)
        for path in ("location", "rotation_quaternion", "scale"):
            target.keyframe_insert(data_path=path, frame=key["frame"])
    return bool(keys)


def export_armature(surface, rig):
    name = surface.name + " Armature"
    armature = bpy.data.armatures.new(name)
    skeleton = bpy.data.objects.new(name, armature)
    bpy.context.collection.objects.link(skeleton)
    skeleton.show_in_front = True
    skeleton.matrix_world = surface.matrix_world
    # Assign the channels directly because the dependency graph may not yet have updated matrix_world.
    skeleton.location = surface.location
    skeleton.rotation_mode = "QUATERNION"
    skeleton.rotation_quaternion = surface.rotation_quaternion
    skeleton.scale = surface.scale
    surface.parent = skeleton
    surface.location = (0, 0, 0)
    surface.rotation_quaternion = (1, 0, 0, 0)
    surface.scale = (1, 1, 1)

    select(skeleton)
    bpy.ops.object.mode_set(mode="EDIT")
    names = {}
    for data in rig["bones"]:
        bone = armature.edit_bones.new(data["name"])
        bone.head, bone.tail = data["head"], data["tail"]
        bone.align_roll(Vector(data["up"]))
        names[data["bone"]] = bone.name
    for data in rig["bones"]:
        if data["parent"]:
            armature.edit_bones[names[data["bone"]]].parent = armature.edit_bones[names[data["parent"]]]
    bpy.ops.object.mode_set(mode="OBJECT")
    for data in rig["bones"]:
        armature.bones[names[data["bone"]]].inherit_scale = "FULL"

    if "weights" in rig:
        groups = {identifier: surface.vertex_groups.new(name=bone) for identifier, bone in names.items()}
        for vertex, weights in enumerate(rig["weights"]):
            for bone, weight in zip(weights[::2], weights[1::2]):
                groups[bone].add([vertex], weight, "REPLACE")
        modifier = surface.modifiers.new("Armature", "ARMATURE")
        modifier.object = skeleton
        modifier.use_vertex_groups = True
        modifier.use_deform_preserve_volume = False

    animated = False
    for data in rig["bones"]:
        bone = skeleton.pose.bones[names[data["bone"]]]
        set_pose(bone, data["pose"])
        animated |= animate(bone, data.get("animation", ()))
    return skeleton, animated


def export_scene(request):
    clear_scene()
    scene = bpy.context.scene
    timeline = request.get("timeline")
    animated = False
    if timeline:
        scene.frame_start, scene.frame_end = timeline["first"], timeline["last"]
        scene.render.fps = timeline["fps"]
    extension = Path(request["path"]).suffix.lower()
    gltf = extension in (".gltf", ".glb")
    glb_slots = {} if gltf else None
    morphs = {}
    modules = []
    report = {}
    target = Path(request["path"]).absolute()
    folder = Path(tempfile.mkdtemp(dir=request["staging"]))
    textures = request.get("textures")  # False leaves the maps out, absent refers to the original files.
    if textures:
        textures = TextureExport(folder, target.stem, warn)
    created = []
    for entry in request["objects"]:
        if "linked" in entry:
            original, first = request["objects"][entry["linked"]], created[entry["linked"]]
            obj = linked_object(entry, first, original, glb_slots, textures)
        else:
            # glTF splits its vertices again, and expects morph targets in the order of the document.
            obj = mesh_object(entry, use_polygons=True, glb_slots=glb_slots, textures=textures, join=not gltf)
        if extension == ".fbx" and "colors" in entry:
            obj["MeshShadeColors"] = "linear"
        created.append(obj)
        if entry.get("morphs") and gltf:
            if len(obj.data.vertices) > 2**24:
                raise ValueError("Morph exchange exceeds exact float vertex indices")
            layer = obj.data.attributes.new("_MS_VERTEX", "FLOAT", "POINT")
            layer.data.foreach_set("value", np.arange(len(obj.data.vertices), dtype=np.float32))
            for material in obj.data.materials:
                morphs[material.name] = entry["morphs"]
        elif entry.get("morphs") and extension == ".blend":
            obj.shape_key_add(name="Basis")
            for morph in entry["morphs"]:
                key = obj.shape_key_add(name=morph["name"], from_mix=False)
                for index, position, _ in morph["deltas"]:
                    key.data[index].co += Vector(position)
                key.value = morph["weight"]
        if extension == ".fbx" and (entry.get("sockets") or request.get("ucx")):
            modules.append(fbx_module(obj, entry.get("sockets", []), request.get("ucx", []), len(request["objects"]) == 1))
        if "rig" in entry:
            obj, has_bone_keys = export_armature(obj, entry["rig"])
            animated |= has_bone_keys
        animated |= animate(obj, entry.get("animation", ()))
    if timeline:
        scene.frame_set(scene.frame_start)
    writers = {".blend": (bpy.ops.wm.save_as_mainfile, {"check_existing": False}),
               ".fbx": (bpy.ops.export_scene.fbx, {"bake_anim": False, "colors_type": "LINEAR",
                                                  "use_custom_props": True, "add_leaf_bones": False, "use_tspace": True}),
               ".obj": (bpy.ops.wm.obj_export, {}),
               ".glb": (bpy.ops.export_scene.gltf, {"export_format": "GLB"}),
               ".stl": (bpy.ops.wm.stl_export, {}), ".ply": (bpy.ops.wm.ply_export, {})}
    writers[".gltf"] = writers[".glb"]
    if extension not in writers:
        raise ValueError("Unsupported format. Choose BLEND, GLB, FBX, OBJ, STL or PLY")
    writer, options = writers[extension]
    if textures and extension == ".fbx":
        options.update(path_mode="COPY", embed_textures=True)
    elif textures:
        options.update(path_mode="STRIP", export_pbr_extensions=True)
    if gltf:
        if morphs:
            options["export_attributes"] = True
        options["export_all_influences"] = True
        if animated:
            options["export_animation_mode"] = "SCENE"
        if "export_vertex_color" in writer.get_rna_type().properties:
            options["export_vertex_color"] = "ACTIVE"
        options["export_tangents"] = any("uv" in o for o in request["objects"])
    output = folder / target.name
    if gltf:
        output = output.with_suffix(".glb")
    if "FINISHED" not in writer(filepath=str(output), **options):
        raise ValueError("Blender could not export the scene")
    if gltf:
        report = finish_glb(output, glb_slots, morphs)
        if extension == ".gltf":
            embedded_gltf(output, output.with_suffix(".gltf"))
            output = output.with_suffix(".gltf")
    files = [output]
    if extension == ".obj" and output.with_suffix(".mtl").exists():
        files.append(output.with_suffix(".mtl"))
    if textures and textures.written():
        # The mesh comes last in the list to replace: it must not refer to a missing file.
        files = textures.written() + files[::-1]
        report["textures"] = [str(target.parent / path.name) for path in textures.written()]
    if modules:
        manifest = target.with_suffix(".meshshade.json")
        data = {"schema": "meshshade.fbx.v1", "units": "metre", "modules": modules,
                "sha256": hashlib.sha256(output.read_bytes()).hexdigest()}
        staged = output.with_suffix(".meshshade.json")
        staged.write_text(json.dumps(data, indent=2), encoding="utf-8")
        report.update(manifest=str(manifest), sockets=sum(len(m["sockets"]) for m in modules),
                      ucx=sum(len(m["ucx"]) for m in modules))
        files.append(staged)
    replace_files(files, target.parent)
    result = {"exported": len(request["objects"]), "exchange": report}
    if warnings or report.get("warnings"):
        result["warnings"] = report["warnings"] = sorted({*warnings, *report.get("warnings", ())})
    return result


def replace_files(files, folder):
    """Publish the files of an export together. Restore the previous ones if any cannot be replaced."""
    published = []
    try:
        for file in files:
            target, backup = folder / file.name, None
            if target.exists():
                backup = file.with_name(file.name + ".previous")
                try:
                    os.link(target, backup)
                except OSError:
                    shutil.copy2(target, backup)
            try:
                os.replace(file, target)
            except PermissionError as error:
                raise ValueError(f"{target} cannot be replaced. Close the program that uses it") from error
            published.append((target, backup))
    except BaseException:
        for target, backup in reversed(published):
            if backup is None:
                target.unlink(missing_ok=True)
            else:
                os.replace(backup, target)
        raise


def edit_bmesh(obj, action, request):
    mesh = bmesh.new()
    try:
        mesh.from_mesh(obj.data)
        mesh.verts.ensure_lookup_table()
        mesh.faces.ensure_lookup_table()
        originals = list(mesh.verts)
        face_source = mesh.faces.layers.int.new("MeshShade original face")
        face_count = len(mesh.faces)
        for face in mesh.faces:
            face[face_source] = face.index
        if action != "weld" and request.get("weld_seams", True):
            seams = bmesh.ops.find_doubles(mesh, verts=originals, dist=1e-6)["targetmap"]
            if seams:
                originals = [seams.get(vertex, vertex) for vertex in originals]
                bmesh.ops.weld_verts(mesh, targetmap=seams)
        mesh.normal_update()

        def selected_faces():
            indices = set(request["faces"])
            if not indices or min(indices) < 0 or max(indices) >= face_count:
                raise ValueError("Invalid face selection")
            faces = [face for face in mesh.faces if face[face_source] in indices]
            if len(faces) != len(indices):
                raise ValueError("A selected face collapsed at a welded seam")
            return faces

        def selected_vertices():
            indices = set(request["vertices"])
            if not indices or min(indices) < 0 or max(indices) >= len(originals):
                raise ValueError("Invalid vertex selection")
            return list({originals[index] for index in indices})

        def selected_edges():
            edges = set()
            for (a, b) in request["edges"]:
                if min(a, b) < 0 or max(a, b) >= len(originals):
                    raise ValueError("Invalid edge selection")
                edge = mesh.edges.get((originals[a], originals[b]))
                if edge is None:
                    raise ValueError("Selection contains an invalid edge")
                edges.add(edge)
            return list(edges)

        value = request.get("value")
        if action == "extrude":
            faces = selected_faces()
            direction = sum((face.normal * face.calc_area() for face in faces), Vector())
            if direction.length < 1e-9:
                raise ValueError("The selected faces have no shared extrusion direction")
            # With its edges and vertices, a region that borders other faces moves instead of leaving a wall inside.
            geometry = [*faces, *{e for f in faces for e in f.edges}, *{v for f in faces for v in f.verts}]
            result = bmesh.ops.extrude_face_region(mesh, geom=geometry, use_keep_orig=False)
            vertices = [item for item in result["geom"] if isinstance(item, bmesh.types.BMVert)]
            bmesh.ops.translate(mesh, verts=vertices, vec=direction.normalized() * (value or .15))
        elif action == "inset":
            thickness = value if value is not None else .06
            bmesh.ops.inset_region(mesh, faces=selected_faces(), thickness=abs(thickness), depth=request.get("depth", 0),
                                   use_boundary=True, use_even_offset=True, use_interpolate=True, use_outset=thickness < 0)
        elif action == "delete_faces":
            bmesh.ops.delete(mesh, geom=selected_faces(), context="FACES")
        elif action == "delete_edges":
            bmesh.ops.delete(mesh, geom=selected_edges(), context="EDGES")
        elif action == "delete_vertices":
            bmesh.ops.delete(mesh, geom=selected_vertices(), context="VERTS")
        elif action == "subdivide_edges":
            bmesh.ops.subdivide_edges(mesh, edges=selected_edges(), cuts=request.get("segments", 1), use_grid_fill=True)
        elif action == "loop_cut":
            ring = set(selected_edges())
            pending = list(ring)
            found_quad = False
            while pending:
                seed = pending.pop()
                for face in seed.link_faces:
                    if len(face.verts) != 4:
                        continue
                    found_quad = True
                    opposite = next(edge for edge in face.edges if not any(v in seed.verts for v in edge.verts))
                    if opposite not in ring:
                        ring.add(opposite)
                        pending.append(opposite)
            if not found_quad:
                raise ValueError("Select an edge crossing a strip of quads")
            bmesh.ops.subdivide_edges(mesh, edges=sorted(ring, key=lambda edge: edge.index),
                                      cuts=request.get("segments", 1), use_grid_fill=True)
        elif action == "bridge_edges":
            rim = [edge for edge in selected_edges() if edge.is_boundary]
            if not bmesh.ops.bridge_loops(mesh, edges=rim, use_pairs=True,
                                          twist_offset=request.get("twist", 0))["faces"]:
                raise ValueError("Select two compatible boundary loops to bridge")
        elif action == "fill_holes":
            edges = selected_edges() if "edges" in request else list(mesh.edges)
            rim = [edge for edge in edges if edge.is_boundary]
            if not bmesh.ops.holes_fill(mesh, edges=rim, sides=request.get("sides", 0))["faces"]:
                raise ValueError("No closed boundary matched the fill settings")
        elif action == "bevel":
            bmesh.ops.bevel(mesh, geom=selected_edges(), offset=value or .05,
                           segments=request.get("segments", 3), affect="EDGES", clamp_overlap=True)
        elif action == "weld":
            vertices = selected_vertices() if "vertices" in request else list(mesh.verts)
            bmesh.ops.remove_doubles(mesh, verts=vertices, dist=value or .001)
        elif action == "smooth":
            vertices = selected_vertices() if "vertices" in request else list(mesh.verts)
            bmesh.ops.smooth_vert(mesh, verts=vertices, factor=min(value or .35, 1), use_axis_x=True,
                                 use_axis_y=True, use_axis_z=True)
        elif action == "recalculate_normals":
            bmesh.ops.recalc_face_normals(mesh, faces=list(mesh.faces))
        elif action == "bisect":
            axis = "xyz".index(request.get("axis", "z"))
            side = request.get("side", "both")
            origin, direction = Vector((0, 0, 0)), Vector((0, 0, 0))
            origin[axis], direction[axis] = request.get("offset", 0), 1
            result = bmesh.ops.bisect_plane(mesh, geom=[*mesh.verts, *mesh.edges, *mesh.faces],
                dist=1e-5, plane_co=origin, plane_no=direction, clear_inner=side == "positive", clear_outer=side == "negative")
            if side != "both" and request.get("cap", True):
                rim = [item for item in result["geom_cut"] if isinstance(item, bmesh.types.BMEdge) and
                       item.is_valid and item.is_boundary]
                if rim:
                    bmesh.ops.holes_fill(mesh, edges=rim)
        mesh.faces.layers.int.remove(face_source)
        mesh.to_mesh(obj.data)
        obj.data.update()
    finally:
        mesh.free()


def editing_polygons(request):
    sizes = request["mesh"].get("face_sizes")
    if sizes is None:
        return False, request
    triangles = set(request.get("faces", ()))
    selected_edges = {tuple(sorted(edge)) for edge in request.get("edges", ())}
    faces, first, offset = [], 0, 0
    if not triangles and not selected_edges:
        return True, request
    indices = np.asarray(request["mesh"]["indices"]).tolist()
    for polygon, size in enumerate(np.asarray(sizes).tolist()):
        width = 2 if size == 4 else 1
        picked = sum(first + i in triangles for i in range(width))
        if 0 < picked < width:
            return False, request
        if size == 4 and tuple(sorted((indices[offset], indices[offset + 2]))) in selected_edges:
            return False, request
        if picked:
            faces.append(polygon)
        first += width
        offset += width * 3
    if any(i >= first for i in triangles):
        raise ValueError("Face selection is out of range")
    return True, dict(request, faces=faces) if triangles else request


def edit_mesh(request):
    clear_scene()
    action = request["method"]
    indexed = {"extrude", "inset", "delete_faces", "delete_edges", "delete_vertices", "subdivide_edges",
               "weld", "smooth", "recalculate_normals", "bridge_edges", "fill_holes", "loop_cut"}
    edge_bevel = action == "bevel" and "edges" in request
    mesh, faces = drop_collapsed(request["mesh"], request.get("faces", ()))
    request = dict(request, mesh=mesh, **({"faces": faces} if "faces" in request else {}))
    use_polygons, request = editing_polygons(request)
    obj = mesh_object(request["mesh"], weld=not edge_bevel and action not in indexed | {"uv"},
                      use_polygons=use_polygons, shading=action != "remesh", keep_winding=action == "decimate")
    select(obj)
    if action in indexed or action == "bisect" or edge_bevel:
        edit_bmesh(obj, action, request)
    elif action == "remesh":
        voxel = request.get("value", 0.04)
        diagonal = sum(d * d for d in obj.dimensions) ** 0.5
        if voxel <= 0 or diagonal / voxel > 420:
            raise ValueError("Voxel resolution exceeds the remesher limit")
        obj.data.remesh_voxel_size = voxel
        bpy.ops.object.voxel_remesh()
    elif action == "uv":
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        options = {}
        if "value" in request:
            if not 1 <= request["value"] <= 89:
                raise ValueError("UV projection angle must be between 1 and 89 degrees")
            options["angle_limit"] = math.radians(request["value"])
        bpy.ops.uv.smart_project(island_margin=request.get("uv_margin", 0.025), **options)
        bpy.ops.object.mode_set(mode="OBJECT")
    elif action == "bevel":
        modifier = obj.modifiers.new("Bevel", "BEVEL")
        modifier.width = request.get("value", 0.05)
        modifier.segments = request.get("segments", 3)
        modifier.limit_method = "ANGLE"
    elif action == "decimate":
        modifier = obj.modifiers.new("Decimate", "DECIMATE")
        modifier.ratio = request.get("value", 0.5)
    elif action == "solidify":
        modifier = obj.modifiers.new("Solidify", "SOLIDIFY")
        modifier.thickness = request.get("value", .06)
        modifier.offset = -1
        modifier.use_even_offset = True
    elif action == "mirror":
        modifier = obj.modifiers.new("Mirror", "MIRROR")
        axis = "xyz".index(request.get("axis", "x"))
        modifier.use_axis = [i == axis for i in range(3)]
        modifier.use_bisect_axis = [i == axis for i in range(3)]
    elif action == "subdivision":
        levels = request.get("value", 1)
        if levels not in (1, 2, 3) or len(obj.data.polygons) * 4 ** int(levels) > 500000:
            raise ValueError("Subdivision exceeds the modifier limit")
        modifier = obj.modifiers.new("Catmull-Clark", "SUBSURF")
        modifier.levels = int(levels)
    elif action in {"union", "cut", "intersect"}:
        target = mesh_object(request["operand"], weld=True, shading=True)
        modifier = obj.modifiers.new("Boolean", "BOOLEAN")
        modifier.operation = {"union": "UNION", "cut": "DIFFERENCE", "intersect": "INTERSECT"}[action]
        modifier.solver = "EXACT"
        modifier.object = target
    else:
        raise ValueError("Unknown Blender mesh operation")
    if action == "uv" and "normals" in request["mesh"]:
        shading = {"normals": np.asarray(request["mesh"]["normals"], dtype=np.float32)}
    else:
        # A bevel with several segments and a subdivision are meant to look round.
        rounded = action == "bevel" and request.get("segments", 3) > 1
        shading = {"edge_limit": 180 if action in ("subdivision", "remesh") else 60 if rounded else 30}
    result = extract(obj, use_uv=action != "remesh", **shading)
    if not result:
        raise ValueError("Operation produced an empty mesh")
    return result


def auto_retopology(request):
    clear_scene()
    obj = mesh_object(request["mesh"], weld=True, use_polygons=True)
    select(obj)
    result = bpy.ops.object.quadriflow_remesh(target_faces=request.get("faces", 2000),
                use_mesh_symmetry=request.get("symmetry", True), use_preserve_sharp=request.get("preserve_sharp", False),
                use_preserve_boundary=request.get("preserve_boundary", True), smooth_normals=True)
    if "FINISHED" not in result:
        raise ValueError("QuadriFlow could not remesh this surface. Use a manifold target.")
    entry = extract(obj, use_uv=False, edge_limit=180)
    if not entry or 4 not in entry.get("face_sizes", ()):
        raise ValueError("QuadriFlow did not produce a quad mesh")
    return entry


def load_arrays(value, binary):
    """Resolve {"$array": [type, offset, rows, columns]}, see workers.cpp."""
    if isinstance(value, dict):
        if "$array" in value:
            kind, offset, rows, columns = value["$array"]
            array = np.frombuffer(binary, dtype=kind, count=rows * columns, offset=offset)
            return array.reshape(rows, columns) if columns > 1 else array
        return {key: load_arrays(item, binary) for key, item in value.items()}
    if isinstance(value, list) and value and isinstance(value[0], (dict, list)):
        return [load_arrays(item, binary) for item in value]
    return value


def store_arrays(value, binary):
    if isinstance(value, np.ndarray):
        array = np.ascontiguousarray(value, dtype="<f4" if value.dtype.kind == "f" else "<u4")
        if array.dtype.kind == "f" and not np.isfinite(array).all():
            raise ValueError("The mesh contains invalid coordinates")
        offset = len(binary)
        binary += array.tobytes()
        return {"$array": [array.dtype.str, offset, len(array), array.shape[1] if array.ndim > 1 else 1]}
    if isinstance(value, dict):
        return {key: store_arrays(item, binary) for key, item in value.items()}
    if isinstance(value, (list, tuple)) and value and isinstance(value[0], (dict, list, tuple, np.ndarray)):
        return [store_arrays(item, binary) for item in value]
    return value


def run(source, target, staging=None):
    """Execute one request. Return the size of its arrays."""
    warnings.clear()
    source_weights.clear()
    binary, loaded = bytearray(), 0
    try:
        arrays = source.with_suffix(".bin")
        data = arrays.read_bytes() if arrays.exists() else b""
        loaded = len(data)
        request = load_arrays(json.loads(source.read_text(encoding="utf-8")), data)
        if staging:
            request["staging"] = str(staging)
        actions = {"import": import_scene, "export": export_scene, "edit": edit_mesh, "retopology": auto_retopology}
        response = {"result": store_arrays(actions[request["action"]](request), binary)}
    except Exception as error:
        response = {"error": f"{type(error).__name__}: {error}"}
    if "error" not in response:
        target.with_suffix(".bin").write_bytes(binary)
    target.write_text(json.dumps(response, allow_nan=False, separators=(",", ":")), encoding="utf-8")
    return loaded + len(binary)


def serve():
    """Run one job per line. MeshShade keeps this process for a short time, see workers.cpp."""
    for line in sys.stdin.buffer:
        job = json.loads(line)
        size = run(Path(job["request"]), Path(job["result"]), job.get("staging"))
        leave = size > 128 * 1024 * 1024
        sys.stdout.flush()
        os.write(1, b"\nMeshShadeResult " + (b"exit" if leave else b"done") + b"\n")
        if leave:
            return
        # Load the factory scene after replying: the next job starts like a new process.
        bpy.ops.wm.read_homefile(use_factory_startup=True)


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:]
    if arguments == ["--serve"]:
        serve()
    else:
        run(*(Path(arg) for arg in arguments))
