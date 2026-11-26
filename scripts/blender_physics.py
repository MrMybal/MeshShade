# SPDX-License-Identifier: GPL-3.0-or-later
"""Bake MeshShade actors with Blender physics and export bounded frame tracks."""

import json
import math
from pathlib import Path
from random import Random
import sys
from tempfile import TemporaryDirectory

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree


SHAPES = {"convex": "CONVEX_HULL", "box": "BOX", "sphere": "SPHERE", "mesh": "MESH"}
JOINTS = {"fixed": "FIXED", "hinge": "HINGE", "point": "POINT", "spring": "GENERIC_SPRING"}


def mesh_object(actor):
    mesh = bpy.data.meshes.new(actor["name"])
    # Blender's solvers need connected geometry across the UV seams of the input.
    vertices, mapping, welded = [], [], {}
    original = actor["positions"]
    center = Vector((0, 0, 0))
    if actor["body"]["kind"] in {"rigid", "collider"}:
        center = Vector([(min(p[i] for p in original) + max(p[i] for p in original)) * .5 for i in range(3)])
    for point in original:
        key = tuple(round(x, 6) for x in point)
        if key not in welded:
            welded[key] = len(vertices)
            vertices.append(Vector(point) - center)
        mapping.append(welded[key])
    indices = actor["indices"]
    faces = []
    for offset in range(0, len(indices), 3):
        face = tuple(mapping[indices[i]] for i in range(offset, offset + 3))
        if len(set(face)) == 3:
            faces.append(face)
    if not faces:
        raise ValueError(f"{actor['name']}: the simulator needs faces")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new(actor["name"], mesh)
    bpy.context.collection.objects.link(obj)
    obj.location = Vector(actor["position"]) + center
    return obj, mapping, center


def pin_group(obj, mode):
    if mode == "none":
        return ""
    points = obj.data.vertices
    low_x = min(v.co.x for v in points)
    high_x = max(v.co.x for v in points)
    axis = 2 if mode == "top_z" else 1
    high = max(v.co[axis] for v in points)
    low = min(v.co[axis] for v in points)
    margin = max((high - low) * .024, .00001)
    ids = [v.index for v in points if v.co[axis] >= high - margin and
           (mode != "corners" or min(v.co.x - low_x, high_x - v.co.x) < max((high_x - low_x) * .024, .00001))]
    group = obj.vertex_groups.new(name="MeshShade pins")
    group.add(ids, 1.0, "REPLACE")
    return group.name


def add_physics(obj, body, frames, steps):
    kind = body["kind"]
    margin = body.get("margin", .015)
    if kind in {"rigid", "collider"}:
        bpy.context.view_layer.objects.active = obj
        bpy.ops.rigidbody.object_add(type="PASSIVE" if kind == "collider" else "ACTIVE")
        rigid = obj.rigid_body
        rigid.collision_shape = SHAPES[body.get("shape", "mesh" if kind == "collider" else "convex")]
        rigid.mass = body.get("mass", 1)
        rigid.friction = body.get("friction", .5)
        rigid.restitution = body.get("bounce", .2)
        rigid.linear_damping = rigid.angular_damping = body.get("damping", .075)
        rigid.use_margin = True
        rigid.collision_margin = margin
        obj.modifiers.new("Surface collider", "COLLISION")
        obj.collision.thickness_outer = margin
        obj.collision.damping = body.get("damping", .075)
    elif kind == "cloth":
        cloth = obj.modifiers.new("Cloth", "CLOTH")
        cloth.point_cache.frame_end = frames
        settings = cloth.settings
        settings.quality = min(max(steps, 4), 25)
        settings.mass = body.get("mass", .3)
        settings.air_damping = 1 + body.get("damping", .075) * 8
        strength = body.get("stiffness", .5)
        settings.tension_stiffness = 4 + 55 * strength
        settings.compression_stiffness = 4 + 55 * strength
        settings.shear_stiffness = 3 + 30 * strength
        settings.bending_stiffness = .1 + 3 * strength
        settings.vertex_group_mass = pin_group(obj, body.get("pin", "none"))
        pressure = body.get("pressure", 0)
        if pressure > 0:
            settings.use_pressure = True
            settings.uniform_pressure_force = pressure
        cloth.collision_settings.use_self_collision = body.get("self_collision", False)
        cloth.collision_settings.distance_min = margin
        cloth.collision_settings.self_distance_min = margin
    elif kind == "soft":
        soft = obj.modifiers.new("Soft body", "SOFT_BODY")
        soft.point_cache.frame_end = frames
        settings = obj.soft_body
        settings.mass = body.get("mass", .5)
        settings.speed = 1
        settings.friction = body.get("damping", .075) * 20
        settings.use_edges = True
        settings.use_stiff_quads = True
        settings.pull = settings.push = min(body.get("stiffness", .6), .999)
        settings.damping = body.get("damping", .075) * 20
        settings.use_self_collision = body.get("self_collision", False)
        pins = pin_group(obj, body.get("pin", "none"))
        settings.use_goal = bool(pins)
        settings.vertex_group_goal = pins
        settings.goal_default = 0
        settings.goal_spring = .999


