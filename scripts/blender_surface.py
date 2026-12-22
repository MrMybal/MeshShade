# SPDX-License-Identifier: GPL-3.0-or-later
"""Array access and shading for the Blender worker."""

import math

import bpy
import numpy as np

# The angle between two polygons before an edit. New edges start at zero.
EDGE_ANGLE = "MeshShadeEdgeAngle"


def read(collection, field, columns=1, dtype=np.float32):
    values = np.empty(len(collection) * columns, dtype=dtype)
    collection.foreach_get(field, values)
    return values.reshape(-1, columns) if columns > 1 else values


def first_unique(columns):
    """Number identical rows by first occurrence. Return the rows to keep and the number of each row."""
    rows = np.column_stack([np.ascontiguousarray(c).view(np.uint32).reshape(len(c), -1) for c in columns])
    code = np.full(len(rows), 0x9E3779B97F4A7C15, dtype=np.uint64)
    for column in rows.T:
        code = (code ^ column) * np.uint64(0xFF51AFD7ED558CCD)
        code ^= code >> np.uint64(32)
    _, first, inverse = np.unique(code, return_index=True, return_inverse=True)
    if not np.array_equal(rows, rows[first[inverse]]):  # Two rows with the same hash.
        _, first, inverse = np.unique(rows, axis=0, return_index=True, return_inverse=True)
        inverse = inverse.reshape(-1)
    order = np.argsort(first)
    number = np.empty(len(order), dtype=np.int64)
    number[order] = np.arange(len(order))
    return first[order], number[inverse]


def unit(vectors, fallback=None):
    vectors = np.asarray(vectors, dtype=np.float64)
    length = np.linalg.norm(vectors, axis=1, keepdims=True)
    valid = length[:, 0] > 1e-30
    result = np.zeros_like(vectors)
    result[valid] = vectors[valid] / length[valid]
    result[~valid] = (0, 0, 1) if fallback is None else fallback[~valid]
    return result


def angle_between(a, b):
    return np.arccos(np.clip((a * b).sum(axis=1), -1, 1))


class Corners:
    """Polygon corners, each owning the edge to the next one."""
    def __init__(self, mesh):
        self.vertex = read(mesh.loops, "vertex_index", dtype=np.int32)
        self.edge = read(mesh.loops, "edge_index", dtype=np.int32)
        start = read(mesh.polygons, "loop_start", dtype=np.int32)
        total = read(mesh.polygons, "loop_total", dtype=np.int32)
        count = len(self.vertex)
        self.polygon = np.zeros(count, dtype=np.int64)
        self.polygon[start] = 1
        self.polygon = np.cumsum(self.polygon) - 1
        self.next = np.arange(count) + 1
        self.next[start + total - 1] = start
        self.normals = read(mesh.polygons, "normal", 3)[self.polygon]


def edge_pairs(keys):
    """Pair the two corners of every regular edge. Also return the corners around other shared edges."""
    order = np.argsort(keys, kind="stable")
    ordered = keys[order]
    start = np.flatnonzero(np.r_[True, ordered[1:] != ordered[:-1]]) if len(keys) else np.empty(0, np.int64)
    size = np.diff(np.r_[start, len(keys)])
    pairs = start[size == 2]
    irregular = order[np.repeat(size > 2, size)]
    return order[pairs], order[pairs + 1], irregular


