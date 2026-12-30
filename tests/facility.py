# SPDX-License-Identifier: GPL-3.0-or-later
"""Real Escale construction, deterministic V7 deliveries and deliberately broken variants."""
import json
import math
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from build_escale import Client, components, create, escale
from meshshade_sdk import MeshShadeError


def refused(c, tool, **params):
    state = c.invoke("scene.inspect")
    try:
        c.invoke(tool, **params)
    except MeshShadeError as exc:
        assert c.invoke("scene.inspect") == state
        return exc.code
    raise AssertionError(tool)


def section(c, folder, x0, x1):
    """Compare the section to the independent binary STL, including both internal reveals."""
    oid = c.invoke("plan.inspect")["bindings"]["Halle.ceiling"]
    m = c.invoke("mesh.measure", id=oid)
    assert m["closed"] and math.isclose(m["volume"], (41*22 - (x1-x0)*2.5)*.4, rel_tol=2e-6)
    lines = c.invoke("plan.section", axis="y", coordinate=7.85, component="Halle.ceiling")["segments"]
    assert lines and all(s["id"] == oid for s in lines)
    close = lambda a, b: abs(a-b) < .00001
    for s in lines:
        assert all(close(s[v][1], 7.85) for v in ("a", "b"))
        mid = (s["a"][0] + s["b"][0])*.5
        assert mid <= x0+.00001 or mid >= x1-.00001
    for x in (x0, x1):
        assert close(sum(math.dist(s["a"], s["b"]) for s in lines if all(close(s[v][0], x) for v in ("a","b"))), .4)
    path = folder / "slab.stl"
    c.invoke("mesh.export", ids=[oid], path=str(path), up="z")
    data = path.read_bytes()
    assert struct.unpack_from("<I", data, 80)[0] == m["triangles"]
    sides = {x0: 0., x1: 0.}
    for _, _, _, *xyz, material in struct.iter_unpack("<12fH", data[84:]):
        a, b, d = xyz[:3], xyz[3:6], xyz[6:]
        for x in sides:
            if all(close(v[0],x) for v in (a,b,d)):
                sides[x] += abs((b[1]-a[1])*(d[2]-a[2])-(d[1]-a[1])*(b[2]-a[2]))*.5
        # The top and bottom faces have no triangles extending over the void.
        if close(a[2],b[2]) and close(a[2],d[2]):
            assert max(a[0],b[0],d[0]) <= x0 or min(a[0],b[0],d[0]) >= x1 or \
                max(a[1],b[1],d[1]) <= 6.60001 or min(a[1],b[1],d[1]) >= 9.09999
    assert all(close(area, 2.5*.4) for area in sides.values()), sides


def construction(c, folder):
    create(c, construction=True)
    call = c.invoke
    r = call("plan.validate")
    assert r["clear"] and not r["routes"] and r["stairs"][0]["arrival"] == [-14, 7.85, -34.6]
    ids = r["bindings"]
    for key in ("Escalier", "P1", "Halle.floor", "Halle.ceiling"):
        assert call("mesh.measure", id=ids[key])["closed"]
    section(c, folder, -24, -14)
    for count in range(2, 129):
        v = call("plan.preview", expected_revision=r["revision"], changes=[dict(id="Escalier", steps=count)])
        assert v["clear"] and v["stairs"][0]["steps"] == count, (count, v["stairs"])
    change = dict(id="Escalier", bounds=[-25, 6.6, -13, 9.1], steps=31)
    v = call("plan.apply", expected_revision=r["revision"], changes=[change])
    assert v["bindings"] == ids and v["clear"] and math.isclose(v["stairs"][0]["rise"]*31, 5.4)
    section(c, folder, -25, -13)
    assert call("history.undo")["changed"]
    section(c, folder, -24, -14)
    call("history.redo")
    path = folder / "construction.meshshade"
    call("scene.save", path=str(path), binary=True)
    call("scene.open", path=str(path))
    section(c, folder, -25, -13)
    test = call("plan.preview", expected_revision=call("plan.inspect")["revision"], changes=[dict(id="tri", elevation=-39.5)])
    assert test["stairs"][0]["code"] == "stair.landing"
    print("127 stair settings, landing, ceiling returns and exported section verified")