def add_joint(obj, target, kind):
    joint_obj = bpy.data.objects.new("MeshShade joint", None)
    bpy.context.collection.objects.link(joint_obj)
    joint_obj.location = obj.location
    bpy.context.view_layer.objects.active = joint_obj
    bpy.ops.rigidbody.constraint_add(type=JOINTS[kind])
    joint = joint_obj.rigid_body_constraint
    joint.object1, joint.object2 = obj, target
    joint.disable_collisions = True
    if kind == "spring":
        for axis in "xyz":
            setattr(joint, "use_spring_" + axis, True)
            setattr(joint, "spring_stiffness_" + axis, 18)
            setattr(joint, "spring_damping_" + axis, .5)


class Particles:
    def __init__(self, actor, frames):
        self.actor = actor
        self.origin = Vector(actor["position"])
        self.vertices = actor["positions"]
        self.positions, self.velocities = [], []
        self.random = Random(actor["id"])
        self.body = actor["body"]
        self.count = self.body.get("particle_count", 160)
        self.frames = frames

    def step(self, frame, dt, gravity, wind, bvh):
        want = math.ceil(self.count * min(frame / max(1, self.frames * .65), 1))
        speed = self.body.get("particle_speed", 3)
        spread = self.body.get("particle_spread", .4)
        while len(self.positions) < want:
            position = self.origin + Vector(self.random.choice(self.vertices))
            direction = Vector((self.random.uniform(-spread, spread), self.random.uniform(-spread, spread),
                                self.random.uniform(.7, 1.3))).normalized()
            self.positions.append(position)
            self.velocities.append(direction * speed)
        if frame > 1:
            for step in range(4):
                for i, (position, velocity) in enumerate(zip(self.positions, self.velocities)):
                    velocity = (velocity + (gravity + wind * .025) * (dt / 4)) * (1 - self.body.get("damping", .075) * dt / 4)
                    motion = velocity * (dt / 4)
                    distance = motion.length
                    if bvh and distance > 1e-7:
                        hit, normal, _, _ = bvh.ray_cast(position, motion / distance, distance + .0001)
                        if hit is not None:
                            if normal.dot(velocity) > 0:
                                normal.negate()
                            normal_speed = normal * normal.dot(velocity)
                            tangent = velocity - normal_speed
                            velocity = tangent * (1 - self.body.get("friction", .5)) - normal_speed * self.body.get("bounce", .35)
                            position = hit + normal * .001
                            motion = Vector((0, 0, 0))
                    self.velocities[i] = velocity
                    self.positions[i] = position + motion
        return {"positions": [tidy(p - self.origin) for p in self.positions]}


def collider_bvh(actors, objects):
    points, faces = [], []
    for actor in actors:
        if actor["body"]["kind"] != "collider":
            continue
        obj = objects[actor["id"]][0]
        start = len(points)
        points.extend(obj.matrix_world @ v.co for v in obj.data.vertices)
        faces.extend(tuple(start + index for index in polygon.vertices) for polygon in obj.data.polygons)
    return BVHTree.FromPolygons(points, faces, all_triangles=True) if faces else None


def tidy(vector):
    return tuple(round(value, 6) for value in vector)


