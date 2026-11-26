# SPDX-License-Identifier: GPL-3.0-or-later
"""Solve planar sketch constraints in normalized coordinates."""

import math

import numpy as np


ARITY = {
    "fixed": 1, "coincident": 2, "horizontal": 2, "vertical": 2,
    "distance": 2, "radius": 2, "midpoint": 3, "parallel": 4,
    "perpendicular": 4, "equal_length": 4, "angle": 4,
    "on_line": 3, "on_circle": 3, "tangent_line_circle": 4,
}
VECTOR_CONSTRAINTS = {"fixed", "coincident", "midpoint"}
TWO_SEGMENTS = {"parallel", "perpendicular", "angle", "tangent_line_circle"}
MIN_SEGMENT = 1e-12


def finite(value):
    if type(value) not in (int, float) or not math.isfinite(value) or abs(value) > 100000:
        raise ValueError("Invalid sketch coordinate or dimension")
    return float(value)


def point(value):
    if not isinstance(value, list) or len(value) != 2:
        raise ValueError("A sketch point has two coordinates")
    return [finite(v) for v in value]


def evaluate(compiled, values, row_count, differentiate=False):
    """Evaluate residuals and, on demand, their derivatives with respect to each point."""
    points = values.reshape(-1, 2)
    errors = np.empty(row_count)
    jacobian = np.zeros((row_count, values.size)) if differentiate else None
    row = 0
    identity = np.eye(2)

    def emit(residual, *gradients):
        nonlocal row
        height = residual.size if isinstance(residual, np.ndarray) else 1
        errors[row:row + height] = residual
        if differentiate:
            for index, gradient in gradients:
                jacobian[row:row + height, 2 * index:2 * index + 2] += gradient
        row += height

    def direction(delta):
        length = math.hypot(*delta)
        return length, delta / length if length > MIN_SEGMENT else identity[0]

    def perp(vector):
        return np.array([-vector[1], vector[0]])

    for kind, ids, target in compiled:
        a = ids[0]
        if kind == "fixed":
            emit(points[a] - target, (a, identity))
            continue
        b = ids[1]
        u = points[b] - points[a]
        if kind == "coincident":
            emit(u, (a, -identity), (b, identity))
        elif kind in {"horizontal", "vertical"}:
            axis = int(kind == "horizontal")
            emit(u[axis], (a, -identity[axis]), (b, identity[axis]))
        elif kind == "midpoint":
            c = ids[2]
            emit((points[a] + points[b]) * 0.5 - points[c], (a, 0.5 * identity),
                 (b, 0.5 * identity), (c, -identity))
        else:
            lu, forward = direction(u)
            if kind in {"distance", "radius"}:
                emit(lu - target, (a, -forward), (b, forward))
                continue
            c = ids[2]
            if kind == "on_circle":
                radius, radial = direction(points[c] - points[a])
                emit(radius - lu, (a, forward - radial), (b, -forward), (c, radial))
                continue
            if kind in {"on_line", "tangent_line_circle"}:
                w = points[c] - points[a]
                normal = perp(forward)
                distance = float(normal @ w)
                along_line = (-perp(w) - distance * forward) / max(lu, MIN_SEGMENT)
                if kind == "on_line":
                    emit(distance, (a, -along_line - normal), (b, along_line), (c, normal))
                else:
                    d = ids[3]
                    radius, radial = direction(points[d] - points[c])
                    side = -1 if distance < 0 else 1
                    emit(abs(distance) - radius, (a, -side * (along_line + normal)), (b, side * along_line),
                         (c, side * normal + radial), (d, -radial))
                continue
            d = ids[3]
            lv, second = direction(points[d] - points[c])
            if kind == "equal_length":
                emit(lu - lv, (a, -forward), (b, forward), (c, second), (d, -second))
                continue
            cross = float(perp(forward) @ second)
            dot = float(forward @ second)
            derivative = 1.0
            if kind == "parallel":
                error, derivative = cross, dot
            elif kind == "perpendicular":
                error, derivative = dot, -cross
            else:
                angle = math.atan2(cross, dot) - target
                error = math.atan2(math.sin(angle), math.cos(angle))
            first_gradient = -derivative * perp(forward) / max(lu, MIN_SEGMENT)
            second_gradient = derivative * perp(second) / max(lv, MIN_SEGMENT)
            emit(error, (a, -first_gradient), (b, first_gradient), (c, -second_gradient), (d, second_gradient))
    return errors, jacobian


