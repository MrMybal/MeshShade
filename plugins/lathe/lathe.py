# SPDX-License-Identifier: GPL-3.0-or-later
from math import cos, sin, tau


def invoke(tool, arguments, context):
    if tool != "vessel":
        raise ValueError("Unknown lathe operation")
    radius = arguments.get("radius", 0.7)
    height = arguments.get("height", 1.6)
    segments = arguments.get("segments", 72)
    profile = [(0.29, 0), (0.43, 0.035), (0.77, 0.28), (0.92, 0.64), (1, 1),
               (0.91, 1), (0.83, 0.66), (0.67, 0.3), (0.32, 0.13)]
    positions = []
    indices = []
    for r, z in profile:
        for side in range(segments):
            angle = tau * side / segments
            positions.append([radius * r * cos(angle), radius * r * sin(angle), z * height])
    bottom = len(positions)
    positions.extend([[0, 0, 0], [0, 0, 0.13 * height]])
    for side in range(segments):
        following = (side + 1) % segments
        indices.extend((bottom, following, side))
        for ring in range(len(profile) - 1):
            a, b = ring * segments + side, ring * segments + following
            indices.extend((a, b, a + segments, b, b + segments, a + segments))
        last = (len(profile) - 1) * segments
        indices.extend((bottom + 1, last + side, last + following))
    return {"name": "Turned vessel", "positions": positions, "indices": indices}
