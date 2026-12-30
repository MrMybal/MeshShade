# SPDX-License-Identifier: GPL-3.0-or-later
"""One wall, a fixed freight lane and a durable centre-anchored opening."""
import json
import math
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from build_transit import Client, crossing
from meshshade_sdk import MeshShadeError, PlanPreviews


def refused(c, tool, **args):
    before = c.invoke("scene.inspect")
    try:
        c.invoke(tool, **args)
    except MeshShadeError as exc:
        assert c.invoke("scene.inspect") == before
        return exc.code
    raise AssertionError(f"{tool} should have failed")


def check(c, width, clear, yaw):
    result = c.invoke("plan.validate")
    assert result["clear"] is clear and result["width"] == width, result
    assert result["state"] == ("clear" if clear else "conflict")
    assert result["coverage"] == "host_opening_only"
    report = c.invoke("plan.inspect", id="o17")
    assert report["passage"] == result
    scene = c.invoke("scene.inspect")
    assert report["revision"] == scene["revision"]
    assert report["plan"]["routes"] == crossing(yaw)["routes"]
    wall, = scene["objects"]
    assert wall["id"] == result["wall_object"]
    opening, = wall["design"]["openings"]
    assert opening["id"] == result["bim_opening"]
    assert opening["width"] == width and opening["offset"] == result["offset"]
    assert wall.get("rotation", [0, 0, 0])[2] == yaw
    # Independent triangle test in wall-local coordinates, including the 9 cm allowances.
    surface = c.invoke("mesh.clearance.validate", id=wall["id"],
                       min=[-3.37, -.7, -2.819], max=[3.37, .7, .42])
    assert surface["surface_clear"] is clear, (result, surface)
    return (wall["id"], wall["design"]["ifc_uuid"], opening["id"], opening["ifc_uuid"])


