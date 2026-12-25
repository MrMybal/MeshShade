# SPDX-License-Identifier: GPL-3.0-or-later
"""The files that the MeshShadeUpdate plugin writes back, from a small mesh laid out as Unreal gives it."""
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

SIDE = 15


def reject(code, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except MeshShadeError as error:
        assert code in str(error.code), error
        return str(error)
    raise AssertionError("Invalid call succeeded")


def pack(kind, rows):
    flat = [value for row in rows for value in row]
    return struct.pack(f"<{len(flat)}{kind}", *flat)


def unpack(path, layout):
    return list(struct.iter_unpack(layout, path.read_bytes()))


def block(tag, data):
    return tag + struct.pack("<Q", len(data)) + data


class Head:
    """A dome of one metre and sixty, in centimetres, with the triangles turned as in Unreal."""

    def __init__(self):
        self.points, self.normals, self.faces = [], [], []
        for row in range(SIDE):
            for column in range(SIDE):
                x, z = column - SIDE // 2, row - SIDE // 2
                y = math.sqrt(400 - x * x - z * z)
                self.points.append(struct.unpack("<3f", struct.pack("<3f", x * 1.013, y - 8.3, 160.7 + z * .991)))
                self.normals.append((x / 20, y / 20, z / 20))
        for row in range(SIDE - 1):
            for column in range(SIDE - 1):
                a = row * SIDE + column
                self.faces += [(a, a + 1, a + SIDE), (a + 1, a + SIDE + 1, a + SIDE)]
        half = math.sqrt(.5)
        # The second bone stands turned by a quarter turn around Z, so the third one moves in other axes.
        turn = (0., 0., half, half)
        self.bones = [("root", -1, (0, 0, 0, 1), (0, 0, 0), (0, 0, 0, 1), (0, 0, 0)),
                      ("neck", 0, turn, (0, 1, 140), turn, (0, 1, 140)),
                      ("head", 1, (0, 0, 0, 1), (4, 0, 12), turn, (0, 5, 152))]

    def write(self, folder):
        """What UMeshShadeUpdateLibrary::ReadMesh leaves."""
        (folder / "Morphs").mkdir(parents=True)
        n = len(self.points)
        (folder / "xyz.f32").write_bytes(pack("f", self.points))
        (folder / "norm.f32").write_bytes(pack("f", self.normals))
        (folder / "tri.i32").write_bytes(pack("i", self.faces))
        one = (1., 1., 1.)
        (folder / "bones.bin").write_bytes(b"".join(struct.pack("<i20f", up, *q, *t, *one, *cq, *ct, *one) for _, up, q, t, cq, ct in self.bones))
        (folder / "bones.txt").write_text("".join(bone[0] + "\n" for bone in self.bones))
        self.targets = {"jawOpen": {v: (0, .1, -.5 - .01 * v) for v in range(40)}, "eyeBlinkLeft": {v: (0, .2, -.3) for v in range(180, 200)}}
        for name, moves in self.targets.items():
            (folder / "Morphs" / f"{name}.morph").write_bytes(b"".join(struct.pack("<i3f", v, *d) for v, d in moves.items()))
        places = [bone[5] for bone in self.bones] + [(0, 5, 160)]
        rig = {"max_influences": 8, "bones": [{"bone": i + 1, "parent": bone[1] + 1, "name": bone[0], "head": [c / 100 for c in places[i]],
                                                "tail": [c / 100 for c in places[i + 1]]} for i, bone in enumerate(self.bones)]}
        text = json.dumps(rig).encode()
        skin = struct.pack("<I", len(text)) + text + struct.pack("<QQ", n, 2 * n) + bytes([2] * n) + struct.pack("<IfIf", 3, .75, 2, .25) * n
        (folder / "surface.msf").write_bytes(struct.pack("<4sIII", b"MSF1", 5, n, len(self.faces)) + pack("f", [[c * .01 for c in p] for p in self.points]) +
            pack("i", self.faces) + block(b"UV0 ", pack("f", [(.5, .5)] * n)) + block(b"NORM", pack("f", self.normals)) + block(b"SKIN", skin))


def main(folder):
    head = Head()
    source = folder / "read"
    head.write(source)
    n = len(head.points)
    with Client(cli) as app:
        obj = app.invoke("mesh.surface.load", path=str(source / "surface.msf"), name="head")["id"]
        app.morph_load(obj, source / "Morphs", format="ue27", category="FacsExpression", weight=0)
        reference = app.invoke("object.duplicate", id=obj)["id"]

        # An untouched head changes nothing, for all the roundings from centimetres to metres.
        out = folder / "same"
        report = app.export_unreal_update(obj, out, source=source)
        assert report["moved"] == 0 and report["moved_bones"] == 0 and report["normals"] == 0 and report["vertices"] == n, report
        assert sorted(report["expressions"]) == sorted(head.targets) and report["zone"] == 60, report
        rows = unpack(out / "head.f32", "<10f")
        assert len(rows) == n and all(row[:3] == row[3:6] == point and row[9] == 0 for row, point in zip(rows, head.points))
        zone = (out / "zone.u8").read_bytes()
        assert len(zone) == n and all(zone[v] == (v < 40 or 180 <= v < 200) for v in range(n))
        for name, moves in head.targets.items():
            found = unpack(out / f"{name}.morph", "<i3f")
            assert [row[0] for row in found] == sorted(moves)
            assert max(math.dist(row[1:], moves[row[0]]) for row in found) < 1e-6
        assert not (out / "bones.f32").exists() and json.loads((out / "update.json").read_text())["format"] == "meshshade.unreal_update.v1"

        # A new shape, a corrected expression, and a bone that follows.
        shape = folder / "shape.msf"
        bump = {v: (0., .8 if v < 100 else 1.2, 0.) for v in range(90, 110)}
        after = [tuple(c + bump.get(v, (0, 0, 0))[k] for k, c in enumerate(p)) for v, p in enumerate(head.points)]
        shape.write_bytes(struct.pack("<4sIII", b"MSF1", 1, n, len(head.faces)) + pack("f", [[c * .01 for c in p] for p in after]) + pack("i", head.faces))
        pose = app.invoke("mesh.surface.load", path=str(shape), name="shape")["id"]
        app.morph_extract_delta(obj, pose, "nose", category="FaceIdentity", weight=1)
        smile = [tuple(c + (.4 if v in (120, 121) and k == 0 else 0) for k, c in enumerate(p)) for v, p in enumerate(head.points)]
        shape.write_bytes(struct.pack("<4sIII", b"MSF1", 1, n, len(head.faces)) + pack("f", [[c * .01 for c in p] for p in smile]) + pack("i", head.faces))
        pose = app.invoke("mesh.surface.load", path=str(shape), name="smile")["id"]
        app.morph_extract_delta(reference, pose, "mouthSmile", category="FacsExpression", weight=0)
        app.invoke("rig.bone_set", id=obj, bone=3, head=[.02, .05, 1.53], tail=[.02, .05, 1.6])
        out = folder / "new"
        report = app.export_unreal_update(obj, out, source=source)
        assert report["moved"] == len(bump) and abs(report["max_move_cm"] - 1.2) < 1e-4 and report["moved_bones"] == 1, report
        rows = unpack(out / "head.f32", "<10f")
        assert all(row[:3] == point for row, point in zip(rows, head.points))
        assert max(math.dist(row[3:6], point) for row, point in zip(rows, after)) < 3e-5
        assert all(row[3:6] == row[:3] for v, row in enumerate(rows) if v not in bump)
        shaded = [v for v, row in enumerate(rows) if row[9]]
        assert set(bump) <= set(shaded) and len(shaded) < 80
        # Unreal normals point out of the skin.
        assert all(abs(math.hypot(*rows[v][6:9]) - 1) < 1e-5 and sum(a * b for a, b in zip(rows[v][6:9], head.normals[v])) > .2 for v in shaded)
        assert len((out / "jawOpen.morph").read_bytes()) == 40 * 16
        # Two centimetres to the side and one up, in the axes of a neck turned by a quarter turn.
        bone = unpack(out / "bones.f32", "<8f")
        assert len(bone) == 1 and bone[0][0] == 2 and math.dist(bone[0][1:5], (0, 0, 0, 1)) < 1e-6 and math.dist(bone[0][5:], (4, -2, 13)) < 1e-3, bone

        assert "missing_bones" not in report
        app.invoke("rig.bone_set", id=obj, bone=2, name="other")
        report = app.export_unreal_update(obj, folder / "renamed", source=source)
        assert report["missing_bones"] == 1 and report["moved_bones"] == 1, report
        app.invoke("rig.bone_set", id=obj, bone=2, name="neck")

        # The head read earlier may stand in for the folder, but then the axes of the bones are not known.
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "other", reference=reference)
        app.invoke("rig.bone_set", id=obj, bone=3, head=[0, .05, 1.52], tail=[0, .05, 1.6])
        report = app.export_unreal_update(obj, folder / "other", reference=reference)
        assert report["moved"] == len(bump) and report["zone"] == 62, report     # What the old expression moved is cleared.
        other = unpack(folder / "other" / "head.f32", "<10f")
        assert max(math.dist(a[:6], b[:6]) for a, b in zip(rows, other)) < 5e-5

        # Refusals.
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x")
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x", source=source, reference=reference)
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x", source=source, max_move_cm=1)
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x", source=source, max_morph_cm=.4)
        reject("Morph", app.export_unreal_update, obj, folder / "x", source=source, names=["nothing"])
        assert not (folder / "x").exists()
        reject("UnrealUpdate", app.export_unreal_update, obj, out, source=source)
        reject("UnrealUpdate", app.export_unreal_update, obj, source, source=source, replace=True)
        report = app.export_unreal_update(obj, out, source=source, replace=True, names=["jawOpen"])
        assert report["expressions"] == ["jawOpen"] and not (out / "eyeBlinkLeft.morph").exists() and not (out / "bones.f32").exists()
        short = folder / "short"
        shutil.copytree(source, short)
        (short / "xyz.f32").write_bytes(pack("f", head.points[:-1]))
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x", source=short)
        shutil.copy(source / "xyz.f32", short / "xyz.f32")
        (short / "tri.i32").write_bytes(pack("i", head.faces[1:] + head.faces[:1]))
        reject("UnrealUpdate", app.export_unreal_update, obj, folder / "x", source=short)


with tempfile.TemporaryDirectory() as temporary:
    main(Path(temporary))
print("unreal update passed")