def degenerate(kind, ids, points, limit):
    if kind in TWO_SEGMENTS and np.linalg.norm(points[ids[2]] - points[ids[3]]) <= limit:
        return True
    return ((kind in TWO_SEGMENTS or kind in {"on_line", "on_circle"}) and
            np.linalg.norm(points[ids[0]] - points[ids[1]]) <= limit)


def solve_sketch(sketch):
    raw = sketch["points"]
    if not isinstance(raw, list) or not 2 <= len(raw) <= 128:
        raise ValueError("A sketch must contain 2 to 128 points")
    initial = np.array([point(value) for value in raw], dtype=float)
    constraints = sketch.get("constraints", [])
    if not isinstance(constraints, list) or len(constraints) > 256:
        raise ValueError("A sketch accepts up to 256 constraints")
    origin = initial[0].copy()
    scale = max(float(np.ptp(initial, axis=0).max()), 0.001)
    compiled = []
    length_types = {"distance", "radius"}
    for constraint in constraints:
        kind = constraint["type"]
        indices = constraint.get("points", [])
        if (kind not in ARITY or not isinstance(indices, list) or len(indices) != ARITY[kind]
                or any(type(index) is not int or not 0 <= index < len(initial) for index in indices)):
            raise ValueError(f"Invalid point references in {kind!r} constraint")
        if kind == "fixed":
            target = (np.array(point(constraint["value"])) - origin) / scale
        elif kind in length_types:
            target = finite(constraint["value"]) / scale
            if target <= 0:
                raise ValueError(f"{kind} must be positive")
        elif kind == "angle":
            degrees = finite(constraint["value"])
            if not -180 <= degrees <= 180:
                raise ValueError("The signed angle must be between -180 and 180 degrees")
            target = math.radians(degrees)
        else:
            target = 0.0
        compiled.append((kind, indices, target))
    for kind, indices, _ in compiled:
        if degenerate(kind, indices, initial, scale * 1e-8):
            raise ValueError(f"{kind} needs two nondegenerate sketch segments")
    row_count = sum(2 if kind in VECTOR_CONSTRAINTS else 1 for kind, _, _ in compiled)
    values = ((initial - origin) / scale).ravel()
    residuals, _ = evaluate(compiled, values, row_count)
    damping = 1e-3
    iterations = 0
    if residuals.size:
        for iterations in range(1, 61):
            if float(np.max(np.abs(residuals))) <= 1e-8:
                break
            _, j = evaluate(compiled, values, row_count, differentiate=True)
            u, singular, vt = np.linalg.svd(j, full_matrices=False)
            delta = -(vt.T @ (singular / (singular * singular + damping) * (u.T @ residuals)))
            proposal = values + delta
            candidate, _ = evaluate(compiled, proposal, row_count)
            if float(candidate @ candidate) < float(residuals @ residuals):
                values, residuals = proposal, candidate
                damping = max(1e-12, damping / 4)
            else:
                damping = min(1e12, damping * 8)
            if float(np.linalg.norm(delta)) <= 1e-11:
                break
        _, matrix = evaluate(compiled, values, row_count, differentiate=True)
        rank = int(np.linalg.matrix_rank(matrix, tol=1e-6))
    else:
        rank = 0
    maximum = float(np.max(np.abs(residuals))) if residuals.size else 0.0
    result = values.reshape(-1, 2) * scale + origin
    if not np.all(np.isfinite(result)) or np.max(np.abs(result)) > 100000:
        raise ValueError("Solved sketch is outside the coordinate range")
    degeneracy = any(degenerate(kind, ids, result, scale * 1e-7) for kind, ids, _ in compiled)
    return {
        "points": result.tolist(), "converged": maximum <= 1e-7 and not degeneracy,
        "degrees_of_freedom": int(values.size) - rank, "max_normalized_error": maximum,
        "iterations": iterations,
    }
