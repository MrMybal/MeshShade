# SPDX-License-Identifier: GPL-3.0-or-later
"""Native acceptance test for global hull continuity, protected ports and routing."""
from pathlib import Path
import argparse
import json
import subprocess
from visit_levels import Client, MeshShadeError, visit_fixture, operation, click, key, search
from visit_walls import DOOR, CLOSED, wall
from visit_topology import BOW

JOINT = "hull.0113"
MISSING = dict(id=JOINT,lining="missing")
FIX = dict(id=JOINT,lining="sealed")
OPEN = dict(id=JOINT,lining="open")
POINTS = [[111.8826,63.1186,-40],[110.1396,65.8331,-40],[112.8677,60.9675,-31.25]]
WALLS = [[x,y,z+1.5] for x,y,z in POINTS]+[[539.36,0,1.65],[539.36,2,1.65]]


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,walls=WALLS))]


def inspect(app,project,dest):
    subprocess.run([app,"--check-seal",project.with_suffix(".walk"),dest],check=True,
                   timeout=240,creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
    return json.loads(dest.read_text("utf8"))


def status(row):
    return row["sync"]["building"]["seal"]


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        clean = inspect(app,project,dest/"Etancheite.json")
        assert clean["satisfactory"] and clean["modules"]==339 and clean["ports"]==9
        assert clean["exposed_before"]==len(clean["air"])==17 and clean["exposed_after"]==0
        assert clean["interceptions"] and all(p["ports_free"] for p in clean["air"])
        assert clean["capped_volume_m3"]>0 and clean["solid_triangles"]==908480
        assert clean["triangles"]==5556 and not clean["physical_intersections"]
        with Client(app.parent/"bin/meshshade-cli.exe") as c:
            c.invoke("scene.open",path=str(project))
            def current():
                return c.invoke("walk.seal")
            def change(*ops):
                c.invoke("walk.wall",expected_revision=current()["revision"],changes=list(ops))
            ref=current()
            try:
                change(MISSING,dict(id="hull.0073",lining="sealed"))
            except MeshShadeError:
                assert current()==ref
            else:
                raise AssertionError("Invalid joint accepted")
            change(MISSING)
            assert current()["missing"]==[JOINT]
            c.invoke("scene.save",path=str(sample))
            breach=inspect(app,sample,dest/"Fuite.json")
            assert breach["exposed_after"]==17 and not breach["satisfactory"]
            assert breach["leaks"][0]["module"]==JOINT and breach["leaks"][0]["length_m"]>0
            assert len(breach["leaks"][0]["neighbors"])>1
            change(FIX)
            c.invoke("scene.save",path=str(sample))
            assert inspect(app,sample,dest/"Reparation.json")==clean
            change(OPEN,dict(id=BOW,openings=[DOOR]))
            assert current()["protected"]==[JOINT] and current()["missing"]==[]
            c.invoke("scene.save",path=str(sample))
            reserved=inspect(app,sample,dest/"Passages.json")
            assert reserved["protected"]==[JOINT] and reserved["cutouts"]==1 and not reserved["leaks"]
            assert not reserved["exposed_after"] and reserved["triangles"]<clean["triangles"]
        route=search("vigie")+probe(14)+wall(16,MISSING)+probe(20)+wall(22,FIX)+probe(26)
        history=operation(28,"history.undo")+probe(32)+operation(34,"history.redo")+probe(38)
        start,gap,done,undo,redo=replay("TrajetJoints",route+history)
        for row in (gap,done,undo,redo):
            assert row["sync"]["rerouted"] and row["target"]=="Vigie" and not row["blocked"]
            assert row["sync"]["cells"]>0
        for row in (start,done,redo):
            assert not any(row["samples"]) and all(row["walls"]) and status(row)==status(start)
            assert row["left"]==start["left"]
        for row in (gap,undo):
            assert all(row["samples"]) and not any(row["walls"][:3]) and status(row)["missing"]==[JOINT]
        _,opened,closed=replay("PorteEtanche",probe(2)+wall(4,dict(id=BOW,openings=[DOOR]))+probe(8)
                               +wall(10,dict(id=BOW,openings=[CLOSED]))+probe(14))
        assert opened["walls"][-2:]==[False,True] and closed["walls"][-2:]==[True,True]
        reserved,back=replay("PassageReserve",probe(3)+wall(6,FIX)+probe(10),use=sample)
        assert all(reserved["samples"]) and not any(back["samples"])
        assert status(reserved)["protected"]==[JOINT] and back["walls"][-2:]==[False,True]
        data=json.loads(project.read_text("utf8"))["walk_layout"]["building"]["envelope"]
        key_move="hull.0137"
        shifted,restored=replay("RaccordMobile",wall(2,dict(id=key_move,x=data["source"][key_move]["x"]+.25))
                                +probe(6)+operation(8,"history.undo")+probe(12))
        assert status(shifted)["bridged_nodes"] and abs(status(shifted)["max_joint_m"]-.25)<.001
        assert status(restored)==status(start)
        panel=(key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
               +[dict(frame=26,text="0113")]+click(29,1140,214)+click(36,1160,672))
        remove=panel+click(43,1170,802)+probe(48)+click(50,1160,672)
        _,located=replay("Localiser",remove+click(57,1170,545)+probe(64))
        assert status(located)["missing"]==[JOINT] and located["wall_selected"]==JOINT
        damaged,corrected=replay("Reparer",remove+click(57,1170,607)+probe(64))
        assert status(damaged)["missing"]==[JOINT] and status(corrected)==status(start)
        network("Reparation",[FIX],[21,16,231,330],"walk.wall")
    result=dict(records=records,networks=networks,files=before,unchanged=True,
                checks=sum(len(rows) for rows in records.values()))
    (dest/"joints.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")
    print("Validated",len(records),result["checks"],clean["exposed_before"],clean["exposed_after"])


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve())