def routes(c, results):
    # Local positions given by Plan_3D_07/distribution.py, including the stationary alignment.
    common = [[-24,0,-40], [0,0,-40], [0,0,-54], [0,0,-54], [202,0,-54], [202,-36.5,-54], [265,-36.5,-54]]
    expected = [common + [[265,-18.68,-54], [265,-12.68,-54]],
                common + [[310,-36.5,-54], [350,-36.5,-57], [407,-36.5,-57], [407,-28.68,-57], [407,-22.68,-57]]]
    for j, r in enumerate(results):
        stages, duration = r["stages"], r["seconds"]
        assert r["clear"] and duration == [20.5, 27][j]
        assert [stages[0]["start"]] + [e["end"] for e in stages] == expected[j]
        assert r["destination"] == expected[j][-1]
        assert c.invoke("plan.validate", route=r["id"])["routes"] == [r]

        def sample(t):
            return c.invoke("plan.sample", route=r["id"], progress=t/duration)

        assert sample(0)["position"] == common[0]
        for i, stage in enumerate(stages):
            assert stage["clear"]
            if i:
                assert stage["begin_s"] == stages[i-1]["end_s"]
            if stage["kind"] not in ("align", "lift"):
                support = stage["support"]
                assert 0 <= support["max_gap"] < support["limit"]
            t = (stage["begin_s"] + stage["end_s"])*.5
            m = sample(t)
            assert m["yaw_deg"] == 0 and m["link"] == stage["id"]
            ease = i in (0,1,2,4,len(stages)-1)
            assert stage["interpolation"] == ("smoothstep" if ease else "linear")
            q = sample(stage["begin_s"] + (stage["end_s"]-stage["begin_s"])*.25)
            if ease:
                target = [a+(b-a)*.15625 for a,b in zip(stage["start"],stage["end"])]
                assert math.dist(q["position"], target) < 1e-8
            if stage["id"] == "lift":
                assert math.isclose(m["lift_delta"], -7)
            if stage["id"] == "shift":
                assert math.dist(m["position"], [202,-18.25,-54]) < 1e-8
            if stage["id"] == "ramp":
                assert math.dist(m["position"], [330,-36.5,-55.5]) < 1e-8
                assert math.isclose(math.tan(math.radians(m["pitch_deg"])), -.075)
                # The overhang raises the load slightly before the crest.
                # It must not move the now empty lift, 300 m away.
                crest = sample(stage["begin_s"]-.08)
                assert crest["position"][2] > -54 and crest["lift_delta"] == -14
                for end in (stage["begin_s"], stage["end_s"]):
                    assert -.075 < math.tan(math.radians(sample(end)["pitch_deg"])) < 0
                    assert math.dist(sample(end-.00001)["position"], sample(end+.00001)["position"]) < .001
            sample(duration)
            assert sample(t) == m
        end = sample(duration)
        assert end["position"] == expected[j][-1] and end["pitch_deg"] == 0 and end["lift_delta"] == -14
        assert math.isclose(end["pallet_base"][2], expected[j][-1][2]+.1)
    print("V7 waypoints, transfers, lift, ramp transitions and final positions verified")


