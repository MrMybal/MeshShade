# SPDX-License-Identifier: GPL-3.0-or-later
"""Named zones, zone morphs, contact tolerance and binary files, on small meshes made here."""
import json
import math
from pathlib import Path
import shutil
import struct
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError

side = 33


def reject(code, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except MeshShadeError as error:
        assert code in str(error.code), error
        return str(error)
    raise AssertionError("Invalid edit succeeded")


def face(height=.3, width=.35, bumps=((0, 0),), move=lambda p: p, relief=0):
    """A sheet with bumps, split along x = 0 like a UV seam. Bumps stay well inside the sheet."""
    points, uv, index = [], [], {}
    step = 2 / (side - 1)

    def corner(i, j, half):
        key = i, j, half if i == side // 2 else 0
        if key not in index:
            x, y = i * step - 1, j * step - 1
            z = sum(height * math.exp(-((x - a) ** 2 + (y - b) ** 2) / (width * width) * 4) for a, b in bumps)
            index[key] = len(points)
            points.append(list(move((x, y, z + relief * math.sin(5 * x + 1) * math.cos(4 * y)))))
            uv.append([i / side * .5 + .5 * half, j / side])
        return index[key]

    triangles = []
    for i in range(side - 1):
        half = int(i >= side // 2)
        for j in range(side - 1):
            a, b, c, d = (corner(i + di, j + dj, half) for di, dj in ((0, 0), (1, 0), (1, 1), (0, 1)))
            triangles += [a, b, c, a, c, d]
    return points, triangles, uv


def smooth(mesh):
    """One normal for the copies of a point."""
    points, triangles, _ = mesh
    sums = {}
    for k in range(0, len(triangles), 3):
        a, b, d = (points[i] for i in triangles[k:k + 3])
        u, v = [b[i] - a[i] for i in range(3)], [d[i] - a[i] for i in range(3)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        for p in (a, b, d):
            total = sums.setdefault(tuple(p), [0, 0, 0])
            for i in range(3):
                total[i] += n[i]
    return [[x / math.hypot(*sums[tuple(p)]) for x in sums[tuple(p)]] for p in points]


def similar(p, scale=1.25, angle=.2, offset=(.3, -.2, .5)):
    c, s = math.cos(angle), math.sin(angle)
    x, y, z = p
    return scale * (c * x - s * y) + offset[0], scale * (s * x + c * y) + offset[1], scale * z + offset[2]


def create(c, mesh, name="face", **extra):
    points, triangles, uv = mesh
    return c.invoke("mesh.create", name=name, positions=points, indices=triangles, uv=uv, **extra)["id"]


def store(c, obj, name, low, high, falloff):
    c.invoke("mesh.clear_mask", id=obj)
    c.invoke("mesh.region.protect", id=obj, min=low, max=high, falloff=falloff, apply=True)
    return c.zone_store(obj, name)


def nose(c, obj, name="nose", x=0.):
    return store(c, obj, name, [x - .15, -.15, -9], [x + .15, .15, 9], .4)


def positions(c, obj, **options):
    return c.invoke("mesh.read", id=obj, evaluated=True, **options)["positions"]


def close(a, b, limit):
    assert len(a) == len(b)
    worst = max(math.dist(p, q) for p, q in zip(a, b))
    assert worst <= limit, worst


def zones(c, folder):
    mesh = face()
    base, other = create(c, mesh), create(c, face(.5))
    names = ["nose", "eye_left", "eye_right", "ear_left", "ear_right", "lips", "jaw", "chin", "brow", "cheeks", "neck"]
    for k, name in enumerate(names):
        store(c, base, name, [-.9 + .1 * k, -.5, -9], [-.5 + .1 * k, .5, 9], .05 + .03 * k)
    listed = c.zone_list(base)
    assert [z["name"] for z in listed] == names and all(z["soft_edge"] and z["count"] for z in listed)
    # A stored mask survives another zone, and comes back with the same values.
    masks = {}
    for name in names:
        c.zone_load(base, name)
        masks[name] = c.invoke("mesh.read", id=base)["mask"]
    c.zone_load(base, "nose")
    assert c.invoke("mesh.read", id=base)["mask"] == masks["nose"] != masks["jaw"]
    for combine, rule in (("add", max), ("subtract", lambda a, b: min(a, 1 - b)), ("intersect", min)):
        c.zone_load(base, "nose")
        c.zone_load(base, "eye_left", combine=combine)
        read = c.invoke("mesh.read", id=base).get("mask", [0] * len(mesh[0]))
        assert all(abs(m - rule(a, b)) < 1e-6 for m, a, b in zip(read, masks["nose"], masks["eye_left"])), combine
    # Both copies of a seam point carry one value.
    seam = {}
    for p, m in zip(mesh[0], masks["cheeks"]):
        assert seam.setdefault(tuple(p), m) == m
    for binary in (False, True):
        path = str(folder / f"zones-{binary}.meshshade")
        c.invoke("scene.save", path=path, binary=binary)
        c.invoke("scene.open", path=path)
        assert c.zone_list(base) == listed
        for name in names:
            c.zone_load(base, name)
            assert c.invoke("mesh.read", id=base)["mask"] == masks[name], (binary, name)
    assert c.zone_copy(base, other)["copied"] == names
    c.zone_load(other, "brow")
    assert c.invoke("mesh.read", id=other)["mask"] == masks["brow"]
    reject("Zone", c.zone_copy, base, create(c, ([[0, 0, 0], [1, 0, 0], [0, 1, 0]], [0, 1, 2], [[0, 0], [1, 0], [0, 1]])))
    c.invoke("mesh.zone.remove", id=other, name="brow")
    reject("Zone", c.zone_load, other, "brow")
    assert c.invoke("history.undo")["changed"] and len(c.zone_list(other)) == len(names)
    c.invoke("mesh.clear_mask", id=other)
    reject("Zone", c.zone_store, other, "empty")
    # New vertices get their zone from the surface they lie on.
    before = c.zone_list(other)[0]
    c.invoke("mesh.subdivide", id=other)
    after = c.zone_list(other)[0]
    assert after["count"] > 3 * before["count"]
    assert max(abs(a - b) for a, b in zip(after["min"], before["min"])) < .07


def region(c):
    """A zone replaces the box, and a rig stays bound when only positions change."""
    obj = create(c, face())
    bones = [c.invoke("rig.bone_add", id=obj, name=f"B{i}", head=[i, 0, 0], tail=[i, 0, 1])["bone"] for i in range(2)]
    c.invoke("rig.bind", id=obj)
    weights = c.invoke("rig.weights_read", id=obj)["weights"]
    nose(c, obj)
    values = c.invoke("mesh.read", id=obj)["mask"]
    c.invoke("mesh.clear_mask", id=obj)
    before = positions(c, obj)
    args = dict(id=obj, zone="nose", apply=True, offset=[0, 0, .1])
    reject("Bounds", c.invoke, "mesh.region.deform", id=obj, offset=[0, 0, .1])
    assert c.invoke("mesh.region.deform", **args)["applied"]
    for p, q, w in zip(before, positions(c, obj), values):
        assert abs(q[2] - p[2] - .1 * w) < 1e-6 and (w or p == q)
    assert c.invoke("rig.weights_read", id=obj)["weights"] == weights and len(bones) == 2
    for tool in ("mesh.region.relax", "mesh.region.rebuild"):
        still = positions(c, obj)
        assert c.invoke(tool, id=obj, zone="nose", apply=True)["applied"]
        assert all(w or p == q for p, q, w in zip(still, positions(c, obj), values)), tool
    still = positions(c, obj)
    edit = c.invoke("mesh.organic", id=obj, zone="nose", mode="inflate", amount_cm=2, apply=True, replace=True)
    assert edit["applied"]
    moved = positions(c, obj)
    assert moved != still and all(w or p == q for p, q, w in zip(still, moved, values))
    assert c.invoke("rig.weights_read", id=obj)["weights"] == weights


def compose(c):
    mesh = face(.3, relief=.02)
    base = create(c, mesh, normals=smooth(mesh))
    nose(c, base)
    store(c, base, "head", [-9, -9, -9], [9, 9, 9], 0)
    c.zone_load(base, "nose")
    values = c.invoke("mesh.read", id=base)["mask"]
    c.invoke("mesh.clear_mask", id=base)
    rest = positions(c, base)
    # The donor is the same face with a taller bump, larger, turned and moved. Its nose must come back in place.
    tall = create(c, face(.45, relief=.02), "Tall")
    donor = create(c, face(.45, relief=.02, move=similar), "Donor")
    report = c.morph_extract_zone(base, donor, "nose", "nose_Donor")
    assert abs(report["size"] - .8) < .02 and report["flipped_faces"] == 0 and len(report["sides"]) == 1
    assert report["targets"] == [dict(name="nose_Donor", count=report["targets"][0]["count"], weight=0)]
    assert 0 < report["max_move_mm"] < 200 and report["points"] <= sum(v > 0 for v in values)
    assert positions(c, base) == rest, "Weight zero must give the base back"
    c.morph_apply(base, "nose_Donor")
    full = positions(c, base)
    # The taller bump also reaches the ring a little, so the fit is close and not exact.
    goal = [[a + v * (b - a) for a, b in zip(p, q)] for p, q, v in zip(rest, positions(c, tall), values)]
    close(full, goal, .03)
    assert all(v or p == q for p, q, v in zip(rest, full, values)), "A point moved outside the zone"
    read = c.invoke("mesh.read", id=base, evaluated=True)
    seam = {}
    for p, n in zip(read["positions"], read["normals"]):
        assert math.dist(seam.setdefault(tuple(p), n), n) < 1e-6, "The seam shows"
        assert abs(math.hypot(*n) - 1) < 2e-3
    c.invoke("mesh.morph.remove", id=base, name="nose_Donor")
    # Shape, size and position add up to the donor placed on the whole face.
    split = c.morph_extract_zone(base, donor, "nose", "nose_Donor", split=["shape", "size", "position"], head="head")
    assert [t["name"] for t in split["targets"]] == ["nose_Donor", "nose_Donor_size", "nose_Donor_position"]
    for target in split["targets"]:
        c.morph_apply(base, target["name"])
    scale, angle, offset = whole(rest, positions(c, donor))
    seated = [[(math.cos(angle) * x + math.sin(angle) * y) * scale + offset[0],
               (-math.sin(angle) * x + math.cos(angle) * y) * scale + offset[1], z * scale + offset[2]]
              for x, y, z in positions(c, donor)]
    close([p for p, v in zip(positions(c, base), values) if v == 1], [p for p, v in zip(seated, values) if v == 1], 2e-3)
    together = positions(c, base)
    assert len(c.morph_freeze(base)["frozen"]) == 3
    assert positions(c, base) == together and c.invoke("mesh.read", id=base)["positions"] == together
    reject("Morph", c.morph_freeze, base)
    reject("CharacterMesh", c.morph_extract_zone, base, create(c, ([[0, 0, 0], [1, 0, 0], [0, 1, 0]], [0, 1, 2], [[0, 0]] * 3)),
           "nose", "Other")
    reject("CharacterMesh", c.morph_extract_zone, base, donor, "head", "Hard")


def whole(rest, donor):
    """Similarity about Z seating donor on rest, by least squares."""
    n = len(rest)
    a, b = ([sum(p[k] for p in m) / n for k in range(3)] for m in (donor, rest))
    dot = cross = up = size = 0
    for p, q in zip(donor, rest):
        x, y, z = (p[k] - a[k] for k in range(3))
        u, v, w = (q[k] - b[k] for k in range(3))
        dot, cross, up, size = dot + x * u + y * v, cross + y * u - x * v, up + z * w, size + x * x + y * y + z * z
    angle = math.atan2(cross, dot)
    scale = (math.hypot(dot, cross) + up) / size
    c, s = math.cos(angle), math.sin(angle)
    return scale, angle, [b[0] - scale * (c * a[0] + s * a[1]), b[1] - scale * (-s * a[0] + c * a[1]), b[2] - scale * a[2]]


def sides(c):
    """Two eyes get two fits, a closed ball moves whole, and mirror gives a symmetric result."""
    ball = [[x, y, z] for z in (-1, 1) for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    shell = [0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7]

    def eyes(left, right, size):
        points, triangles, uv = face(.0, relief=.02)
        for x, h in ((-.5, left), (.5, right)):
            points = [[p[0], p[1], p[2] + h * math.exp(-((p[0] - x) ** 2 + p[1] ** 2) * 60)] for p in points]
        for x in (-.5, .5):
            first = len(points)
            points += [[x + .06 * size * a, .06 * size * b, .3 + .06 * size * d] for a, b, d in ball]
            triangles = triangles + [first + i for i in shell]
            uv = uv + [[0, 0]] * 8
        return points, triangles, uv

    base, donor = create(c, eyes(.1, .1, 1)), create(c, eyes(.2, .1, 1.5))
    c.invoke("mesh.clear_mask", id=base)
    for x in (-.5, .5):  # Protect adds nothing by itself to the other side.
        store(c, base, "one" if x < 0 else "two", [x - .03, -.03, -9], [x + .03, .03, 9], .25)
    c.zone_load(base, "one")
    c.zone_load(base, "two", combine="add")
    c.zone_store(base, "eyes")
    c.invoke("mesh.clear_mask", id=base)
    rest = positions(c, base)
    report = c.morph_extract_zone(base, donor, "eyes", "eyes")
    assert len(report["sides"]) == 2 and report["rigid_parts"] == 2, report
    c.morph_apply(base, "eyes")
    moved = positions(c, base)
    for first, side_report in ((-16, report["sides"][1]), (-8, report["sides"][0])):
        eye, start = moved[first:][:8], rest[first:][:8]
        edges = [math.dist(eye[a], eye[b]) / math.dist(start[a], start[b]) for a in range(8) for b in range(a)]
        assert max(edges) - min(edges) < 1e-4 and abs(edges[0] / 1.5 - side_report["size"]) < 1e-3, (edges[0], side_report)
    c.invoke("mesh.morph.remove", id=base, name="eyes")
    # Mirror needs a symmetric start to give a symmetric end.
    left = create(c, face(.2, bumps=((-.5, 0), (.5, 0))))
    uneven = create(c, face(.2, bumps=((-.5, .05), (.5, -.1))))
    for x in (-.5, .5):
        store(c, left, "one" if x < 0 else "two", [x - .1, -.1, -9], [x + .1, .1, 9], .3)
    c.zone_load(left, "one")
    c.zone_load(left, "two", combine="add")
    c.zone_store(left, "eyes")
    c.invoke("mesh.clear_mask", id=left)
    even = c.morph_extract_zone(left, uneven, "eyes", "eyes", mirror=True)
    assert even["flipped_faces"] == 0
    c.morph_apply(left, "eyes")
    table = {(round(p[0], 4), round(p[1], 4)): q for p, q in zip(face(.2, bumps=((-.5, 0), (.5, 0)))[0], positions(c, left))}
    for (x, y), p in table.items():
        q = table[(round(-x, 4) + 0., y)]
        assert math.dist((p[0], p[1], p[2]), (-q[0], q[1], q[2])) < 1e-3, (x, y, p, q)


def contacts(c):
    """Two sheets a hair apart: a shallow crossing is reported, and refused only past the tolerance."""
    sheet = [[x, y] for y in range(5) for x in range(5)]
    flat = [t for j in range(4) for i in range(4) for a in [j * 5 + i] for t in (a, a + 1, a + 6, a, a + 6, a + 5)]
    points = [[x * .01, y * .01, 0] for x, y in sheet] + [[x * .01 + .0013, y * .01 + .0017, .001] for x, y in sheet]
    lid = [i + 25 for i in flat]
    obj = c.invoke("mesh.create", name="lids", positions=points, indices=flat + lid)["id"]
    store(c, obj, "lower", [-1, -1, -.0005], [1, 1, .0005], 0)
    store(c, obj, "upper", [-1, -1, .0008], [1, 1, .0012], 0)
    store(c, obj, "tip", [.019, .019, -.0005], [.021, .021, .0005], 0)
    c.invoke("mesh.clear_mask", id=obj)
    push = dict(id=obj, zone="tip", offset=[0, 0, .00103], apply=True)
    start = positions(c, obj)
    review = c.invoke("mesh.region.deform", **dict(push, apply=False))["review"]["requested"]
    assert review["introduced"] and 0 < review["max_depth_mm"] <= .031, review
    pair = review["new_pairs"][0]
    assert sorted("lower" if "lower" in z else "upper" for z in map(str, pair["zones"])) == ["lower", "upper"] and pair["depth_mm"] <= review["max_depth_mm"] and "accepted" not in pair
    assert not c.invoke("mesh.region.deform", **push)["applied"] and positions(c, obj) == start
    assert not c.invoke("mesh.region.deform", contact_tolerance_mm=.001, **push)["applied"]
    passed = c.invoke("mesh.region.deform", contact_tolerance_mm=.05, **push)
    assert passed["applied"] and passed["review"]["requested"]["introduced"] == review["introduced"]
    c.invoke("history.undo")
    assert positions(c, obj) == start
    assert c.invoke("mesh.region.deform", allow_contact=[["upper", "lower"]], **push)["applied"]
    c.invoke("history.undo")
    reject("Zone", c.invoke, "mesh.region.deform", allow_contact=[["upper", "tongue"]], **push)


def canonical(c):
    corners = [[-1, 0, 0], [1, 0, 0], [1.5, 1, 0], [-1, 1, 0], [0, 2, 0]]
    make = lambda points: c.invoke("mesh.create", name="odd", positions=points, indices=[0, 1, 2, 0, 2, 3, 3, 2, 4])["id"]
    odd = make(corners)
    report = c.verify_canonical(odd, odd)
    assert report["valid"] and report["original"]["asymmetric_vertices"] and not any(report["new"].values()), report
    assert not c.verify_canonical(odd, odd, strict=True)["valid"]
    flat = make(corners[:4] + [[1.5, 1, 0]])
    worse = c.verify_canonical(odd, flat)
    assert not worse["valid"] and worse["new"]["degenerate_faces"] == 1 and not worse["original"]["degenerate_faces"]


def content(c, obj):
    read = {k: v for k, v in c.invoke("mesh.read", id=obj).items() if k != "revision"}
    return read, c.invoke("mesh.read", id=obj, evaluated=True)["positions"], next(
        o for o in c.invoke("scene.inspect")["objects"] if o["id"] == obj)


def projects(c, folder):
    points, triangles, uv = face(.31)
    colors = [[i % 7 / 7, i % 5 / 5, i % 3 / 3, 1] for i in range(len(points))]
    c.invoke("scene.new", discard_changes=True)
    obj = create(c, (points, triangles, uv), colors=colors, uv1=uv)
    donor = create(c, face(.47, move=similar), "donor")
    for i in range(3):
        c.invoke("rig.bone_add", id=obj, name=f"B{i}", head=[i / 3, 0, 0], tail=[i / 3, 0, 1])
    c.invoke("rig.bind", id=obj)
    nose(c, obj)
    c.morph_extract_zone(obj, donor, "nose", "Nez_é", weight=.37)
    c.morph_extract_delta(obj, donor, "Whole", category="FacsExpression", weight=-.5)
    level = create(c, face(.2), "levels")
    c.invoke("mesh.region.protect", id=level, min=[-1, -1, -1], max=[0, 0, 1], falloff=.1, apply=True)
    c.invoke("mesh.subdivide", id=level)
    quad = c.invoke("mesh.create", name="quad", positions=[[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]],
                    indices=[0, 1, 2, 0, 2, 3], face_sizes=[4])["id"]
    objects = obj, donor, level, quad
    before = [content(c, o) for o in objects]
    weights = c.invoke("rig.weights_read", id=obj)["weights"]
    path, assets = folder / "Tête.meshshade", folder / "Tête.assets"
    c.invoke("scene.save", path=str(path))
    assert not assets.exists() and "packed" not in path.read_text(encoding="utf-8"), "Small projects stay in one file"
    arrays = lambda: sorted(assets.glob("geometry-*.bin"))
    c.invoke("scene.save", path=str(path), binary=True)
    document = json.loads(path.read_text(encoding="utf-8"))
    assert document["version"] == 12 and len(arrays()) == 1 and arrays()[0].stat().st_size == document["arrays"]["bytes"]
    assert set(document["objects"][0]["mesh"]) == set(document["objects"][0]["morphs"]) == {"packed"}
    assert set(document["objects"][0]["rig"]["weights"]) == {"packed"}
    for _ in range(2):
        c.invoke("scene.open", path=str(path))
        assert [content(c, o) for o in objects] == before
        assert c.invoke("rig.weights_read", id=obj)["weights"] == weights
        c.invoke("scene.save", path=str(path), binary=True)
        assert len(arrays()) == 1, "The previous file must go"
    # A copy of the project in the same folder keeps the file it names.
    twin = folder / "Tête copie.meshshade"
    shutil.copyfile(path, twin)
    kept = arrays()[0]
    c.invoke("scene.save", path=str(path), binary=True)
    assert len(arrays()) == 2 and kept in arrays()
    c.invoke("scene.open", path=str(twin))
    assert [content(c, o) for o in objects] == before
    twin.unlink()
    stranger = assets / "geometry-notes.bin"
    stranger.write_bytes(b"not ours")
    c.invoke("scene.save", path=str(path), binary=True)
    data, = [p for p in arrays() if p != stranger]
    assert stranger.read_bytes() == b"not ours"
    # Damage is refused and leaves the open document alone.
    whole_file = data.read_bytes()
    for damaged in (whole_file[:-1], b"X" + whole_file[1:], whole_file[:200] + b"\xff" * 400 + whole_file[600:]):
        data.write_bytes(damaged)
        reject("", c.invoke, "scene.open", path=str(path))
        assert content(c, obj) == before[0]
    data.unlink()
    assert ".assets" in reject("ReadError", c.invoke, "scene.open", path=str(path))
    c.invoke("scene.save", path=str(path), binary=False)
    assert arrays() == [stranger]
    c.invoke("scene.open", path=str(path))
    # JSON has always normalized skin weights and computed plain normals again.
    assert [content(c, o)[1] for o in objects] == [b[1] for b in before]


def morph_files(c, folder):
    mesh, tall = face(), face(.5, relief=.05)
    base, shape = create(c, mesh, normals=smooth(mesh)), create(c, tall, normals=smooth(tall))
    nose(c, base)
    c.morph_extract_delta(base, shape, "Tall é", category="FacsExpression", weight=.25)
    c.morph_extract_zone(base, shape, "nose", "Nose", weight=.5)
    names = ["Tall é", "Nose"]
    expected = {}
    for name in names:
        c.morph_edit(base, name)
        read = c.invoke("mesh.read", id=base, evaluated=True)
        expected[name] = read["positions"], read["normals"]
    c.morph_edit(base)
    blended = c.invoke("mesh.read", id=base, evaluated=True)
    for normals, limit in (("exact", 0), ("packed", 1e-4), ("none", 1e-3)):
        path = folder / f"{normals}.msmorph"
        assert c.morph_save(base, path, normals=normals)["targets"] == 2
        assert path.read_bytes()[:8] == b"MSMORPH1"
        fresh = create(c, mesh, normals=smooth(mesh))
        loaded = c.morph_load(fresh, path)["targets"]
        assert [(t["name"], t["category"], t["weight"]) for t in loaded] == [("Tall é", "FacsExpression", .25), ("Nose", "FaceIdentity", .5)]
        assert positions(c, fresh) == blended["positions"], normals
        for name in names:
            c.morph_edit(fresh, name)
            read = c.invoke("mesh.read", id=fresh, evaluated=True)
            assert read["positions"] == expected[name][0]
            worst = max(math.dist(a, b) for a, b in zip(read["normals"], expected[name][1]))
            assert worst <= limit, (normals, name, worst)
    reject("Morph", c.morph_save, base, folder / "exact.msmorph")
    one = folder / "one.msmorph"
    c.morph_save(base, one, names=["Nose"])
    assert [t["name"] for t in c.morph_load(base, one, weight=1, category="Style")["targets"]] == ["Nose"]
    # A morph of one mesh must not reach another, even with as many vertices.
    points, triangles, uv = face()
    turned = create(c, (points, triangles[3:] + triangles[:3], uv))
    reject("MorphTopology", c.morph_load, turned, one)
    data = one.read_bytes()
    for damaged in (data[:-3], data + b"\0", b"MSMORPH9" + data[8:]):
        (folder / "bad.msmorph").write_bytes(damaged)
        reject("", c.morph_load, base, folder / "bad.msmorph")
    # Raw expressions in centimetres.
    raw = folder / "Head"
    raw.mkdir()
    for k, name in enumerate(("jawOpen", "eyeBlinkLeft")):
        rows = [(3 + 5 * i, .5 * k, -1, 2. + i) for i in range(6)]
        (raw / f"{name}.morph").write_bytes(b"".join(struct.pack("<i3f", *row) for row in rows))
    (raw / "head.f32").write_bytes(b"ignored")
    start = create(c, face())
    loaded = c.morph_load(start, raw, format="ue27")["targets"]
    assert [(t["name"], t["category"], t["weight"]) for t in loaded] == [("eyeBlinkLeft", "FacsExpression", 0), ("jawOpen", "FacsExpression", 0)]
    c.morph_apply(start, "jawOpen")
    moved = positions(c, start)
    for i, (p, q) in enumerate(zip(face()[0], moved)):
        row = (i - 3) // 5 if i % 5 == 3 and i < 33 else None
        goal = p if row is None else [p[0], p[1] - .01, p[2] + .02 + .01 * row]
        assert math.dist(q, goal) < 1e-6, i
    assert len(c.morph_load(start, raw / "jawOpen.morph", format="ue27", weight=.5)["targets"]) == 1


def surfaces(c, folder):
    base = create(c, face())
    shape = create(c, face(.5))
    c.invoke("rig.bone_add", id=base, name="Root", head=[0, 0, 0], tail=[0, 0, 1])
    c.invoke("rig.bone_add", id=base, name="Tip", head=[0, 0, 1], tail=[0, 0, 2], parent=1)
    c.invoke("rig.bind", id=base)
    nose(c, base)
    c.morph_extract_zone(base, shape, "nose", "Nose", weight=.5)
    plain, full = folder / "plain.msf", folder / "full.msf"
    c.invoke("mesh.surface.save", id=base, path=str(plain))
    assert struct.unpack("<4s3I", plain.read_bytes()[:16])[:2] == (b"MSF1", 1), "The default version must not change"
    c.invoke("mesh.surface.save", id=base, path=str(full), blocks=["morphs", "zones", "skin"])
    data = full.read_bytes()
    assert struct.unpack("<4s3I", data[:16])[1] == 5
    # A reader skips the blocks it does not know.
    extra = folder / "extra.msf"
    extra.write_bytes(data + b"NEXT" + struct.pack("<Q", 5) + b"later")
    for path in (full, extra):
        obj = c.invoke("mesh.surface.load", path=str(path), name="back")["id"]
        same = [c.invoke("mesh.read", id=o, evaluated=True) for o in (base, obj)]
        assert all(same[0][k] == same[1][k] for k in ("positions", "indices", "uv")), path
        assert max(math.dist(a, b) for a, b in zip(same[0]["normals"], same[1]["normals"])) < 1e-6
        assert c.zone_list(obj) == c.zone_list(base)
        assert [c.invoke("rig.weights_read", id=o)["weights"] for o in (base, obj)][0] == c.invoke("rig.weights_read", id=obj)["weights"]
        assert [b["name"] for b in c.invoke("rig.inspect", id=obj)["bones"]] == ["Root", "Tip"]
    (folder / "cut.msf").write_bytes(data[:-9])
    reject("", c.invoke, "mesh.surface.load", path=str(folder / "cut.msf"))
    for options, version in ((dict(keep_uv=True), 2),):
        path = folder / f"v{version}.msf"
        c.invoke("mesh.surface.save", id=shape, path=str(path), **options)
        assert struct.unpack("<4s3I", path.read_bytes()[:16])[1] == version
        assert c.invoke("mesh.surface.load", path=str(path), name="old")["vertices"] == len(face()[0])


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="meshshade-face-") as directory, Client(str(cli)) as client:
        folder = Path(directory)
        zones(client, folder)
        region(client)
        compose(client)
        sides(client)
        contacts(client)
        canonical(client)
        projects(client, folder)
        morph_files(client, folder)
        surfaces(client, folder)
    print("Zones, zone morphs, contact tolerance and binary files passed")
