# SPDX-License-Identifier: GPL-3.0-or-later
"""MeshShade's access to Blender's BMesh, modifiers, sculpt remesher and format readers."""

import hashlib
import itertools
import json
import math
import os
import re
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from meshshade_exchange import prepare_import, finish_glb, embedded_gltf

import bpy
import bmesh
from mathutils import Matrix, Quaternion, Vector


def clear_scene():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)


def select(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def mesh_object(entry, weld=False, use_polygons=False, glb_slots=None):
    mesh = bpy.data.meshes.new(entry.get("name", "MeshShade Mesh"))
    indices = entry["indices"]
    if use_polygons and entry.get("face_sizes"):
        faces, first = [], 0
        for size in entry["face_sizes"]:
            face = indices[first:first + 3]
            if size == 4:
                face.append(indices[first + 5])
            faces.append(face)
            first += 6 if size == 4 else 3
    else:
        faces = [indices[i:i + 3] for i in range(0, len(indices), 3)]
    mesh.from_pydata(entry["positions"], [], faces)
    mesh.update()
    if "normals" in entry and not weld:
        mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
        mesh.normals_split_custom_set_from_vertices(entry["normals"])
        mesh.update()
    obj = bpy.data.objects.new(entry.get("name", "Mesh"), mesh)
    bpy.context.collection.objects.link(obj)
    obj.location = entry.get("position", (0, 0, 0))
    if "rotation_quaternion" in entry:
        obj.rotation_mode = "QUATERNION"
        obj.rotation_quaternion = entry["rotation_quaternion"]
        obj.scale = entry.get("scale", (1, 1, 1))
    if "uv" in entry:
        layer = mesh.uv_layers.new(name="UVMap")
        for loop in mesh.loops:
            layer.uv[loop.index].vector = entry["uv"][loop.vertex_index]
    if "uv1" in entry:
        layer = mesh.uv_layers.new(name="UVMap.001")
        for loop in mesh.loops:
            layer.uv[loop.index].vector = entry["uv1"][loop.vertex_index]
        mesh.uv_layers.active_index = 0
    if "colors" in entry:
        colors = mesh.color_attributes.new(name="Color", type="FLOAT_COLOR", domain="CORNER")
        colors.data.foreach_set("color", [c for loop in mesh.loops for c in entry["colors"][loop.vertex_index]])
        mesh.color_attributes.active_color = colors
    elif "vertex_wear" in entry:
        colors = mesh.color_attributes.new(name="EdgeWear", type="FLOAT_COLOR", domain="POINT")
        colors.data.foreach_set("color", [c for value in entry["vertex_wear"] for c in (value, 0., 0., 1.)])
        mesh.color_attributes.active_color = colors
    materials = [entry["material"], *entry.get("extra_materials", ())] if "material" in entry else []
    for material in materials:
        if glb_slots is not None:
            surface = bpy.data.materials.new(f"MSlot_{len(glb_slots):08d}")
            glb_slots[surface.name] = material
            mesh.materials.append(surface)
            continue
        surface = bpy.data.materials.new(material.get("name") or entry.get("name", "MeshShade Material"))
        surface.diffuse_color = (*material["color"], 1)
        surface.roughness = material["roughness"]
        surface.metallic = material["metallic"]
        surface.use_nodes = True
        nodes, links = surface.node_tree.nodes, surface.node_tree.links
        principled = nodes.get("Principled BSDF")
        principled.inputs["Base Color"].default_value = surface.diffuse_color
        principled.inputs["Roughness"].default_value = surface.roughness
        principled.inputs["Metallic"].default_value = surface.metallic
        maps = material.get("maps") or {}

        def texture(channel, color_space="Non-Color"):
            node = nodes.new("ShaderNodeTexImage")
            node.image = bpy.data.images.load(maps[channel], check_existing=True)
            node.image.colorspace_settings.name = color_space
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
        if "orm" in maps:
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
        mesh.materials.append(surface)
    if "face_materials" in entry:
        slots = entry["face_materials"]
        if not use_polygons and entry.get("face_sizes"):
            slots = [slot for slot, size in zip(slots, entry["face_sizes"]) for _ in range(size - 2)]
        if len(slots) != len(mesh.polygons):
            raise ValueError("Material assignments do not match polygons")
        # Blender edits need real slots for BMesh and evaluated modifiers to retain the indices.
        if not materials:
            for i in range(max(slots) + 1):
                mesh.materials.append(bpy.data.materials.new(f"Slot {i}"))
        mesh.polygons.foreach_set("material_index", slots)
        mesh.update()
    if weld:
        bm = bmesh.new()
        try:
            bm.from_mesh(mesh)
            bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
            bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
            bm.to_mesh(mesh)
        finally:
            bm.free()
    return obj


def polygon_loops(mesh):
    if not any(poly.loop_total == 4 for poly in mesh.polygons):
        yield from ((tuple(triangle.loops), triangle.material_index) for triangle in mesh.loop_triangles)
        return
    by_polygon = {}
    for triangle in mesh.loop_triangles:
        by_polygon.setdefault(triangle.polygon_index, []).append(tuple(triangle.loops))
    for polygon in mesh.polygons:
        if polygon.loop_total == 4:
            loops = tuple(polygon.loop_indices)
            a, b = by_polygon[polygon.index]
            if loops[0] not in set(a).intersection(b):
                loops = loops[1:] + loops[:1]
            yield loops, polygon.material_index
        else:
            for loops in by_polygon[polygon.index]:
                yield loops, polygon.material_index


def extract(source, use_uv=True, original=False, transform=None, keep_normals=True):
    evaluated = None if original else source.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh = source.data if original else evaluated.to_mesh()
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
        uv = mesh.uv_layers[0] if use_uv and mesh.uv_layers else None
        uv1 = mesh.uv_layers[1] if use_uv and len(mesh.uv_layers) > 1 else None
        colors = mesh.color_attributes.active_color
        secondary, rgba = [], []
        entry = {"name": source.name, "position": tuple(matrix.translation * unit)}
        sizes, indices = [], []
        # Import split normals along with UVs. Keep source indices for rig weights.
        custom = keep_normals and mesh.has_custom_normals and hasattr(mesh, "corner_normals")
        if custom:
            normal_matrix = linear.inverted_safe().transposed()
            normals = []
        split = uv or custom or colors is not None
        if split:
            positions, coordinates, mapped, source_indices = [], [], {}, []
        else:
            positions = [tuple((linear @ vert.co) * unit) for vert in mesh.vertices]
            source_indices = list(range(len(positions)))
        slots = []
        for polygon, slot in polygon_loops(mesh):
            if len(mesh.materials) > 1:
                slots.append(slot)
            loops = (polygon[0], *reversed(polygon[1:])) if reverse else polygon
            face = []
            for index in loops:
                vertex = mesh.loops[index].vertex_index
                if split:
                    texcoord = tuple(uv.uv[index].vector) if uv else None
                    normal = tuple((normal_matrix @ mesh.corner_normals[index].vector).normalized()) if custom else None
                    second = tuple(uv1.uv[index].vector) if uv1 else None
                    color = None
                    if colors is not None:
                        color = tuple(max(0., min(1., c)) for c in
                                      colors.data[index if colors.domain == "CORNER" else vertex].color)
                    key = (vertex, texcoord, normal, second, color)
                    if key not in mapped:
                        mapped[key] = len(positions)
                        positions.append(tuple((linear @ mesh.vertices[vertex].co) * unit))
                        if uv:
                            coordinates.append(texcoord)
                        if custom:
                            normals.append(normal)
                        if second is not None:
                            secondary.append(second)
                        if color is not None:
                            rgba.append(color)
                        source_indices.append(vertex)
                    face.append(mapped[key])
                else:
                    face.append(vertex)
            sizes.append(len(face))
            indices.extend(face[:3])
            if len(face) == 4:
                indices.extend((face[0], face[2], face[3]))
        if custom:
            entry["normals"] = normals
        if uv:
            entry["uv"] = coordinates
        if secondary:
            entry["uv1"] = secondary
        if rgba:
            entry["colors"] = rgba
        if 4 in sizes:
            entry["face_sizes"] = sizes
        entry.update(positions=positions, indices=indices)
        if len(positions) > 0xFFFFFFFF:
            raise ValueError(f"Mesh exceeds the document limit after splitting UV seams: {source.name}")
        if "MeshShadeMorphs" in source.data:
            # Loop order and material primitives can reorder (or split) vertices.
            # Restore the author's index order before remapping weights and morphs.
            order = mesh.attributes.get("_MS_VERTEX") if source.data.get("MeshShadeVertexOrder") else None
            if order is not None:
                original_ids = [int(order.data[v].value) for v in source_indices]
                columns = [k for k in ("positions", "normals", "uv", "uv1", "colors") if k in entry]
                permutation, remap = [], [0] * len(source_indices)
                previous = None
                for i in sorted(range(len(source_indices)), key=original_ids.__getitem__):
                    key = (original_ids[i], *(entry[k][i] for k in columns))
                    if key != previous:
                        permutation.append(i)
                        previous = key
                    remap[i] = len(permutation) - 1
                for k in columns:
                    entry[k] = [entry[k][i] for i in permutation]
                source_indices = [source_indices[i] for i in permutation]
                entry["indices"] = [remap[i] for i in indices]
            names, weights, categories = json.loads(source.data["MeshShadeMorphs"])
            if "MeshShadeWeights" in source:
                weights = json.loads(source["MeshShadeWeights"])
            if len(names) != len(weights):
                raise ValueError("Inconsistent morph weights on glTF node")
            entry["morphs"] = []
            normal_matrix = linear.inverted_safe().transposed()
            # Deltas share the normalization factor of the transformed rest normal.
            lengths = [max(1e-10, (normal_matrix @ v.normal).length) for v in mesh.vertices]

            def offset(layer, index):
                if layer is None:
                    return Vector((0, 0, 0))
                x, y, z = layer.data[index].vector
                return Vector((x, -z, y))

            for k, (name, weight) in enumerate(zip(names, weights)):
                dp = mesh.attributes.get(f"_MS_POSITION_{k}")
                dn = mesh.attributes.get(f"_MS_NORMAL_{k}")
                rows = []
                for i, vertex in enumerate(source_indices):
                    position = (linear @ offset(dp, vertex)) * unit
                    normal = (normal_matrix @ offset(dn, vertex)) / lengths[vertex]
                    if position.length_squared or normal.length_squared:
                        rows.append([i, tuple(position), tuple(normal)])
                entry["morphs"].append({"name": name, "category": categories[k], "weight": weight, "deltas": rows})
        if original:
            entry["_source_indices"] = source_indices
        if mesh.materials:
            materials = [{"name": mat.name, "color": tuple(mat.diffuse_color[:3]),
                          "roughness": mat.roughness, "metallic": mat.metallic} if mat else
                         {"color": (0.8, 0.8, 0.8), "roughness": 0.5, "metallic": 0}
                         for mat in mesh.materials]
            entry["material"] = materials[0]
            if slots:
                entry["extra_materials"] = materials[1:]
                entry["face_materials"] = slots
        return entry
    finally:
        if evaluated is not None:
            evaluated.to_mesh_clear()


def pose_values(matrix, units):
    position, rotation, scale = matrix.decompose()
    if min(scale) < .001 or max(scale) > 1000:
        raise ValueError("Negative, collapsed or oversized scale in an animated transform")
    return {"position": tuple(position * units), "rotation": tuple(math.degrees(v) for v in rotation.to_euler("XYZ")),
            "scale": tuple(scale)}


def motion_ranges(target):
    data = target.animation_data
    if not data:
        return []
    ranges = [tuple(data.action.frame_range)] if data.action else []
    for track in data.nla_tracks:
        if not track.mute:
            ranges.extend((strip.frame_start, strip.frame_end) for strip in track.strips if not strip.mute)
    return ranges


def import_armature(obj, skeleton, units):
    relative = skeleton.matrix_world.inverted_safe() @ obj.matrix_world
    # Preserve the rest surface and loop UVs so sampled poses and weights use the same vertex indices.
    entry = extract(obj, original=True, transform=relative)
    if not entry:
        return None
    bones = list(skeleton.data.bones)
    if not bones or len(bones) > 512:
        raise ValueError("An imported armature must contain between 1 and 512 bones")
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
            influences = sorted(((item.weight, groups[item.group]) for item in obj.data.vertices[index].groups
                                 if item.group in groups and item.weight > 0), reverse=True)[:8]
            total = sum(weight for weight, _ in influences)
            weights.append([value for weight, bone in influences for value in (bone, weight / total)])
        rig["weights"] = weights
    entry["rig"] = rig
    return entry


def sample_import_motion(scene, targets, frames, units, offset):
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
            append(placement, pose_values(evaluated.matrix_world, units), frame)
            for name, track in tracks.items():
                joint = evaluated.pose.bones[name]
                rest = joint.bone.matrix_local
                relative = joint.matrix
                if joint.parent:
                    relative = joint.parent.bone.matrix_local @ joint.parent.matrix.inverted_safe() @ relative
                append(track, pose_values(rest.inverted_safe() @ relative, units), frame)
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
            target, slots, report = prepare_import(path, Path(work), Path(request["image_directory"]))
            result = read_scene(dict(request, path=str(target)))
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
            return result
    result = read_scene(request)
    if kind == ".fbx":
        read_assembly(path, result, bpy.context.scene.objects)
    return result


def read_scene(request):
    path = str(Path(request["path"]).absolute())
    kind = Path(path).suffix.lower()
    if kind == ".blend":
        bpy.ops.wm.open_mainfile(filepath=path, load_ui=False, use_scripts=False)
    else:
        clear_scene()
        readers = {".obj": bpy.ops.wm.obj_import, ".stl": bpy.ops.wm.stl_import,
                   ".ply": bpy.ops.wm.ply_import, ".fbx": bpy.ops.import_scene.fbx,
                   ".gltf": bpy.ops.import_scene.gltf, ".glb": bpy.ops.import_scene.gltf}
        if kind not in readers:
            raise ValueError("Unsupported format. Choose BLEND, GLB, glTF, OBJ, STL, PLY or FBX")
        opts = {"colors_type": "LINEAR"} if kind == ".fbx" else {}
        if "FINISHED" not in readers[kind](filepath=path, **opts):
            raise ValueError("Blender could not import the file")
    scene = bpy.context.scene
    actors = [obj for obj in scene.objects if obj.type == "MESH" and not (kind == ".fbx" and obj.get("MeshShadeUCX"))]
    if not request.get("animation", True):
        return {"objects": [entry for obj in actors if (entry := extract(obj))]}
    driven = [(obj, skeleton) for obj in actors if (skeleton := obj.find_armature())]
    skeletal_meshes = {obj for obj, _ in driven}
    animated_objects = [obj for obj in actors if obj not in skeletal_meshes and motion_ranges(obj)]
    targets = {skeleton for _, skeleton in driven} | set(animated_objects)
    if not targets:
        return {"objects": [entry for obj in actors if (entry := extract(obj))]}
    ranges = [times for target in targets for times in motion_ranges(target)]
    first = math.floor(min(begin for begin, _ in ranges)) if ranges else scene.frame_current
    last = math.ceil(max(end for _, end in ranges)) if ranges else first
    if kind == ".blend" and ranges:
        # The scene preview range may include held frames outside the first and last keyed channels.
        first, last = min(first, scene.frame_start), max(last, scene.frame_end)
    offset = max(0, 1 - first)
    count = sum(1 + (len(target.data.bones) if target.type == "ARMATURE" else 0) for target in targets)
    if last + offset > 2400 or (last - first + 1) * count > 48_000:
        raise ValueError("The imported animation has too many frames or animated tracks")
    units = scene.unit_settings.scale_length
    scene.frame_set(first)
    entries = []
    for obj, skeleton in driven:
        entry = import_armature(obj, skeleton, units)
        if entry:
            entries.append((entry, skeleton))
    for obj in actors:
        if obj not in skeletal_meshes:
            entry = extract(obj, transform=Matrix.Identity(4) if obj in targets else None)
            if entry:
                entries.append((entry, obj))
    samples = sample_import_motion(scene, targets, range(first, last + 1), units, offset)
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
    fps = min(120, max(1, round(scene.render.fps / scene.render.fps_base)))
    result = {"objects": [entry for entry, _ in entries]}
    if ranges:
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
    for entry in request["objects"]:
        obj = mesh_object(entry, use_polygons=True, glb_slots=glb_slots)
        if entry.get("morphs") and gltf:
            if len(obj.data.vertices) > 2**24:
                raise ValueError("Morph exchange exceeds exact float vertex indices")
            layer = obj.data.attributes.new("_MS_VERTEX", "FLOAT", "POINT")
            layer.data.foreach_set("value", list(range(len(obj.data.vertices))))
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
    target = Path(request["path"]).absolute()
    extension = target.suffix.lower()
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
    if gltf:
        if morphs:
            options["export_attributes"] = True
        options["export_all_influences"] = True
        if animated:
            options["export_animation_mode"] = "SCENE"
        if "export_vertex_color" in writer.get_rna_type().properties:
            options["export_vertex_color"] = "ACTIVE"
        options["export_tangents"] = any("uv" in o for o in request["objects"])
    # OBJ may also create a material sidecar. Move it adjacent to the mesh before promotion.
    with tempfile.TemporaryDirectory(prefix=".meshshade-", dir=target.parent) as directory:
        output = Path(directory) / target.name
        if gltf:
            output = output.with_suffix(".glb")
        if "FINISHED" not in writer(filepath=str(output), **options):
            raise ValueError("Blender could not export the scene")
        mtl = output.with_suffix(".mtl")
        if extension == ".obj" and mtl.exists():
            os.replace(mtl, target.with_suffix(".mtl"))
        if gltf:
            report = finish_glb(output, glb_slots, morphs)
            if extension == ".gltf":
                embedded_gltf(output, output.with_suffix(".gltf"))
                output = output.with_suffix(".gltf")
        if modules:
            manifest = target.with_suffix(".meshshade.json")
            data = {"schema": "meshshade.fbx.v1", "units": "metre", "modules": modules,
                    "sha256": hashlib.sha256(output.read_bytes()).hexdigest()}
            staged = output.with_suffix(".meshshade.json")
            staged.write_text(json.dumps(data, indent=2), encoding="utf-8")
            report.update(manifest=str(manifest), sockets=sum(len(m["sockets"]) for m in modules),
                          ucx=sum(len(m["ucx"]) for m in modules))
        os.replace(output, target)
        if modules:
            os.replace(staged, manifest)
    return {"exported": len(request["objects"]), "exchange": report}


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
            result = bmesh.ops.extrude_face_region(mesh, geom=faces, use_keep_orig=False)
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
    if not sizes:
        return False, request
    triangles = set(request.get("faces", ()))
    selected_edges = {tuple(sorted(edge)) for edge in request.get("edges", ())}
    faces, first, offset = [], 0, 0
    indices = request["mesh"]["indices"]
    for polygon, size in enumerate(sizes):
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
    use_polygons, request = editing_polygons(request)
    obj = mesh_object(request["mesh"], weld=not edge_bevel and action not in indexed | {"uv", "decimate"},
                      use_polygons=use_polygons)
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
        target = mesh_object(request["operand"], weld=True)
        modifier = obj.modifiers.new("Boolean", "BOOLEAN")
        modifier.operation = {"union": "UNION", "cut": "DIFFERENCE", "intersect": "INTERSECT"}[action]
        modifier.solver = "EXACT"
        modifier.object = target
    else:
        raise ValueError("Unknown Blender mesh operation")
    result = extract(obj, use_uv=action != "remesh", keep_normals=False)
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
    entry = extract(obj, use_uv=False, keep_normals=False)
    if not entry or 4 not in entry.get("face_sizes", ()):
        raise ValueError("QuadriFlow did not produce a quad mesh")
    return entry


if __name__ == "__main__":
    source, result = (Path(arg) for arg in sys.argv[sys.argv.index("--") + 1:])
    try:
        request = json.loads(source.read_text(encoding="utf-8"))
        actions = {"import": import_scene, "export": export_scene, "edit": edit_mesh, "retopology": auto_retopology}
        response = {"result": actions[request["action"]](request)}
    except Exception as error:
        response = {"error": f"{type(error).__name__}: {error}"}
    result.write_text(json.dumps(response, allow_nan=False, separators=(",", ":")), encoding="utf-8")
