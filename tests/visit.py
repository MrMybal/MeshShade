# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the actual visit reader, routing, collisions and lift controller without a GPU or a project."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def fixture(folder, mode):
    # Two decks joined at (6,2). There is a wall at x=4 with a single door.
    # In the negative case only diagonal corners touch the door.
    masks = []
    for z in (0, 4):
        cells = {(x,y) for x in range(1,8) for y in range(1,7) if x != 4 or y == 5}
        if mode == "corner" and not z:
            cells.remove((3,5))
        if mode == "sealed" and not z:
            cells.remove((4,5))
        bits = sum(1 << (x+9*y) for x,y in cells)
        masks.append(bits.to_bytes(9, "little"))
    access = [[z, str(z), [6,2,z]] for z in (0,4)]
    points = [dict(name="Landing", kind="Hall", zone="A", region=str(z), at=[1,2,z], yaw=0) for z in (0,4)]
    data = dict(name="Test", source="Test", grid=[9,8,1,0,0], levels=[0,4], lifts=[
        dict(name="Lift", zone="B", access=access)], points=points, start=[2,2,0,"0",0], meshes=[], instances=[])
    if mode == "off_grid":
        points[1]["at"][0] = 9
    header = json.dumps(data).encode()
    file = folder / "test.walk"
    payload = struct.pack("<8sI",b"MSWALK01",len(header)) + header + b"".join(masks)
    file.write_bytes(payload[:-1] if mode == "truncated" else payload)
    return file


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    for mode in ("open", "corner", "sealed", "off_grid", "truncated"):
        source, out = fixture(folder, mode), folder / (mode+".json")
        p = subprocess.run([sys.argv[1],"--check-visit",source,out], capture_output=True, timeout=15)
        if mode == "open":
            assert p.returncode == 0, p.stderr
            data = json.loads(out.read_text("utf8"))
            assert data["destinations"] == data["collision_tests"] == data["pairs"] == 2, data
            assert data["segments"] == 3 and data["rides"] == 1, data
        else:
            assert p.returncode == 1 and not out.exists(), (mode,p.stderr)
            if mode in ("corner","sealed"):
                assert b"Unreachable" in p.stderr, p.stderr
        print(mode, "OK")
