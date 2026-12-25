# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks of a talking head, seating of its eyelids and faces mixed from donors, on a small face made here."""
import math
from pathlib import Path
import struct
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError

# Metres. The face looks towards +Y.
RADIUS, GAP = .0125, .0007
EYES = [(-.032, .09, .06), (.032, .09, .06)]
STEP, BOTTOM = .0008, -.0224


def reject(code, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except MeshShadeError as error:
        assert code in str(error.code), error
        return str(error)
    raise AssertionError("Invalid call succeeded")


def smooth(x, a, b):
    t = min(1, max(0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


class Head:
    """A sheet of skin with three slits. Each slit has a rim and a lining that goes behind the skin."""

    def __init__(self):
        self.points, self.faces, self.lid, self.lip = [], [], {}, {}
        columns, rows = int(.104 / STEP), int(.104 / STEP)
        slits = [(e[0], e[2], .0100, .0046) for e in EYES] + [(0, 0, .022, .00002)]
        line = [round((s[1] - BOTTOM) / STEP) for s in slits]
        grid = {}
        for i in range(columns + 1):
            x = -.052 + i * STEP
            for j in range(rows + 1):
                z = BOTTOM + j * STEP
                sides = [1]
                for k, (cx, cz, wide, tall) in enumerate(slits):
                    if abs(x - cx) >= wide - 1e-9:
                        continue
                    half, reach = tall * (1 - ((x - cx) / wide) ** 2), .016
                    away = z - (line[k] * STEP + BOTTOM)
                    if abs(away) < reach:
                        sides = [-1, 1] if j == line[k] else [1 if away > 0 else -1]
                        z = cz + sides[0] * half + away * (1 - half / reach)
                    if len(sides) == 2:
                        for side in sides:
                            grid[i, j, side] = self.add(x, cz + side * half, k, side)
                if len(sides) == 1:
                    grid[i, j, 0] = self.add(x, z)
        at = lambda i, j, side: grid.get((i, j, side), grid.get((i, j, 0)))
        for i in range(columns):
            for j in range(rows):
                a, b, c, d = at(i, j, 1), at(i + 1, j, 1), at(i + 1, j + 1, -1), at(i, j + 1, -1)
                self.faces += [(a, c, b), (a, d, c)]
        self.skin = len(self.points)
        for k, (cx, cz, wide, tall) in enumerate(slits):
            inside = [i for i in range(columns + 1) if (i, line[k], 1) in grid and abs(-.052 + i * STEP - cx) < wide - 1e-9]
            loop = [at(inside[0] - 1, line[k], 0)] + [grid[i, line[k], -1] for i in inside] + [at(inside[-1] + 1, line[k], 0)] + \
                   [grid[i, line[k], 1] for i in reversed(inside)]
            self.line(loop, k, (cx, cz))
        self.parts = len(self.points)
        self.balls = []
        for centre in EYES:
            first, turns, rings = len(self.points), 48, 24
            for r in range(rings + 1):
                for t in range(turns):
                    a, b = math.pi * r / rings, 2 * math.pi * t / turns
                    self.points.append((centre[0] + RADIUS * math.sin(a) * math.cos(b), centre[1] + RADIUS * math.cos(a),
                                        centre[2] + RADIUS * math.sin(a) * math.sin(b)))
            for r in range(rings):
                for t in range(turns):
                    a, b = first + r * turns + t, first + r * turns + (t + 1) % turns
                    self.faces += [(a, b + turns, b), (a, a + turns, b + turns)] if 0 < r < rings - 1 else \
                        [(a, a + turns, b + turns)] if r == 0 else [(a, a + turns, b)]
            self.balls.append(range(first, len(self.points)))

    def add(self, x, z, slit=None, side=0):
        depth = .0965
        for cx, cy, cz in EYES:
            away = math.hypot(x - cx, z - cz)
            if away < .0145:
                ball = cy + math.sqrt(max(0, (RADIUS + GAP) ** 2 - min(away, .0125) ** 2))
                depth = ball + (depth - ball) * smooth(away, .0105, .0145)
        depth += .003 * math.exp(-(x / .02) ** 2 - (z / .008) ** 2)
        if slit is not None:
            (self.lid if slit < 2 else self.lip)[len(self.points)] = (slit, side)
        self.points.append((x, depth, z))
        return len(self.points) - 1

    def line(self, loop, slit, middle):
        previous = loop
        for ring in range(1, 9):
            row = []
            for v in loop:
                x, y, z = self.points[v]
                if slit < 2:
                    centre = EYES[slit]
                    d = [p - c for p, c in zip((x, y, z), centre)]
                    size = math.sqrt(sum(q * q for q in d))
                    # The rim goes straight in, then the lining spreads under the eyeball.
                    out = max(1e-9, math.hypot(d[0], d[2]))
                    spread = .0012 * max(0, ring - 3)
                    d[0] += d[0] / out * spread
                    d[2] += d[2] / out * spread
                    deep = size - .0008 * min(ring, 3)
                    size = math.sqrt(sum(q * q for q in d))
                    point = tuple(c + q / size * deep for c, q in zip(centre, d))
                else:
                    point = (x, y - .0015 * ring, z + math.copysign(.0006 * ring, z) * max(0, 1 - (x / .022) ** 2))
                side = self.lid.get(v) or self.lip.get(v)
                if side:
                    (self.lid if slit < 2 else self.lip)[len(self.points)] = side
                self.points.append(point)
                row.append(len(self.points) - 1)
            n = len(loop)
            for i in range(n):
                a, b, c, d = previous[i], previous[(i + 1) % n], row[(i + 1) % n], row[i]
                self.faces += [(a, c, b), (a, d, c)]
            previous = row

    def blink(self, eye, left=0.):
        """The upper lid turns around the eyeball. Left keeps a part of the opening."""
        centre, moves = EYES[eye], {}
        for v, (x, y, z) in enumerate(self.points[:self.parts]):
            dx, dy, dz = x - centre[0], y - centre[1], z - centre[2]
            if abs(dx) >= .0100 or abs(dz) > .016 or self.lid.get(v, (eye, 1)) != (eye, 1) or dy < 0:
                continue
            half = .0046 * (1 - (dx / .0100) ** 2)
            if v not in self.lid and dz < half - 1e-6:
                continue
            edge = math.sqrt(max(1e-9, (RADIUS + GAP) ** 2 - dx * dx))
            turn = (2 - 2 * left) * math.asin(min(1, half / edge)) * (1 if v in self.lid else 1 - smooth(dz - half, 0, .009))
            c, s = math.cos(turn), math.sin(turn)
            moves[v] = (0., dy * c + dz * s - dy, dz * c - dy * s - dz)
        return moves


def moved(points, moves):
    result = list(points)
    for v, d in moves.items():
        result[v] = tuple(p + q for p, q in zip(points[v], d))
    return result


def write(path, points, faces):
    with open(path, "wb") as out:
        out.write(struct.pack("<4sIII", b"MSF1", 1, len(points), len(faces)))
        out.write(struct.pack(f"<{3 * len(points)}f", *(c for p in points for c in p)))
        out.write(struct.pack(f"<{3 * len(faces)}I", *(i for f in faces for i in f)))
    return path


def positions(app, obj, path):
    path.unlink(missing_ok=True)
    app.invoke("mesh.surface.save", id=obj, path=str(path))
    data = path.read_bytes()
    count = struct.unpack("<I", data[8:12])[0]
    flat = struct.unpack(f"<{3 * count}f", data[16:16 + 12 * count])
    return [flat[i:i + 3] for i in range(0, len(flat), 3)]


def line(report, name, eye=None):
    found = [row for row in report["checks"] if row["check"] == name and row.get("eye") == eye]
    assert len(found) == 1, (name, eye, report["checks"])
    return found[0]


def pose(report, name):
    return next(row for row in report["expressions"] if row["name"] == name)


def main(folder):
    head = Head()
    with Client(cli) as app:
        def load(points, name="head"):
            return app.invoke("mesh.surface.load", path=str(write(folder / f"{name}.msf", points, head.faces)))["id"]

        def expression(obj, name, moves, points=head.points):
            shape = load(moved(points, moves), "shape")
            app.morph_extract_delta(obj, shape, name, category="FacsExpression", weight=0)
            app.invoke("object.remove", id=shape)

        def zones(obj):
            for name, low, high in (("paupieres", [-.05, .08, .044], [.05, .12, .076]), ("bouche", [-.03, .08, -.009], [.03, .12, .009])):
                app.invoke("mesh.clear_mask", id=obj)
                app.invoke("mesh.region.protect", id=obj, min=low, max=high, falloff=.002, apply=True)
                app.zone_store(obj, name)
            app.invoke("mesh.clear_mask", id=obj)

        # A sound head passes on every line, and the check changes nothing.
        good = load(head.points)
        zones(good)
        overlap = {0: head.blink(0, -.06), 1: head.blink(1, -.06)}
        expression(good, "eyeBlinkLeft", overlap[1])
        expression(good, "eyeBlinkRight", overlap[0])
        jaw = {v: (0, -.002, -.02 * smooth(-z, -.0001, .008)) for v, (x, y, z) in enumerate(head.points[:head.parts])
               if (head.lip.get(v, (2, -1))[1] < 0 and z < .0001)}
        expression(good, "jawOpen", jaw)
        stamp = app.invoke("scene.inspect")["document_stamp"]
        report = app.face_check(good, good)
        assert app.invoke("scene.inspect")["document_stamp"] == stamp
        assert report["passed"] and report["verdict"] == "bon" and not report["skipped"], report
        assert len(report["eyes"]) == 2 and abs(report["eyes"][0]["radius_mm"] - 12.5) < .01
        assert abs(line(report, "lid_gap", 1)["edge_mm"] - .7) < .1, line(report, "lid_gap", 1)
        assert abs(pose(report, "jawOpen")["move_cm"] - 2.01) < .01
        assert next(l for l in pose(report, "eyeBlinkLeft")["lids"] if l["eye"] == 2)["opening_mm"] == 0

        # A sound head keeps its lids. On this coarse mesh one point of the edge may count as lining.
        quiet = app.face_seat_lids(good, lining=False)
        assert not quiet["applied"] and quiet["rest"]["max_move_mm"] < .01, quiet["rest"]
        quiet = app.face_seat_lids(good)
        assert quiet["rest"]["max_move_mm"] < .6, quiet["rest"]
        assert all(abs(eye["after"][k] - eye["before"][k]) < 1e-3 for eye in quiet["rest"]["eyes"] for k in eye["after"]), quiet["rest"]
        assert app.invoke("scene.inspect")["document_stamp"] == stamp

        # A lid pushed one millimetre into the eyeball is reported on its own eye, then repaired.
        sunk = {}
        for v, (x, y, z) in enumerate(head.points[:head.parts]):
            d = [p - c for p, c in zip((x, y, z), EYES[0])]
            size = math.sqrt(sum(q * q for q in d))
            if size < .02 and head.lid.get(v, (0, 1)) == (0, 1) and d[1] > 0:
                push = .001 * (1 - smooth(math.hypot(d[0], d[2] - .006), .005, .012))
                if push > 0:
                    sunk[v] = tuple(-q / size * push for q in d)
        bad = load(moved(head.points, sunk), "bad")
        app.zone_copy(good, bad)
        # Half of a turn goes through the eyeball, as in any linear expression.
        expression(bad, "eyeBlinkRight", head.blink(0, .12), moved(head.points, sunk))
        report = app.face_check(bad, good)
        assert not report["passed"] and report["verdict"] == "à revoir"
        assert line(report, "lid_gap", 1)["verdict"] == "à revoir" and line(report, "lid_gap", 1)["lowest_mm"] < -.2, report
        assert line(report, "lid_gap", 2)["verdict"] == "bon"
        assert "closed_eye" in pose(report, "eyeBlinkRight")["review"], pose(report, "eyeBlinkRight")
        stamp = app.invoke("scene.inspect")["document_stamp"]
        preview = app.face_seat_lids(bad)
        assert app.invoke("scene.inspect")["document_stamp"] == stamp and preview["document_stamp"] == stamp
        assert .3 < preview["rest"]["max_move_mm"] < 3, preview["rest"]
        reject("SceneChanged", app.face_seat_lids, bad, apply=True, expected_document_stamp=stamp + 1)
        done = app.face_seat_lids(bad, apply=True, expected_document_stamp=stamp)
        assert done["applied"] and done["morph"] == "lid_seat"
        for eye in done["rest"]["eyes"]:
            assert abs(eye["after"]["opening_mm"] - 8.5) < .4, eye   # The lid comes out, it does not slide over the eye.
        report = app.face_check(bad, good)
        assert report["passed"], report
        # The lining dives without crumpling, at rest and in the blinks.
        assert line(report, "folded_faces")["value"] <= line(report, "folded_faces")["reference"] + 4, line(report, "folded_faces")
        # Repeating it starts from the same head.
        again = app.face_seat_lids(bad)
        assert abs(again["rest"]["max_move_mm"] - done["rest"]["max_move_mm"]) < 1e-3, (again["rest"], done["rest"])

        # Outside the zone nothing moves, the eyeballs neither.
        app.invoke("mesh.morph.apply", id=bad, name="eyeBlinkRight", weight=1)
        app.invoke("mesh.morph.apply", id=bad, name="eyeBlinkRight", weight=0)
        app.invoke("mesh.morph.freeze", id=bad, names=["lid_seat"])
        after = positions(app, bad, folder / "b.msf")
        start = moved(head.points, sunk)
        for v, (p, q) in enumerate(zip(start, after)):
            if not .041 < p[2] < .079 or v >= head.parts:
                assert math.dist(p, q) < 1e-7, (v, p, q)
        assert max(math.dist(p, q) for p, q in zip(start, after)) > .0003
        assert app.face_check(bad, good)["passed"]

        # The other lines, one fault each.
        def fault(moves, name, eye=None, points=head.points):
            other = load(moved(points, moves), "fault")
            app.zone_copy(good, other)
            report = app.face_check(other, good)
            assert {row["check"] for row in report["checks"] if row["verdict"] != "bon"} - {"folded_faces"} == {name}, (name, report["checks"])
            app.invoke("object.remove", id=other)
            return line(report, name, eye)

        def lower(height):
            moves = {}
            for v, (x, y, z) in enumerate(head.points[:head.parts]):
                share = 1 if head.lip.get(v, (2, 1))[1] < 0 else 1 - smooth(-z, 0, .012) if z < -1e-6 and v not in head.lip else 0
                if share and abs(x) < .022:
                    moves[v] = (0, 0, height * share * (1 - (x / .022) ** 2))
            return moves

        gap = fault(lower(-.0015), "lips_closed")
        assert 1 < gap["value_mm"] < 2, gap
        deep = fault(lower(.004), "lips_crossing")
        assert deep["value_mm"] > 2.5, deep
        far = {v: (0, .02, 0) for v in range(len(head.points))}
        assert app.face_check(good, good, max_base_cm=.001)["passed"]
        shifted = load(moved(head.points, far), "far")
        app.zone_copy(good, shifted)
        assert line(app.face_check(shifted, good), "base_distance")["verdict"] == "bon"
        assert line(app.face_check(shifted, good, max_base_cm=1), "base_distance")["value_cm"] > 1.99
        report = app.face_check(good, good, max_expression_cm=1.5)
        assert pose(report, "jawOpen")["review"] == ["move"] and pose(report, "eyeBlinkLeft")["verdict"] == "bon"
        report = app.face_check(good, expressions=["jawOpen"])
        assert [e["name"] for e in report["expressions"]] == ["jawOpen"] and len(report["skipped"]) == 1

        # Without zones only the rest is checked. Wrong names are refused.
        bare = load(head.points, "bare")
        report = app.face_check(bare)
        assert len(report["skipped"]) == 3 and not report["checks"], report
        reject("Zone", app.face_check, good, lids="nez")
        reject("Morph", app.face_check, good, expressions=["nothing"])
        reject("FaceZone", app.face_check, good, lids="bouche")
        reject("FaceZone", app.face_check, good, lid_gap_mm=[2, 1])
        reject("FaceZone", app.face_seat_lids, good, gap_mm=[2, 1])
        reject("Zone", app.face_seat_lids, bare)
        write(folder / "small.msf", [(0, 0, 0), (1, 0, 0), (0, 0, 1)], [(0, 1, 2)])
        reject("FaceZone", app.face_check, good, app.invoke("mesh.surface.load", path=str(folder / "small.msf"))["id"])


def morphs(app, obj):
    return next(o for o in app.invoke("scene.inspect")["objects"] if o["id"] == obj)["morphs"]


def rows(app, obj, name, folder):
    """Displacement of one expression, from the difference of two poses."""
    app.morph_apply(obj, name, 1)
    pose = evaluated(app, obj, folder)
    app.morph_apply(obj, name, 0)
    return [tuple(p - q for p, q in zip(a, b)) for a, b in zip(pose, evaluated(app, obj, folder))]


def evaluated(app, obj, folder):
    copy = app.invoke("object.duplicate", id=obj)["id"]
    names = [m["name"] for m in morphs(app, copy)]
    app.morph_freeze(copy, names)
    result = positions(app, copy, folder / "pose.msf")
    app.invoke("object.remove", id=copy)
    return result


def bake(folder):
    head = Head()
    scale, angle, shift = .92, .06, (.004, -.003, .002)

    def turned(d, offset=(0, 0, 0)):
        c, s = math.cos(angle), math.sin(angle)
        return tuple(scale * q + o for q, o in zip((c * d[0] - s * d[1], s * d[0] + c * d[1], d[2]), offset))

    def jaw(size):
        return {v: (.002 * size, -.002 * size, -.012 * size * smooth(-z, -.0001, .008)) for v, (x, y, z) in enumerate(head.points[:head.parts])
                if head.lip.get(v, (2, -1))[1] < 0 and z < .0001}

    # The donor has another mouth, and stands turned, smaller and further away.
    bump = {v: (0, .004 * math.exp(-(x / .012) ** 2 - ((z + .003) / .006) ** 2), 0) for v, (x, y, z) in enumerate(head.points[:head.parts]) if z < .02}
    shape = moved(head.points, bump)
    with Client(cli) as app:
        def load(points, name):
            return app.invoke("mesh.surface.load", path=str(write(folder / f"{name}.msf", points, head.faces)), name=name)["id"]

        def expression(obj, points, name, moves):
            pose = load(moved(points, moves), "pose")
            app.morph_extract_delta(obj, pose, name, category="FacsExpression", weight=0)
            app.invoke("object.remove", id=pose)

        base = load(head.points, "base")
        for name, low, high, soft in (("paupieres", [-.05, .08, .044], [.05, .12, .076], .002), ("bouche", [-.03, .08, -.009], [.03, .12, .009], .002),
                                      ("levres", [-.034, .05, -.012], [.034, .13, .012], .006)):
            app.invoke("mesh.clear_mask", id=base)
            app.invoke("mesh.region.protect", id=base, min=low, max=high, falloff=soft, apply=True)
            app.zone_store(base, name)
        app.invoke("mesh.clear_mask", id=base)
        blink = head.blink(0, -.06)
        expression(base, head.points, "jawOpen", jaw(1))
        expression(base, head.points, "eyeBlinkRight", blink)
        expression(base, head.points, "alone", jaw(.3))
        reject("FaceBake", app.face_bake, base)
        stand = [turned(p, shift) for p in shape]
        donor = load(stand, "donor")
        expression(donor, stand, "jawOpen", {v: turned(d) for v, d in jaw(1.6).items()})
        expression(donor, stand, "eyeBlinkRight", {v: turned(d) for v, d in blink.items()})
        fit = app.morph_extract_zone(base, donor, "levres", "levres_donor", split=["shape", "size", "position"])
        assert abs(fit["size"] * scale - 1) < .01, fit

        inside = [v for v, (x, y, z) in enumerate(head.points) if abs(x) < .033 and abs(z) < .0115 and .055 < y]
        outside = [v for v, (x, y, z) in enumerate(head.points) if abs(x) > .042 or z > .02 or z < -.02]
        assert len(inside) > 1000 and len(outside) > 1000

        def result(shape_weight, size_weight=0.):
            app.morph_apply(base, "levres_donor", shape_weight)
            app.morph_apply(base, "levres_donor_size", size_weight)
            new = app.face_bake(base, seat=False, check=False, apply=True, name="new")
            found = new["parts"]
            assert len(found) == 1 and found[0]["donor"] == donor and found[0]["expressions"] == 2 and found[0]["missing_expressions"] == 1, new
            rest = evaluated(app, new["id"], folder)
            moves = {name: rows(app, new["id"], name, folder) for name in ("jawOpen", "eyeBlinkRight", "alone")}
            left = morphs(app, new["id"])
            assert [m["name"] for m in left] == ["jawOpen", "eyeBlinkRight", "alone"] and all(m["category"] == "FacsExpression" for m in left), left
            app.invoke("object.remove", id=new["id"])
            return rest, moves

        def near(values, expected, chosen, limit):
            worst = max(math.dist(values[v], expected(v)) for v in chosen)
            assert worst < limit, worst

        own, other, zero = jaw(1), jaw(1.6), (0, 0, 0)
        # At zero the expressions of the face, at one those of the donor in the zone, between them the mean.
        rest, moves = result(0)
        near(rest, lambda v: head.points[v], range(len(rest)), 1e-7)
        near(moves["jawOpen"], lambda v: own.get(v, zero), range(len(rest)), 2e-7)
        rest, moves = result(1)
        near(rest, lambda v: shape[v], inside, 2e-4)     # The bump reaches the ring that seats the donor.
        near(moves["jawOpen"], lambda v: other.get(v, zero), inside, 2e-4)
        near(moves["jawOpen"], lambda v: own.get(v, zero), outside, 2e-7)
        near(moves["alone"], lambda v: tuple(.3 * q for q in own.get(v, zero)), range(len(rest)), 2e-6)
        near(moves["eyeBlinkRight"], lambda v: blink.get(v, zero), range(len(rest)), 2e-7)
        rest, half = result(.5)
        near(half["jawOpen"], lambda v: tuple(.5 * (p + q) for p, q in zip(own.get(v, zero), other.get(v, zero))), inside, 2e-4)
        # The size target keeps the size of the donor, for the shape and for the expression.
        rest, moves = result(1, 1)
        near(moves["jawOpen"], lambda v: tuple(scale * q for q in other.get(v, zero)), inside, 2e-4)

        # The whole bake: seated, checked, then written in place in one undo step.
        app.morph_apply(base, "levres_donor", .5)
        app.morph_apply(base, "levres_donor_size", 0)
        stamp = app.invoke("scene.inspect")["document_stamp"]
        preview = app.face_bake(base)
        assert app.invoke("scene.inspect")["document_stamp"] == stamp and not preview["applied"]
        assert preview["check"]["passed"] and not preview["check"]["review"], preview["check"]
        assert "lids: no part reaches them" in preview["skipped"] and "rest" in preview["lips"], preview
        reject("SceneChanged", app.face_bake, base, apply=True, expected_document_stamp=stamp + 1)
        reject("FaceBake", app.face_bake, base, [dict(zone="levres", donor=donor, name="nothing")])
        reject("Zone", app.face_bake, base, [dict(zone="nothing", donor=donor)])
        write(folder / "small.msf", [(0, 0, 0), (1, 0, 0), (0, 0, 1)], [(0, 1, 2)])
        small = app.invoke("mesh.surface.load", path=str(folder / "small.msf"), name="small")["id"]
        reject("FaceBake", app.face_bake, base, [dict(zone="levres", donor=small, name="levres_donor")])
        app.invoke("object.remove", id=small)
        done = app.face_bake(base, [dict(zone="levres", donor=donor)], apply=True)
        assert done["applied"] and done["id"] == base and "levres_donor" in done["frozen"]
        assert app.face_check(base, donor)["passed"]
        assert len(morphs(app, base)) == 3
        app.invoke("history.undo")
        assert len(morphs(app, base)) == 6


with tempfile.TemporaryDirectory() as temporary:
    main(Path(temporary))
    bake(Path(temporary))
print("face checks passed")