def freight(c, folder):
    call = c.invoke
    call("scene.new", reset_history=True)
    spec = escale()
    spec["routes"][0]["path"].pop(2)
    spec["routes"][0]["path"].pop(2)
    assert refused(c, "plan.apply", expected_revision=call("plan.inspect")["revision"], plan=spec) == "InvalidPlan"
    create(c)
    result = call("plan.validate")
    ids = result["bindings"]
    rev = result["revision"]
    objects = components(c)
    routes(c, result["routes"])
    for key, x, y, z in (("murT", 265, -18.68, -54), ("murL", 407, -28.68, -57)):
        wall, = [o for o in objects if o["id"] == ids[key]]
        assert call("mesh.measure", id=wall["id"])["closed"]
        for s, sign in zip(wall["sockets"], (-1, 1), strict=True):
            assert s["type"] == "freight.door" and s["world"]["normal"] == [0, sign, 0]
            assert s["world"]["up"] == [0, 0, 1]
            assert math.dist(s["world"]["position"], [x,y+.2*sign,z]) < .00001
        assert refused(c, "socket.set", id=wall["id"], name="outside", type="freight.door",
                       position=[0,-.2,-6], normal=[0,1,0], up=[0,0,1]) == "PlanOwner"
    assert refused(c, "object.remove", id=ids["ramp"]) == "PlanOwner"
    assert refused(c, "plan.apply", expected_revision=rev, changes=[
        dict(id="porteL", width=6), dict(id="P1", outline=[[0,0],[1,1],[0,1],[1,0]])]) == "InvalidPlan"
    assert refused(c, "plan.apply", expected_revision=rev, changes=[dict(id="gateT", x=267)]) == "InvalidPlan"
    moved = call("plan.preview", expected_revision=rev, changes=[
        dict(id=n, x=407.5) for n in ("tableL", "gateL", "dropL")])
    assert moved["clear"] and math.isclose(moved["routes"][1]["passage"]["right_gap"], 1.13)
    for change, expected, code in (
        (dict(id="porteL", open=False), [True,False], "opening.closed"),
        (dict(id="porteT", center_from_start=46), [False,True], "route.obstacle"),
        (dict(id="tableL", trim_x=1), [True,False], "support.table"),
        (dict(id="dropT", extension=0), [False,True], "support.gap"),
        (dict(id="Gaine", bounds=[-5,-6,5,6]), [False,False], "lift.obstacle"),
        (dict(id="ramp", offset=-.5), [True,False], "support.step"),
        (dict(id="receiveL", offset=.5), [True,False], "support.step"),
        (dict(id="shift", enabled=False), [False,False], "link.unavailable"),
        (dict(id="gallery", width=2), [False,False], "support.width")):
        v = call("plan.preview", expected_revision=rev, changes=[change])
        assert [x["clear"] for x in v["routes"]] == expected, change
        assert all(any(e["code"] == code for e in r["conflicts"]) for r in v["routes"] if not r["clear"]), change
    edit = [dict(id="porteL", width=6)]
    preview = call("plan.preview", expected_revision=rev, changes=edit)
    assert {o["name"] for o in preview["changed_geometry"]} == {"murL", "murL.frame", "murL.shutter"}
    assert call("plan.validate") == result and components(c) == objects
    blocked = call("plan.apply", expected_revision=rev, changes=edit)
    assert blocked["bindings"] == ids and blocked["routes"][0]["clear"]
    assert math.isclose(blocked["routes"][1]["passage"]["missing_width"], .74)
    assert not blocked["routes"][1]["clear"]
    assert refused(c, "plan.apply", expected_revision=rev, changes=edit) == "SceneChanged"
    call("history.undo")
    assert call("plan.validate")["clear"] and components(c) == objects
    call("history.redo")
    for binary in (True, False):
        path = folder / "draft.meshshade"
        draft = components(c)
        call("scene.save", path=str(path), binary=binary)
        doc = json.loads(path.read_text(encoding="utf-8"))
        assert doc["version"] == 14 and ("arrays" in doc) is binary
        call("scene.open", path=str(path))
        assert not call("plan.validate")["clear"] and components(c) == draft
        assert call("plan.inspect")["bindings"] == ids
    doc["plan"]["definition"]["openings"][1]["width"] = 10
    path.write_text(json.dumps(doc), encoding="utf-8")
    assert refused(c, "scene.open", path=str(path)) == "PlanOwner"
    call("architecture.opening_set", id=ids["murL"], opening=1, offset=51, width=10, height=5.4, sill=0)
    assert call("plan.validate")["clear"] and components(c) == objects
    for pos, size, links in (
        ([330,-36.5,-53.3], [.006,5,.02], [None, "ramp"]),
        ([230,-36.5,-52], [.01,5,.1], ["lineT", "lineT"]),
        ([100,0,-53.87], [.01,.04,.02], ["gallery", "gallery"]),
        ([0,0,-45], [12,12,.2], ["lift", "lift"]),
        ([4.8,0,-46], [.05,.05,.05], ["lift", "lift"]),
        ([4.8,4.8,-46], [.05,.05,.05], [None, None]),
        ([-17,7.85,-36.1], [1,1,.1], [None, None])):
        oid = call("mesh.add", type="box", name="Obstacle", dimensions=size, position=pos)["id"]
        call("object.visibility", id=oid, visible=False)
        v = call("plan.validate")
        if pos[0] == -17:
            assert v["stairs"][0]["code"] == "stair.headroom" and v["stairs"][0]["object"] == oid
        else:
            assert v["stairs"][0]["clear"]
        for route, link in zip(v["routes"], links, strict=True):
            assert route["clear"] is (link is None)
            if link:
                first = route["first"]
                assert first["link"] == link and first["frame"] == "escale" and first["object"] == oid
                assert first["revision"] == v["revision"] and 0 <= first["progress"] <= 1
                at = call("plan.sample", route=route["id"], progress=first["progress"])
                assert math.dist(at["position"], first["position"]) < 1e-7
        call("object.remove", id=oid)
        assert call("plan.validate")["clear"]
    print("Both sockets, independent edits, re-open, support failures and hidden obstacles verified")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp, Client(str(Path(sys.argv[1]).resolve())) as client:
        construction(client, Path(tmp))
        freight(client, Path(tmp))