def test(c, folder, yaw):
    c.invoke("scene.new", reset_history=True)
    revision = c.invoke("plan.inspect")["revision"]
    for field, key, value in [("walls", "level", "absent"), ("routes", "yaw_deg", 90),
                              ("openings", "id", "w17"), ("loads", "clearance_half_xy", [1.46, 1.6])]:
        bad = crossing(yaw)
        bad[field][0][key] = value
        assert refused(c, "plan.apply", expected_revision=revision, plan=bad) == "InvalidPlan"

    result = c.invoke("plan.apply", expected_revision=revision, plan=crossing(yaw))
    assert result["offset"] == 3 and math.isclose(result["left_gap"], 1.63)
    identifiers = check(c, 10, True, yaw)
    wall = identifiers[0]
    angle = math.radians(yaw)
    x, y = 265, -18.68
    expected = [math.cos(angle)*x - math.sin(angle)*y, math.sin(angle)*x + math.cos(angle)*y, -54]
    assert math.dist(expected, result["threshold_world"]) < 1e-8
    for tool, change in [("object.remove", {}), ("object.transform", dict(position=[0, 0, 0])),
                         ("architecture.opening_remove", dict(opening=1))]:
        assert refused(c, tool, id=wall, **change) == "PlanOwner"

    revision = result["revision"]
    start = c.invoke("scene.inspect")
    previews = [c.invoke("plan.preview", expected_revision=revision, request_id=i, changes=[dict(id="o17", width=w)])
                for i, w in enumerate((9, 8, 7, 6))]
    assert all(not v["stale"] for v in previews)
    assert previews[0]["wall_geometry"]["mesh"] != previews[-1]["wall_geometry"]["mesh"]
    assert previews[-1]["request_id"] == 3 and not previews[-1]["clear"]
    q = PlanPreviews()
    edit = [dict(id="o17", width=9)]
    old = q.request(revision, edit)
    edit[0]["width"] = 6
    latest = q.request(revision, edit)
    assert old["changes"][0]["width"] == 9
    early = c.invoke("plan.preview", **old)
    assert not q.accept(early, revision) and q.current(revision) is None
    response = c.invoke("plan.preview", **latest)
    assert not q.accept(dict(response, stale=True), revision)
    assert not q.accept(response, revision+1)
    assert q.accept(response, revision) and not q.current(revision)["clear"]
    assert not q.accept(early, revision) and q.current(revision) is response
    assert q.current(revision+1) is None
    q.cancel()
    assert q.current(revision) is None and not q.accept(response, revision)
    assert c.invoke("scene.inspect") == start
    assert refused(c, "plan.apply", expected_revision=revision, changes=[
        dict(id="o17", width=6), dict(id="o17", center_from_start=1)]) == "InvalidPlan"

    def change(**args):
        return c.invoke("plan.apply", expected_revision=c.invoke("plan.inspect")["revision"],
                        changes=[dict(id="o17", **args)])

    blocked = change(width=6)
    assert blocked["offset"] == 5 and blocked["required_width"] == 6.74
    assert math.isclose(blocked["missing_width"], .74)
    assert all(math.isclose(blocked[gap], -.37) for gap in ("left_gap", "right_gap"))
    assert blocked["code"] == "opening.clearance" and blocked["obstacles"] == ["w17", "o17"]
    assert check(c, 6, False, yaw) == identifiers
    path = folder / "draft.meshshade"
    c.invoke("scene.save", path=str(path), binary=False)
    assert json.loads(path.read_text(encoding="utf-8"))["version"] == 13
    for tool in ("plan.apply", "plan.preview"):
        assert refused(c, tool, expected_revision=revision, changes=[dict(id="o17", width=8)]) == "SceneChanged"
    assert c.invoke("history.undo")["changed"]
    assert check(c, 10, True, yaw) == identifiers
    assert c.invoke("history.redo")["changed"]
    assert check(c, 6, False, yaw) == identifiers
    c.invoke("scene.open", path=str(path))
    assert check(c, 6, False, yaw) == identifiers
    bad = json.loads(path.read_text(encoding="utf-8"))
    bad["plan"]["definition"]["openings"][0]["width"] = 10
    path.write_text(json.dumps(bad), encoding="utf-8")
    assert refused(c, "scene.open", path=str(path)) == "PlanOwner"

    change(width=10, center_from_start=10)
    assert check(c, 10, False, yaw) == identifiers
    shifted = c.invoke("plan.validate")
    assert math.isclose(shifted["left_gap"], -.37) and shifted["right_gap"] > 0
    change(width=6.74, center_from_start=8)
    assert not c.invoke("plan.validate")["clear"]  # Exact contact is not clearance.
    change(width=6.75)
    check(c, 6.75, True, yaw)
    change(height=3.1)
    check(c, 6.75, False, yaw)
    c.invoke("architecture.opening_set", id=wall, opening=1, offset=3, width=10, height=5.4, sill=0)
    assert check(c, 10, True, yaw) == identifiers
    c.invoke("object.visibility", id=wall, visible=False)
    assert c.invoke("plan.validate")["clear"]
    c.invoke("object.visibility", id=wall, visible=True)
    c.invoke("scene.save", path=str(path), binary=True)
    assert "arrays" in json.loads(path.read_text(encoding="utf-8"))
    c.invoke("scene.open", path=str(path))
    assert check(c, 10, True, yaw) == identifiers

    # A native STL contains the wall, never a lane, dimensions or a witness box.
    stl = folder / "bay.stl"
    c.invoke("mesh.export", path=str(stl))
    data = stl.read_bytes()
    triangles, = struct.unpack_from("<I", data, 80)
    assert len(data) == 84 + triangles * 50
    assert triangles == c.invoke("scene.inspect")["objects"][0]["triangles"]
    for i in range(triangles):
        for j in range(3):
            a, b, z = struct.unpack_from("<fff", data, 84 + i * 50 + 12 * (1+j))
            local_y = -(a-expected[0])*math.sin(angle) + (b-expected[1])*math.cos(angle)
            assert math.isclose(abs(local_y), .2, abs_tol=.0001) and -54.001 <= z <= -47.999


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp, Client(str(Path(sys.argv[1]).resolve())) as client:
        folder = Path(tmp)
        assert {"plan.apply", "plan.preview", "plan.validate", "plan.inspect"} <= {o["name"] for o in client.describe()}
        old = folder / "no-plan.meshshade"
        client.invoke("mesh.add", type="box")
        client.invoke("scene.save", path=str(old), binary=False)
        assert json.loads(old.read_text(encoding="utf-8"))["version"] < 13
        for yaw in (0, 120, 240):
            test(client, folder, yaw)
        client.invoke("scene.open", path=str(old))
        assert client.invoke("plan.inspect")["plan"] is None
        assert client.invoke("plan.validate")["state"] == "not_run"
        assert client.invoke("scene.inspect")["objects"][0]["source"] == "box"
        print("Freight plan, local triangles, atomic edits, history, JSON, binary arrays and native export verified.")