def fluid_domain(actors, objects, frames, cache):
    domain_actor = next((actor for actor in actors if actor["body"]["kind"] == "fluid_domain"), None)
    if domain_actor is None:
        return None
    if not bpy.app.build_options.fluid:
        raise ValueError("This Blender build has no Mantaflow support")
    domain = objects[domain_actor["id"]][0]
    options = domain_actor["body"]
    simulation = options.get("fluid_type", "liquid")
    liquid = simulation == "liquid"
    for actor in actors:
        body = actor["body"]
        if body["kind"] == "fluid_source":
            if body.get("fluid_type", "liquid") != simulation:
                raise ValueError(f"{actor['name']}: the source type must match the domain")
            mod = objects[actor["id"]][0].modifiers.new("MeshShade fluid source", "FLUID")
            mod.fluid_type = "FLOW"
            flow = mod.flow_settings
            flow.flow_type = {"liquid": "LIQUID", "smoke": "SMOKE", "fire": "BOTH"}[simulation]
            flow.flow_behavior = "INFLOW" if body.get("fluid_inflow", not liquid) else "GEOMETRY"
            if not liquid:
                flow.density = body.get("fluid_density", .85)
                flow.temperature = body.get("fluid_temperature", 1)
        elif body["kind"] == "collider":
            mod = objects[actor["id"]][0].modifiers.new("MeshShade fluid obstacle", "FLUID")
            mod.fluid_type = "EFFECTOR"
            mod.effector_settings.surface_distance = body.get("margin", .015)
    modifier = domain.modifiers.new("MeshShade fluid domain", "FLUID")
    modifier.fluid_type = "DOMAIN"
    settings = modifier.domain_settings
    settings.domain_type = "LIQUID" if liquid else "GAS"
    settings.resolution_max = options.get("fluid_resolution", 24)
    settings.cache_type = "ALL"
    settings.cache_frame_start, settings.cache_frame_end = 1, frames
    settings.cache_directory = str(Path(cache).resolve())
    settings.use_mesh = liquid
    if liquid:
        settings.mesh_scale = 1
        settings.cache_mesh_format = "BOBJECT"
    else:
        settings.use_adaptive_domain = False
    bpy.context.view_layer.objects.active = domain
    bpy.context.scene.frame_set(1)
    if "FINISHED" not in bpy.ops.fluid.bake_all():
        raise ValueError("Mantaflow did not complete the requested bake")
    bounds = np.array([v.co[:] for v in domain.data.vertices], dtype=np.float64)
    return liquid, simulation, bounds.min(axis=0), bounds.max(axis=0), options.get("fluid_threshold", .18)


CORNERS = [(x, y, z) for x in range(2) for y in range(2) for z in range(2)]
EDGES = [(a, b) for a in CORNERS for b in CORNERS if sum(abs(x - y) for x, y in zip(a, b)) == 1 and a < b]


def gas_surface(settings, simulation, low, high, threshold):
    shape = tuple(settings.domain_resolution)
    density = np.asarray(settings.density_grid[:], dtype=np.float32)
    if not density.size or density.size != math.prod(shape):
        return {"positions": [], "triangles": []}
    if simulation == "fire" and len(settings.flame_grid) == density.size:
        density = np.maximum(density, np.asarray(settings.flame_grid[:], dtype=np.float32))
    grid = np.pad(density.reshape(shape[::-1]).transpose(2, 1, 0), 1)
    solid = grid >= threshold
    mixed_count = np.zeros(tuple(np.asarray(grid.shape) - 1), dtype=np.int8)
    for x, y, z in CORNERS:
        mixed_count += solid[x:x+grid.shape[0]-1, y:y+grid.shape[1]-1, z:z+grid.shape[2]-1]
    active = np.argwhere((mixed_count > 0) & (mixed_count < 8))
    if not len(active):
        return {"positions": [], "triangles": []}
    coordinates = np.zeros((len(active), 3), dtype=np.float64)
    counts = np.zeros(len(active), dtype=np.int8)
    for a, b in EDGES:
        first, second = active + a, active + b
        da, db = grid[tuple(first.T)], grid[tuple(second.T)]
        mask = (da >= threshold) != (db >= threshold)
        fraction = (threshold - da[mask]) / (db[mask] - da[mask])
        coordinates[mask] += first[mask] + (np.asarray(b) - a) * fraction[:, None]
        counts[mask] += 1
    points = low + ((coordinates / counts[:, None] - .5) / np.asarray(shape)) * (high - low)
    vertices = np.full(mixed_count.shape, -1, dtype=np.int32)
    vertices[tuple(active.T)] = np.arange(len(active), dtype=np.int32)
    triangles = []
    for axis in range(3):
        start = [slice(None)] * 3
        end = list(start)
        start[axis], end[axis] = slice(0, -1), slice(1, None)
        for i, j, k in np.argwhere(solid[tuple(start)] != solid[tuple(end)]):
            base = [i, j, k]
            u, v = (axis + 1) % 3, (axis + 2) % 3
            if base[u] < 1 or base[v] < 1 or base[u] >= vertices.shape[u] or base[v] >= vertices.shape[v]:
                continue
            indices = []
            for du, dv in ((-1, -1), (0, -1), (0, 0), (-1, 0)):
                cell = base.copy()
                cell[u] += du
                cell[v] += dv
                indices.append(int(vertices[tuple(cell)]))
            if min(indices) < 0:
                continue
            if not solid[i, j, k]:
                indices.reverse()
            a, b, c, d = indices
            triangles.extend((a, b, c, a, c, d))
    return {"positions": points.round(6).tolist(), "triangles": triangles}