def record_shading(mesh, normals):
    """Mark the hard edges of a mesh from one normal per corner.

    Vertices are split along UV seams too, so compare the normals on both sides.
    """
    if not mesh.polygons:
        return
    corners = Corners(mesh)
    positions = read(mesh.vertices, "co", 3) + 0.0
    _, place = first_unique([positions])
    begin, end = place[corners.vertex], place[corners.vertex[corners.next]]
    a, b, irregular = edge_pairs((np.minimum(begin, end) << 32) | np.maximum(begin, end))
    at = unit(normals)
    opposite = begin[a] == end[b]
    # The corner of the second polygon at each end of the edge.
    first = np.where(opposite, corners.next[b], b)
    last = np.where(opposite, b, corners.next[b])
    gap = np.maximum(angle_between(at[a], at[first]), angle_between(at[corners.next[a]], at[last]))

    def flat(corner):
        face = corners.normals[corner]
        return np.maximum(angle_between(at[corner], face), angle_between(at[corners.next[corner]], face)) < math.radians(.1)

    # Older primitives and UV edits left a slight difference between both sides of a smooth seam.
    smooth = (gap < math.radians(1)) | ((gap < math.radians(10)) & ~(flat(a) & flat(b)))
    sharp = np.zeros(len(mesh.edges), dtype=bool)
    angle = np.zeros(len(mesh.edges), dtype=np.float32)
    between = angle_between(corners.normals[a], corners.normals[b])
    for side in (a, b):
        sharp[corners.edge[side]] = ~smooth
        angle[corners.edge[side]] = between
    sharp[corners.edge[irregular]] = True
    mesh.edges.foreach_set("use_edge_sharp", sharp)
    mesh.attributes.new(EDGE_ANGLE, "FLOAT", "EDGE").data.foreach_set("value", angle)


def hard_edges(mesh, corners, a, b, limit):
    """Decide which edges are hard after an edit, from their origin and their new angle."""
    edges = corners.edge[a]
    angle = angle_between(corners.normals[a], corners.normals[b])
    layer = mesh.attributes.get(EDGE_ANGLE)
    before = read(layer.data, "value")[edges] if layer is not None else np.zeros(len(edges))
    sharp = read(mesh.edges, "use_edge_sharp", dtype=bool)[edges]
    limit = math.radians(limit + .5)
    # A bevel or a subdivision rounds a hard edge off. An extrusion folds a smooth one.
    softened = sharp & (angle < before - math.radians(20)) & (angle < limit)
    folded = ~sharp & (angle > before + limit)
    return (sharp & ~softened) | folded


def flagged_edges(mesh, corners, a, b):
    sharp = read(mesh.edges, "use_edge_sharp", dtype=bool)[corners.edge[a]]
    smooth = read(mesh.polygons, "use_smooth", dtype=bool)
    return sharp | ~smooth[corners.polygon[a]] | ~smooth[corners.polygon[b]]


def fan_normals(mesh, hard):
    """Corner normals weighted by triangle area, as MeshShade computes them, on each smooth fan.

    hard(mesh, corners, a, b) selects the regular edges that separate two fans.
    """
    corners = Corners(mesh)
    a, b, _ = edge_pairs(corners.edge)
    smooth = ~hard(mesh, corners, a, b)
    a, b = a[smooth], b[smooth]
    opposite = corners.vertex[a] == corners.vertex[corners.next[b]]
    a, b = a[opposite], b[opposite]  # Polygons of opposite winding have no common side.
    left = np.concatenate((a, corners.next[a]))
    right = np.concatenate((corners.next[b], b))
    label = np.arange(len(corners.vertex))
    while True:
        x, y = label[left], label[right]
        if np.array_equal(x, y):
            break
        low = np.minimum(x, y)
        np.minimum.at(label, x, low)
        np.minimum.at(label, y, low)
        while not np.array_equal(label, shorter := label[label]):
            label = shorter
    triangles = read(mesh.loop_triangles, "loops", 3, np.int32)
    points = read(mesh.vertices, "co", 3).astype(np.float64)[corners.vertex[triangles]]
    area = np.cross(points[:, 1] - points[:, 0], points[:, 2] - points[:, 0])
    fans = label[triangles].ravel()
    total = np.column_stack([np.bincount(fans, np.repeat(area[:, i], 3), len(label)) for i in range(3)])
    return unit(total[label], corners.normals).astype(np.float32)


def plain_normals(positions, indices):
    """The normals MeshShade gives to a mesh without authored ones."""
    points = positions.astype(np.float64)[indices.reshape(-1, 3)]
    area = np.cross(points[:, 1] - points[:, 0], points[:, 2] - points[:, 0])
    return unit(np.column_stack([np.bincount(indices, np.repeat(area[:, i], 3), len(positions)) for i in range(3)]))


def needs_normals(positions, indices, normals):
    used = np.zeros(len(positions), dtype=bool)
    used[indices] = True
    angle = angle_between(plain_normals(positions, indices)[used], normals[used].astype(np.float64))
    return bool(len(angle)) and float(angle.max()) > math.radians(.5)
