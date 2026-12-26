# SPDX-License-Identifier: GPL-3.0-or-later
"""Calibrated photos, contour gaps and processor pictures, on small meshes made here."""
import json
import math
from pathlib import Path
import struct
import sys
import tempfile
import zlib

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError


def reject(code, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except MeshShadeError as error:
        assert code in str(error.code), error
        return str(error)
    raise AssertionError("Invalid call succeeded")


def png(path, width, height, color=(120, 90, 80)):
    rows = b"".join(b"\0" + bytes(color) * width for _ in range(height))
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    return path


def read_png(path):
    """Eight bit RGB rows, for the filters stb writes."""
    data, at, packed = path.read_bytes(), 8, b""
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        if kind == b"IHDR":
            width, height, bits, color = struct.unpack(">IIBB", body[:10])
            assert (bits, color) == (8, 2)
        elif kind == b"IDAT":
            packed += body
        at += size + 12
    raw, stride, rows = zlib.decompress(packed), width * 3, []
    previous = bytearray(stride)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a, b, c = line[i - 3] if i > 2 else 0, previous[i], previous[i - 3] if i > 2 else 0
            if kind == 4:
                p = a + b - c
                near = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            else:
                near = (0, a, b, (a + b) // 2)[kind]
            line[i] = (line[i] + near) & 255
        rows.append(line)
        previous = line
    return width, height, rows


# The camera as it is written in the file format: points are rows, in centimetres.
def matmul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def turn(camera):
    c, s = math.cos, math.sin
    p, y, r = camera["pitch"], camera["yaw"], camera["roll"]
    z = [[c(y), s(y), 0], [-s(y), c(y), 0], [0, 0, 1]]
    x = [[1, 0, 0], [0, c(p), s(p)], [0, -s(p), c(p)]]
    t = [[c(r), 0, -s(r)], [0, 1, 0], [s(r), 0, c(r)]]
    return matmul(matmul(z, x), t)


def project(point, camera, origin=(0, 0, 160), pivot=(0, 6, -3), front=-1):
    x = [100 * point[0] - origin[0] - pivot[0], front * 100 * point[1] - origin[1] - pivot[1], 100 * point[2] - origin[2] - pivot[2]]
    m = turn(camera)
    q = [sum(x[i] * m[i][j] for i in range(3)) for j in range(3)]
    k = camera["px_per_cm"] / (1 - q[1] / camera["distance_cm"])
    return [camera["centre_px"][0] + k * q[0], camera["centre_px"][1] - k * q[2]]


cameras = {
    "face": dict(pitch=.03, yaw=.02, roll=-.015, px_per_cm=43., centre_px=[593., 710.], distance_cm=171.),
    "trois_quarts": dict(pitch=-.04, yaw=-.55, roll=.02, px_per_cm=22.5, centre_px=[410., 408.], distance_cm=158.),
    "profil": dict(pitch=.02, yaw=-1.52, roll=.01, px_per_cm=22.5, centre_px=[402., 408.], distance_cm=166.)}
poses = dict(face="front", trois_quarts="three_quarter", profil="profile")
sizes = dict(face=(1024, 1536), trois_quarts=(800, 900), profil=(800, 900))


def head(front=-1, rings=48, sides=64, change=lambda p: p):
    """An egg with a nose, 1.6 m above the ground. The left of the subject is +X."""
    points = [[0, 0, 1.6 + .125], [0, 0, 1.6 - .125]]
    for i in range(1, rings):
        t = math.pi * i / rings
        for j in range(sides):
            a = 2 * math.pi * j / sides
            x, y, z = .078 * math.sin(t) * math.cos(a), .098 * math.sin(t) * math.sin(a), .125 * math.cos(t)
            if y > 0:
                y += .03 * math.exp(-(x / .015) ** 2 - ((z + .02) / .03) ** 2)
            points.append([x, front * y, 1.6 + z])
    triangles = []
    for j in range(sides):
        n = (j + 1) % sides
        triangles += [0, 2 + j, 2 + n, 1, 2 + (rings - 2) * sides + n, 2 + (rings - 2) * sides + j]
        for i in range(rings - 2):
            a, b = 2 + i * sides + j, 2 + i * sides + n
            triangles += [a, a + sides, b, b, a + sides, b + sides]
    return [list(change(p)) for p in points], triangles


def pick(points, front=-1):
    """Vertices spread over the front and the right of the subject, which the three photos show."""
    wanted = [(0, .127, -.02), (0, .1, .03), (0, .09, -.06), (0, .07, -.09), (.03, .09, .02), (-.03, .09, .02), (.05, .075, .02), (-.05, .075, .02),
              (.02, .09, -.05), (-.02, .09, -.05), (-.076, 0, 0), (-.074, -.01, .03), (-.074, 0, -.04), (.04, .07, -.06), (-.04, .07, -.06),
              (0, .06, .1), (-.06, .04, .06), (.06, .04, .06), (-.03, .05, -.1), (.03, .05, -.1)]
    return {f"p{k}": min(range(len(points)), key=lambda i: math.dist(points[i], (x, front * y, 1.6 + z)))
            for k, (x, y, z) in enumerate(wanted)}


def add_photos(c, obj, folder, marks, shown, front=-1, chosen=cameras, **extra):
    for name in chosen:
        path = png(folder / f"{name}.png", *sizes[name])
        c.photo_load(obj, path, name, pose=poses[name], front="+y" if front > 0 else "-y", **extra)
        c.photo_mark(obj, name, [dict(name=n, vertex=v, px=project(shown[v], cameras[name], front=front)) for n, v in marks.items()])


def near(a, b, limit):
    assert abs(a - b) <= limit, (a, b)


def calibration(c, folder):
    for front in (-1, 1):
        points, triangles = head(front)
        obj = c.invoke("mesh.create", name="head", positions=points, indices=triangles)["id"]
        marks = pick(points, front)
        add_photos(c, obj, folder, marks, points, front, origin=[0, 0, 160], pivot=[0, 6, -3])
        report = c.photo_solve(obj)
        for view in report["views"]:
            expected, found = cameras[view["name"]], view["camera"]
            # The expected yaw and distance pull a little. The points still land within a few hundredths of a millimetre.
            assert view["rms_mm"] < .08, view
            for key, limit in (("pitch", .004), ("yaw", .006), ("roll", .004), ("distance_cm", 12)):
                near(found[key], expected[key], limit)
            near(found["px_per_cm"], expected["px_per_cm"], .02 * expected["px_per_cm"])
            assert not any(e.get("misplaced") for e in view["errors"])
    # Any distance the tool accepts gives a camera, up to a long lens and an orthographic picture.
    points, triangles = head()
    for distance in (4000, 6000, 1000000):
        obj = c.invoke("mesh.create", name="far", positions=points, indices=triangles)["id"]
        camera = dict(cameras["face"], distance_cm=float(distance))
        c.photo_load(obj, png(folder / "far.png", *sizes["face"]), "face", pose="front", distance=distance, origin=[0, 0, 160], pivot=[0, 6, -3])
        c.photo_mark(obj, "face", [dict(name=n, vertex=v, px=project(points[v], camera)) for n, v in pick(points).items()])
        view, = c.photo_solve(obj)["views"]
        assert view["rms_mm"] < .08 and view["camera"]["distance_cm"] > 3000, (distance, view)
        c.invoke("object.remove", id=obj)
    # Without an origin the pivot goes to the middle of the landmarks. The pictures stay the same.
    points, triangles = head()
    obj = c.invoke("mesh.create", name="free", positions=points, indices=triangles)["id"]
    marks = pick(points)
    add_photos(c, obj, folder, marks, points)
    assert all(v["rms_mm"] < .08 for v in c.photo_solve(obj)["views"])
    assert abs(c.photo_list(obj)["origin_cm"][2] - 160) < 10
    # A badly placed landmark is named, and moving it back repairs the view.
    wrong = project(points[marks["p4"]], cameras["face"])
    c.photo_mark(obj, "face", [dict(name="p4", px=[wrong[0] + 60, wrong[1]])])
    errors = c.photo_solve(obj, views=["face"])["views"][0]["errors"]
    assert [e["name"] for e in errors if e.get("misplaced")] == ["p4"], errors
    c.photo_mark(obj, "face", [dict(name="p4", px=wrong)])
    assert c.photo_solve(obj, views=["face"])["views"][0]["rms_mm"] < .08
    # The model point may come from another photo, a position on the surface, or a triangle.
    c.photo_mark(obj, "profil", [dict(name="p4", remove=True)])
    c.photo_mark(obj, "profil", [dict(name="p4", px=[1, 2]), dict(name="free", px=[3, 4], position=[0, -.2, 1.58]),
                                 dict(name="three", px=[5, 6], vertices=triangles[:3], weights=[.2, .3, .5])])
    reject("Photo", c.photo_mark, obj, "profil", [dict(name="unknown", px=[1, 2])])
    reject("Photo", c.photo_mark, obj, "profil", [dict(name="far", px=[1, 2], vertex=len(points))])
    for name in ("p4", "free", "three"):
        c.photo_mark(obj, "profil", [dict(name=name, remove=True)])
    reject("Photo", c.photo_solve, obj, views=["profil", "absent"])
    c.photo_load(obj, folder / "face.png", "empty")
    reject("Photo", c.photo_solve, obj, views=["empty"])
    c.invoke("view.photo.remove", id=obj, view="empty")
    return obj


def identity(c, folder):
    """A face away from the photo needs its shape and its camera together."""
    points, triangles = head()
    wide = lambda p: (p[0] * 1.12, p[1], p[2])
    long = lambda p: (p[0], p[1], 1.6 + (p[2] - 1.6) * 1.1)
    obj = c.invoke("mesh.create", name="mean", positions=points, indices=triangles)["id"]
    for name, change in (("wide", wide), ("long", long)):
        other = c.invoke("mesh.create", name=name, positions=head(change=change)[0], indices=triangles)["id"]
        c.morph_extract_delta(obj, other, name, category="FaceIdentity")
        c.invoke("object.remove", id=other)
    subject = [[p[0] * (1 + .12 * 1.5), p[1], 1.6 + (p[2] - 1.6) * (1 - .1 * .7)] for p in points]
    marks = pick(points)
    add_photos(c, obj, folder, marks, subject, origin=[0, 0, 160])
    alone = {v["name"]: v["rms_mm"] for v in c.photo_solve(obj)["views"]}
    report = c.photo_solve(obj, identity=["wide", "long"], pull=.01)
    near(report["identity"]["wide"], 1.5, .05)
    near(report["identity"]["long"], -.7, .05)
    for view in report["views"]:
        assert view["rms_mm"] < .2 < alone[view["name"]], (view, alone)
    weights = {m["name"]: m["weight"] for m in c.invoke("scene.inspect")["objects"][-1]["morphs"]}
    near(weights["wide"], 1.5, .05)
    strong = c.photo_solve(obj, identity=["wide", "long"], pull=1e5)["identity"]
    assert max(map(abs, strong.values())) < .1, strong
    reject("Morph", c.photo_solve, obj, identity=["absent"])


def document(c, folder, obj):
    """Photos live in the project, the shared file and the view."""
    before = c.photo_list(obj)
    c.invoke("view.set", yaw=.3)
    c.photo_show(obj, "face", mode="split", opacity=.7, zoom=2, centre=[.4, .6])
    shown = c.invoke("view.inspect")["photo"]
    assert shown["view"] == "face" and shown["mode"] == "split" and abs(shown["zoom"] - 2) < 1e-6
    project_file = folder / "project.meshshade"
    c.invoke("scene.save", path=str(project_file))
    saved = json.loads(project_file.read_text("utf-8"))
    stored = next(o for o in saved["objects"] if o["id"] == obj)["photos"]
    assert saved["version"] == 12 and stored["views"][0]["image"] == "face.png", stored["views"][0]["image"]
    c.invoke("scene.open", path=str(project_file))
    assert c.invoke("view.inspect")["photo"] == shown, (c.invoke("view.inspect"), shown)
    assert c.photo_list(obj) == before, (c.photo_list(obj)["views"][0], before["views"][0])
    c.invoke("view.set", yaw=.1)
    assert "photo" not in c.invoke("view.inspect")
    c.photo_show(obj, "profil")
    c.photo_show(obj)
    assert "photo" not in c.invoke("view.inspect")
    reject("Photo", c.photo_show, obj, "absent")
    # Undo restores a removed photo.
    c.photo_remove(obj, "profil")
    assert len(c.photo_list(obj)["views"]) == 2
    c.invoke("history.undo")
    assert c.photo_list(obj) == before

    shared = folder / "photos" / "views.json"
    shared.parent.mkdir()
    c.photo_save(obj, shared)
    reject("Photo", c.photo_save, obj, shared)
    data = json.loads(shared.read_text("utf-8"))
    assert data["schema"] == "meshshade.photo_views.v1" and data["views"][0]["image"] == "../face.png"
    # The equations of the format, applied to the numbers in the file.
    points = c.invoke("mesh.read", id=obj)["positions"]
    for view in data["views"]:
        for mark in view["landmarks"].values():
            p = project(points[mark["vertex"]], view, data["origin"], data["pivot"])
            assert math.dist(p, mark["px"]) / view["px_per_cm"] * 10 < .1, (p, mark)
    c.photo_open(obj, shared)
    assert c.photo_list(obj) == before
    # A file from another program only has the documented fields, and looks towards +Y.
    plain = {"schema": "meshshade.photo_views.v1", "units": "cm", "origin": [0, 0, 160], "pivot": [0, 6, -3], "views": [
        dict(cameras["face"], name="face", image="absent.png", size_px=[1024, 1536], landmarks={"tip": {"px": [593, 760], "vertex": 12}},
             contours=[{"name": "machoire_G", "outside": "right", "px": [[700, 900], [690, 930]]}])]}
    shared.write_text(json.dumps(plain), "utf-8")
    front_points, triangles = head(1)
    raw = c.invoke("mesh.create", name="raw", positions=front_points, indices=triangles)["id"]
    opened = c.photo_open(raw, shared)
    expected = math.dist(project(front_points[12], cameras["face"], front=1), [593, 760]) / 43 * 10
    near(opened["views"][0]["errors"][0]["mm"], expected, 1e-3)
    assert opened["front"] == "+y" and len(opened["missing_images"]) == 1 and opened["views"][0]["contours"] == ["machoire_G"]
    for damage in ({"schema": "other"}, {"units": "m"}, {"views": [dict(plain["views"][0], size_px=[0, 4])]},
                   {"views": [dict(plain["views"][0], landmarks={"a": {"px": [1, 2], "vertex": 10 ** 6}})]},
                   {"views": [plain["views"][0]] * 2}):
        shared.write_text(json.dumps({**plain, **damage}), "utf-8")
        reject("PhotoFile", c.photo_open, raw, shared)
    # Landmarks follow the surface when the triangles change.
    c.invoke("mesh.subdivide", id=obj)
    after = c.photo_list(obj)
    for a, b in zip(before["views"], after["views"]):
        assert abs(a["rms_mm"] - b["rms_mm"]) < 1.5, (a["rms_mm"], b["rms_mm"])
    c.invoke("history.undo")


def ball(radius, centre=(0, -.06, 1.57), rings=192, sides=384):
    points = [[centre[0], centre[1], centre[2] + radius], [centre[0], centre[1], centre[2] - radius]]
    for i in range(1, rings):
        t = math.pi * i / rings
        points += [[centre[0] + radius * math.sin(t) * math.cos(2 * math.pi * j / sides), centre[1] + radius * math.sin(t) * math.sin(2 * math.pi * j / sides),
                    centre[2] + radius * math.cos(t)] for j in range(sides)]
    triangles = []
    for j in range(sides):
        n = (j + 1) % sides
        triangles += [0, 2 + j, 2 + n, 1, 2 + (rings - 2) * sides + n, 2 + (rings - 2) * sides + j]
        for i in range(rings - 2):
            a, b = 2 + i * sides + j, 2 + i * sides + n
            triangles += [a, a + sides, b, b, a + sides, b + sides]
    return points, triangles


def silhouette(radius, centre, camera, count=720):
    """Pixels where the rays of the camera graze a sphere."""
    m = turn(camera)
    eye = [camera["distance_cm"] * m[i][1] + (0, 6, 157)[i] for i in range(3)]
    middle = [100 * centre[0], -100 * centre[1], 100 * centre[2]]
    away = [middle[i] - eye[i] for i in range(3)]
    length = math.hypot(*away)
    d = [v / length for v in away]
    e = [d[1], -d[0], 0]
    size = math.hypot(*e)
    e = [v / size for v in e]
    f = [d[1] * e[2] - d[2] * e[1], d[2] * e[0] - d[0] * e[2], d[0] * e[1] - d[1] * e[0]]
    r = 100 * radius
    near_, wide = r * r / length, r * math.sqrt(1 - (r / length) ** 2)
    line = []
    for k in range(count + 1):
        a = 2 * math.pi * k / count
        p = [middle[i] - near_ * d[i] + wide * (math.cos(a) * e[i] + math.sin(a) * f[i]) for i in range(3)]
        line.append(project([p[0] / 100, -p[1] / 100, p[2] / 100], camera))
    return line


def gaps(c, folder):
    centre = (.01, -.05, 1.58)
    points, triangles = ball(.09, centre)
    obj = c.invoke("mesh.create", name="ball", positions=points, indices=triangles)["id"]
    shared = folder / "ball.json"
    views = []
    for name, camera in cameras.items():
        png(folder / f"{name}.png", *sizes[name])
        views.append(dict(camera, name=name, image=f"{name}.png", size_px=sizes[name], contours=[
            {"name": "bord", "inside_px": project(centre, camera), "px": silhouette(.09, centre, camera)}]))
    shared.write_text(json.dumps({"schema": "meshshade.photo_views.v1", "units": "cm", "origin": [0, 0, 160], "front": "-y", "views": views}), "utf-8")
    c.photo_open(obj, shared)
    report = c.photo_measure(obj)
    assert report["image"]["mime"].startswith("image/")
    for view in report["views"]:
        row = view["contours"][0]
        assert abs(row["max_mm"]) < .05 and not row["missed"] and row["model"] == "on the line", row
    revision = c.invoke("scene.inspect")["document_stamp"]
    # Two millimetres more or less all around, then on one side of a head.
    for change in (.002, -.002):
        other = c.invoke("mesh.create", name="other", positions=ball(.09 + change, centre)[0], indices=triangles)["id"]
        c.photo_open(other, shared)
        picture = folder / f"gap{change > 0}.png"
        for view in c.photo_measure(other, path=picture)["views"]:
            row = view["contours"][0]
            near(row["mean_mm"], 1000 * change, .03)
            near(row["max_mm"], 1000 * change, .06)
            assert row["model"] == ("too wide" if change > 0 else "too narrow")
        assert picture.stat().st_size
        c.invoke("object.remove", id=other)
    c.photo_contour(obj, "face", "bord", thickness_mm=1.)
    near(c.photo_measure(obj, views=["face"])["views"][0]["contours"][0]["mean_mm"], 1, .03)
    c.photo_contour(obj, "face", "bord", thickness_mm=0.)

    head_points, head_triangles = head(rings=96, sides=192)
    grown = [[p[0] + (.002 * min(1, p[0] / .03) if p[0] > 0 else 0), p[1], p[2]] for p in head_points]
    before, after = (c.invoke("mesh.create", name=n, positions=p, indices=head_triangles)["id"] for n, p in (("before", head_points), ("after", grown)))
    camera = cameras["face"]
    line = [project([(.078 * math.sin(t) if side > 0 else -.078 * math.sin(t)), 0, 1.6 + .125 * math.cos(t)], camera)
            for side in (1, -1) for t in [math.pi * (.35 + .3 * k / 40) for k in range(41)]]
    for item in (before, after):
        c.photo_open(item, shared)
        c.photo_contour(item, "face", "joue_G", line[:41], outside="right")
        c.photo_contour(item, "face", "joue_D", line[41:], outside="left")
    rows = [{r["name"]: r["mean_mm"] for r in c.photo_measure(i, views=["face"], contours=["joue_G", "joue_D"])["views"][0]["contours"]} for i in (before, after)]
    near(rows[1]["joue_G"] - rows[0]["joue_G"], 2, .08)
    near(rows[1]["joue_D"] - rows[0]["joue_D"], 0, .02)

    # An edge in front of something else still counts. Something touching it hides it, until a zone names the part that was traced.
    wall, offset = [], len(head_points)
    for x in (-.3, .3):
        for z in (1.3, 1.9):
            wall.append([x, .2, z])
    both = c.invoke("mesh.create", name="wall", positions=head_points + wall, indices=head_triangles + [offset, offset + 1, offset + 2, offset + 2, offset + 1, offset + 3])["id"]
    touching = c.invoke("mesh.create", name="touching", positions=head_points + [[x, 0, z] for x, _, z in wall], indices=c.invoke("mesh.read", id=both)["indices"])["id"]
    for item in (both, touching):
        c.photo_open(item, shared)
        c.photo_contour(item, "face", "joue_G", line[:41], outside="right")
    row = c.photo_measure(both, views=["face"], contours=["joue_G"])["views"][0]["contours"][0]
    near(row["mean_mm"], rows[0]["joue_G"], .001)
    row = c.photo_measure(touching, views=["face"], contours=["joue_G"])["views"][0]["contours"][0]
    assert row["missed"] and not row["samples"], row
    both = touching
    c.invoke("mesh.clear_mask", id=both)
    c.invoke("mesh.region.protect", id=both, min=[-.15, -1, 1.4], max=[.15, 1, 1.8], falloff=0, apply=True)
    c.zone_store(both, "tete")
    c.photo_contour(both, "face", "joue_G", zone="tete")
    row = c.photo_measure(both, views=["face"], contours=["joue_G"])["views"][0]["contours"][0]
    near(row["mean_mm"], rows[0]["joue_G"], .001)
    assert c.invoke("scene.inspect")["document_stamp"] > revision
    reject("Photo", c.photo_measure, obj, contours=["absent"])
    return obj, centre


def rim(shape, rings, sides, camera, low, high, side):
    """Outline of the head on one side of a photo, from the furthest point of each ring."""
    line = []
    for i in range(1, rings):
        ring = [project(p, camera) for p in shape[2 + (i - 1) * sides:2 + i * sides]]
        best = max(ring, key=lambda p: side * p[0])
        if low < 1.6 + .125 * math.cos(math.pi * i / rings) < high:
            line.append(best)
    return line


def fitting(c, folder):
    """A head brought onto the photos of another one."""
    def wanted(p):
        x, y, z = p
        jaw = math.exp(-((z - 1.55) / .03) ** 2)
        nose = math.exp(-(x / .02) ** 2 - ((z - 1.58) / .03) ** 2) if y < 0 else 0
        return x * (1 + .05 * jaw), y - .004 * nose, z

    # A light mesh has a node at each vertex. The other one is moved by fewer nodes.
    for rings, sides in ((48, 64), (150, 200)):
        points, triangles = head(rings=rings, sides=sides)
        target = [list(wanted(p)) for p in points]
        eye_points, eye_triangles = ball(.01, (.03, -.075, 1.62), 8, 12)
        whole = points + eye_points
        obj = c.invoke("mesh.create", name="start", positions=whole, indices=triangles + [i + len(points) for i in eye_triangles])["id"]
        # The skull and the back stay.
        c.invoke("mesh.region.protect", id=obj, min=[-1, -1, 1], max=[1, .02, 1.66], falloff=0, apply=True)
        c.zone_store(obj, "visage")
        c.invoke("mesh.clear_mask", id=obj)
        c.invoke("mesh.region.protect", id=obj, min=[-1, -1, 1], max=[1, 1, 1.49], falloff=0, apply=True)
        c.zone_store(obj, "menton")
        c.invoke("mesh.clear_mask", id=obj)
        marks = pick(points)
        add_photos(c, obj, folder, marks, target, origin=[0, 0, 160])
        for name in cameras:
            c.photo_contour(obj, name, "bord", rim(target, rings, sides, cameras[name], 1.5, 1.64, 1), outside="right")
        c.photo_contour(obj, "face", "bord_D", rim(target, rings, sides, cameras["face"], 1.5, 1.64, -1), outside="left")
        c.photo_solve(obj)
        before = c.photo_list(obj)
        stamp = c.invoke("scene.inspect")["document_stamp"]
        report = c.photo_fit(obj, "visage", stiffness=.002)
        assert not report["applied"] and c.invoke("scene.inspect")["document_stamp"] == stamp and c.photo_list(obj) == before
        assert report["flipped_faces"] == 0 and ("node_spacing_mm" in report) == (rings > 48) and 2 < report["max_move_mm"] < 7, report
        for view in report["views"]:
            assert view["landmarks_mm"]["after"] < .35 < view["landmarks_mm"]["before"], view
            for row in view["contours"]:
                assert row["after_mm"] < .25 and row["after_mm"] < row["before_mm"], view
        reject("SceneChanged", c.photo_fit, obj, "visage", expected_document_stamp=stamp + 1)
        report = c.photo_fit(obj, "visage", lock=["menton"], stiffness=.002, apply=True, expected_document_stamp=stamp)
        assert report["applied"] and report["morph"] == "photo_fit"
        neutral = c.invoke("mesh.read", id=obj)["positions"]
        fitted = c.invoke("mesh.read", id=obj, evaluated=True)["positions"]
        move = [math.dist(a, b) for a, b in zip(neutral, fitted)]
        assert neutral == c.invoke("mesh.read", id=obj)["positions"] and max(move) > .002
        for p, d in zip(whole, move):
            if p[1] > .02 + 1e-6 or p[2] > 1.66 + 1e-6 or p[2] < 1.49 - 1e-6:
                assert d == 0, (p, d)
        tip = marks["p0"]
        assert math.dist(fitted[tip], target[tip]) < .0015 < math.dist(neutral[tip], target[tip])
        # The eye keeps its shape and moves with the skin around it.
        shift = [[b - a for a, b in zip(p, q)] for p, q in zip(neutral[len(points):], fitted[len(points):])]
        assert max(math.dist(s, shift[0]) for s in shift) < 1e-6
        # No step and no crease where the zone ends: the displacement leaves zero slowly.
        column = [2 + i * sides + sides // 4 for i in range(rings - 1)]
        slope = [abs(move[a] - move[b]) / math.dist(whole[a], whole[b]) for a, b in zip(column, column[1:])]
        first = next(i for i, s in enumerate(slope) if s > 0)
        assert slope[first] < .15 * max(slope), (slope[first], max(slope))
        c.morph_apply(obj, "photo_fit", 0)
        assert c.invoke("mesh.read", id=obj, evaluated=True)["positions"] == neutral
        # A second run starts from the shape without the first one. Undo gives the photos their cameras back.
        assert abs(c.photo_fit(obj, "visage", lock=["menton"], stiffness=.002)["max_move_mm"] - report["max_move_mm"]) < .2
        c.invoke("history.undo")
        c.invoke("history.undo")
        assert c.photo_list(obj) == before and not c.invoke("scene.inspect")["objects"][-1].get("morphs")
    c.photo_fit(obj, "visage", lock=["menton"], stiffness=.002, output="mesh", apply=True)
    written = c.invoke("mesh.read", id=obj)["positions"]
    assert max(math.dist(a, b) for a, b in zip(written, fitted)) < 1e-6
    c.invoke("history.undo")

    # Only the left side is on the photo. Without asymmetry the right side follows it.
    c.photo_mark(obj, "face", [dict(name="p18", remove=True)])
    options = dict(views=["face"], contours=["bord"], landmarks=[], stiffness=.02, apply=True)
    sides_of = {}
    for keep in (0, 1):
        c.photo_fit(obj, "visage", keep_asymmetry=keep, **options)
        moved = c.invoke("mesh.read", id=obj, evaluated=True)["positions"]
        ring = [2 + (rings * 6 // 10) * sides + k for k in range(sides)]
        left, right = (max((s * (moved[i][0] - neutral[i][0]) for i in ring if s * neutral[i][0] > 0)) for s in (1, -1))
        sides_of[keep] = left, right
        c.invoke("history.undo")
    assert sides_of[0][1] > .9 * sides_of[0][0] > .0005 and sides_of[1][1] < .3 * sides_of[1][0], sides_of
    # A line traced on the wrong place is named.
    line = [[u + 60, v] for u, v in rim(target, rings, sides, cameras["face"], 1.5, 1.64, 1)]
    c.photo_contour(obj, "face", "bord", line)
    message = reject("PhotoFit", c.photo_fit, obj, "visage", max_move_mm=8)
    assert "bord" in message and "face" in message and "mm" in message, message
    reject("PhotoFit", c.photo_fit, obj, "visage", lock=["visage"])
    reject("Photo", c.photo_fit, obj, "visage", contours=["absent"])
    reject("Zone", c.photo_fit, obj, "absent")


def pictures(c, folder, obj, centre):
    """The picture shows the sphere where the camera sees it."""
    path = folder / "preview.png"
    report = c.preview_image(obj, path=path, views=["face"], size=400)
    assert "image" not in report and (report["width"], report["height"]) == (400, 400)
    x0, y0, x1, _ = report["cells"][0]["window_px"]
    scale = 400 / (x1 - x0)
    line = [((u - x0) * scale, (v - y0) * scale) for u, v in silhouette(.09, centre, cameras["face"], 360)]
    width, height, rows = read_png(path)
    # The label covers the first corner.
    drawn = [(x, y) for y in range(height) for x in range(40 if y < 20 else 0, width) if rows[y][3 * x:3 * x + 3] != bytearray((90, 90, 90))]
    for axis in range(2):
        near(min(p[axis] for p in drawn), min(p[axis] for p in line), 1.5)
        near(max(p[axis] for p in drawn) + 1, max(p[axis] for p in line), 1.5)
    pair = c.preview_image(obj, views=["face", "profil"], size=160, side_by_side=True)
    assert [cell.get("photo", False) for cell in pair["cells"]] == [True, False] * 2 and pair["image"]["width"] == 2 * 162 - 2
    assert c.preview_image(obj, size=128)["cells"][0]["view"] == "face"

    points, triangles = head()
    model = c.invoke("mesh.create", name="straight", positions=points, indices=triangles)["id"]
    smile = c.invoke("mesh.create", name="smile", positions=head(change=lambda p: (p[0] * 1.2, p[1], p[2]))[0], indices=triangles)["id"]
    c.morph_extract_delta(model, smile, "smile")
    sheet = c.preview_image(model, size=96, views=["front", "right", "top"], poses=[{"name": "rest", "weights": {}}, {"name": "smile", "weights": {"smile": 1}}])
    assert [(cell["pose"], cell["column"], cell["row"]) for cell in sheet["cells"]][3] == ("smile", 0, 1)
    assert c.invoke("scene.inspect")["objects"][-2]["morphs"][0]["weight"] == 0
    c.invoke("mesh.region.protect", id=model, min=[-1, -1, 1.6], max=[1, 1, 2], falloff=0, apply=True)
    c.zone_store(model, "haut")
    c.preview_image(model, size=96, views=["front"], frame="haut")
    reject("Preview", c.preview_image, model, views=["absent"])
    reject("Zone", c.preview_image, model, frame="absent")


def main():
    with tempfile.TemporaryDirectory(prefix="meshshade-photo-") as scratch, Client(cli) as client:
        folder = Path(scratch).resolve()
        model = calibration(client, folder)
        document(client, folder, model)
        client.invoke("scene.new")
        identity(client, folder)
        client.invoke("scene.new")
        sphere = gaps(client, folder)
        pictures(client, folder, *sphere)
        client.invoke("scene.new")
        fitting(client, folder)
    print("Photo calibration, contour gaps, fitting and processor pictures passed")


if __name__ == "__main__":
    main()
