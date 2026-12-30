# SPDX-License-Identifier: GPL-3.0-or-later
"""Three linked arms, local overrides, complete deliveries, walking access and flight sweeps."""
from pathlib import Path
import math
import json
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from build_confluence import Client, create, inventory
from meshshade_sdk import MeshShadeError


def rotate(x, y, z, degrees):
    a = math.radians(degrees)
    return [x*math.cos(a)-y*math.sin(a), x*math.sin(a)+y*math.cos(a), z]


def verify(c, folder):
    r = create(c)
    call = c.invoke
    ids = r["bindings"]
    assert r["clear"] and len(r["routes"]) == len(r["flights"]) == 6
    assert [a["yaw_deg"] for a in r["arms"]] == [0,120,240]
    assert [sum(a[k] for a in r["arms"]) for k in ("shops","cabins","beds","technical","docks")] == [24,88,124,18,6]
    assert len([k for k in ids if k == "lift" or k.endswith(".lift")]) == 1
    assert len(r["cuts"]) == 3 and {v["yaw_deg"] for v in r["cuts"]} == {60,180,300}
    walks = r["walking"]
    assert all(walks[k] for k in ("ring","access","branches","lookout"))
    sectors = [w for w in walks["stages"] if w["kind"] == "ring"]
    assert len(sectors) == 24 and sum(w["kind"] == "access" for w in walks["stages"]) == 9
    for i, w in enumerate(sectors):
        assert math.dist(w["end"], sectors[(i+1)%24]["start"]) < 1e-8
    for arm in r["arms"]:
        paths = {w["kind"]: w for w in walks["stages"] if w["arm"] == arm["id"]}
        assert paths["branch"]["end"][2] == -40 and paths["watch"]["end"][2] == 82
        assert paths["gallery"]["end"] == [0,0,26] and paths["elevator"]["end"][2] == 26
    objects = {o["component"]:o for o in inventory(c)}
    for j, trip in enumerate(r["routes"]):
        arm, heavy = r["arms"][j//2], j%2
        a, prefix, suffix = arm["yaw_deg"], arm["id"]+".", "L" if heavy else "T"
        name = prefix+"route"+suffix
        assert trip["id"] == name
        assert trip["stages"][0]["start"] == [-24,0,-40]
        assert trip["stages"][1]["end"] == [0,0,-54]
        align = trip["stages"][2]
        mid = call("plan.sample", route=name, progress=(align["begin_s"]+align["end_s"])/2/trip["seconds"])
        assert mid["position"] == [0,0,-54] and math.isclose(mid["yaw_deg"], [0,60,-60][j//2], abs_tol=1e-7)
        end = call("plan.sample", route=name, progress=1)
        x,y,z = (407,-22.68,-57) if heavy else (265,-12.68,-54)
        assert math.dist(end["position"], rotate(x,y,z,a)) < 1e-7
        assert math.isclose(end["yaw_deg"], [0,120,-120][j//2], abs_tol=1e-7)
        assert trip["destination"] == end["position"] and end["lift_delta"] == -14
        wall = objects[prefix+"mur"+suffix]
        assert wall["prototype"] == "mur"+suffix
        for sign,s in zip((-1,1),wall["sockets"],strict=True):
            assert math.dist(s["world"]["position"], rotate(x,y-6+sign*.2,z,a)) < .0001
            assert math.dist(s["world"]["normal"], rotate(0,sign,0,a)) < 1e-6
    pairs = set()
    for flight in r["flights"]:
        a,b = flight["entry_deg"], flight["exit_deg"]
        pairs.add((a,b))
        assert flight["clear"] and math.isclose(abs(flight["turn_deg"]),60)
        assert math.isclose(flight["pivot_radius"], math.hypot(39.8,35.35))
        samples = [call("plan.sample", route=flight["id"], progress=t) for t in (0,.4,.5,.6,1)]
        assert math.dist(samples[0]["position"], rotate(630,0,-4.6,a)) < 1e-8
        assert math.dist(samples[-1]["position"], rotate(630,0,-4.6,b)) < 1e-8
        assert all(p["position"] == [0,0,-4.6] for p in samples[1:4])
        assert all(math.isclose(abs(math.remainder(p["yaw_deg"]-q["yaw_deg"],360)),30)
                   for p,q in zip(samples[1:3],samples[2:4]))
        assert call("plan.validate", route=flight["id"])["flights"] == [flight]
    assert pairs == {(a,b) for a in (60,180,300) for b in (60,180,300) if a != b}
    print("Station programme, 52 walk segments, 6 deliveries, sockets and 6 ordered flights verified")

    def change(*items, preview=False):
        result = call("plan.preview" if preview else "plan.apply",
                      expected_revision=call("plan.inspect")["revision"],changes=list(items))
        assert result["bindings"] == ids
        return result

    def widths(result):
        return [v["passage"]["width"] for v in result["routes"][1::2]]

    edit = dict(id="chantiers.porteL", width=6)
    p = change(edit,preview=True)
    assert {o["name"] for o in p["changed_geometry"]} == {"chantiers.murL","chantiers.murL.frame","chantiers.murL.shutter"}
    assert call("plan.validate") == r
    one = change(edit)
    assert [q["id"] for q in one["routes"] if not q["clear"]] == ["chantiers.routeL"]
    two = change(dict(id="porteL",width=8))
    assert widths(two) == [8,6,8]
    assert call("plan.inspect",id=edit["id"])["overrides"] == {"width":6}
    assert call("history.undo")["changed"] and widths(call("plan.validate")) == [10,6,10]
    assert call("history.redo")["changed"]
    for binary in (True,False):
        before = inventory(c)
        project = folder/"variant.meshshade"
        call("scene.save", path=str(project), binary=binary)
        assert json.loads(project.read_text(encoding="utf-8"))["version"] == 15
        call("scene.open", path=str(project))
        assert inventory(c) == before and widths(call("plan.validate")) == [8,6,8]
    assert widths(change(dict(id=edit["id"],reset="width"))) == [8,8,8]
    assert change(dict(id="porteL",width=10))["clear"]
    before = call("plan.inspect")
    try:
        change(edit,dict(id="chantiers.lift",width=8))
    except MeshShadeError as exc:
        assert exc.code == "InvalidPlan" and call("plan.inspect") == before
    else:
        raise AssertionError("Overriding the common lift must fail atomically")
    assert not change(dict(id="core",width=66),preview=True)["clear"]
    assert change(dict(id="chantiers.murT",thickness=.75),preview=True)["clear"]
    print("Local and shared edits, inheritance, atomic errors, history and version 15 readback verified")

    def probe(pos,size=(.1,.1,.1)):
        oid = call("mesh.add",type="box",name="Probe",dimensions=list(size),position=pos)["id"]
        call("object.visibility",id=oid,visible=False)
        v = call("plan.validate")
        call("object.remove",id=oid)
        for q in v["routes"]+v["flights"]:
            if not q["clear"]:
                hit=q["first"]
                assert hit["object"] == oid and hit["revision"] == v["revision"]
                pose=call("plan.sample", route=q["id"], progress=hit["progress"])
                assert math.dist(hit["position"],pose["position"]) < 1.e-6
        return v

    assert not probe([0,95,-38])["walking"]["ring"]
    assert not probe([0,0,66])["walking"]["lookout"]
    assert not any(probe([0,0,66])["walking"]["paths"].values())
    assert not probe([149,0,-39])["walking"]["branches"]
    assert not probe([90,0,-38])["walking"]["access"]
    cable=probe(rotate(330,-36.5,-53.3,240),(.006,.006,.02))
    assert [q["id"] for q in cable["routes"] if not q["clear"]] == ["residence.routeL"]
    assert all(not q["clear"] for q in probe([4,0,-46])["routes"])
    wing=probe([-205,34,-4.6])["flights"]
    assert all(q["clear"] == (180 not in (q["entry_deg"],q["exit_deg"])) for q in wing)
    assert probe([-205,36,-4.6])["clear"]
    pivot=probe([0,41,0])["flights"]
    assert any(q.get("first",{}).get("code") == "flight.pivot" for q in pivot)
    assert call("plan.validate")["clear"]
    print("Hidden obstacles on ring, bridges, lifts, ramp, single flight lane and during pivot verified")


if __name__ == "__main__":
    with Client(str(Path(sys.argv[1]).resolve())) as c, tempfile.TemporaryDirectory() as tmp:
        verify(c, Path(tmp))