def fluid_sample(evaluated, data):
    liquid, simulation, low, high, threshold = data
    if not liquid:
        settings = evaluated.modifiers["MeshShade fluid domain"].domain_settings
        return gas_surface(settings, simulation, low, high, threshold)
    mesh = evaluated.data
    mesh.calc_loop_triangles()
    if not mesh.loop_triangles:
        return {"positions": [], "triangles": []}
    return {"positions": [tidy(v.co) for v in mesh.vertices],
            "triangles": [index for tri in mesh.loop_triangles for index in tri.vertices]}


def simulate(request, cache):
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    scene = bpy.context.scene
    frames, fps, steps = request["frames"], request["fps"], request["substeps"]
    gravity, wind = Vector(request["gravity"]), Vector(request["wind"])
    scene.frame_start, scene.frame_end = 1, frames
    scene.gravity = gravity
    scene.render.fps = fps
    objects, particles, tracks = {}, {}, []
    actors = request["actors"]
    for actor in actors:
        kind, identifier = actor["body"]["kind"], actor["id"]
        if kind == "particles":
            particles[identifier] = Particles(actor, frames)
            continue
        created = mesh_object(actor)
        objects[identifier] = created
        add_physics(created[0], actor["body"], frames, steps)
    world = scene.rigidbody_world
    if world:
        world.substeps_per_frame = steps
        world.solver_iterations = request["iterations"]
        world.point_cache.frame_start, world.point_cache.frame_end = 1, frames
    for actor in actors:
        body = actor["body"]
        if body["kind"] == "rigid" and body.get("joint_target"):
            target = objects.get(body["joint_target"])
            if not target or not target[0].rigid_body or actor["id"] == body["joint_target"]:
                raise ValueError(f"{actor['name']}: choose a different rigid body or a collider for the joint")
            add_joint(objects[actor["id"]][0], target[0], body.get("joint", "fixed"))
    if wind.length > 0:
        bpy.ops.object.effector_add(type="WIND", rotation=wind.to_track_quat("Z", "Y").to_euler())
        bpy.context.object.field.strength = wind.length
    fluid = fluid_domain(actors, objects, frames, cache)
    scene.frame_set(1)
    bvh = collider_bvh(actors, objects)
    for actor in actors:
        kind = actor["body"]["kind"]
        if kind not in {"collider", "fluid_source"}:
            tracks.append({"id": actor["id"], "kind": kind, "samples": []})
    point_count = 0
    for frame in range(1, frames + 1):
        scene.frame_set(frame)
        graph = bpy.context.evaluated_depsgraph_get()
        for track in tracks:
            identifier, kind = track["id"], track["kind"]
            if kind == "particles":
                sample = particles[identifier].step(frame, 1 / fps, gravity, wind, bvh)
            else:
                obj, mapping, pivot = objects[identifier]
                evaluated = obj.evaluated_get(graph)
                if kind == "rigid":
                    rotation = evaluated.matrix_world.to_quaternion().normalized()
                    sample = {"position": tidy(evaluated.matrix_world.translation - rotation @ pivot),
                              "rotation": tidy(rotation)}
                elif kind == "fluid_domain":
                    sample = fluid_sample(evaluated, fluid)
                else:
                    vertices = evaluated.data.vertices
                    if len(vertices) != len(obj.data.vertices):
                        raise ValueError(f"{obj.name}: a solver changed the input topology")
                    coordinates = [tidy(v.co) for v in vertices]
                    sample = {"positions": [coordinates[i] for i in mapping]}
            point_count += len(sample.get("positions", ()))
            if point_count > 500_000:
                raise ValueError("Simulation exceeded the vertex cache budget. Reduce range or fluid resolution.")
            track["samples"].append(sample)
    return {"fps": fps, "frames": frames, "tracks": tracks,
            "settings": {key: request[key] for key in ("gravity", "wind", "substeps", "iterations")}}


def main():
    source, destination = map(Path, sys.argv[sys.argv.index("--") + 1:])
    try:
        with TemporaryDirectory(prefix="meshshade-fluid-") as cache:
            result = {"result": simulate(json.loads(source.read_text(encoding="utf-8")), cache)}
    except Exception as error:
        result = {"error": f"{type(error).__name__}: {error}"}
    destination.write_text(json.dumps(result, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


if __name__ == "__main__":
    main()
