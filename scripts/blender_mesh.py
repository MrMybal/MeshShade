# SPDX-License-Identifier: GPL-3.0-or-later
"""Bridge process called by MeshShade with Blender's bundled Python."""

import json
import sys
from pathlib import Path

import bpy


def evaluate_scene():
    depsgraph = bpy.context.evaluated_depsgraph_get()
    unit = bpy.context.scene.unit_settings.scale_length
    for source in bpy.context.scene.objects:
        if source.type != "MESH":
            continue
        obj = source.evaluated_get(depsgraph)
        mesh = obj.to_mesh()
        try:
            mesh.calc_loop_triangles()
            if not mesh.loop_triangles:
                continue
            if len(mesh.vertices) > 3_000_000 or len(mesh.loop_triangles) > 1_000_000:
                raise ValueError(f"Mesh exceeds the import limit: {source.name}")
            linear = obj.matrix_world.to_3x3()
            reverse = linear.determinant() < 0
            faces = (tuple(triangle.vertices) for triangle in mesh.loop_triangles)
            entry = {
                "name": source.name,
                "position": tuple(obj.matrix_world.translation * unit),
                "positions": [tuple((linear @ v.co) * unit) for v in mesh.vertices],
                "indices": [i for face in faces for i in (face[::-1] if reverse else face)],
            }
            if mesh.materials:
                materials = [{"name": mat.name, "color": tuple(mat.diffuse_color[:3]),
                              "roughness": mat.roughness, "metallic": mat.metallic} if mat else
                             {"color": (0.8, 0.8, 0.8), "roughness": 0.5, "metallic": 0}
                             for mat in mesh.materials]
                entry["material"] = materials[0]
                if len(materials) > 1:
                    entry["extra_materials"] = materials[1:]
                    entry["face_materials"] = [triangle.material_index for triangle in mesh.loop_triangles]
            yield entry
        finally:
            obj.to_mesh_clear()


if __name__ == "__main__":
    path = Path(sys.argv[sys.argv.index("--") + 1])
    with path.open("w", encoding="utf-8") as output:
        output.write("[")
        for index, mesh_object in enumerate(evaluate_scene()):
            if index >= 512:
                raise ValueError("Scene exceeds the object import limit")
            if index:
                output.write(",")
            json.dump(mesh_object, output, allow_nan=False, separators=(",", ":"))
            if output.tell() > 1024 * 1024 * 1024:
                raise ValueError("Scene exceeds the file size limit")
        output.write("]")
