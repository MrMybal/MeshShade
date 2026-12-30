# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-63 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion
from visit_e60 import check_origins, check_modules


def check_arms(app,project,dest,exponent=63):
    """Repair one arm at a time with the core passage open and guidance active."""
    import json
    from visit_levels import Client, visit_fixture, operation, search
    from visit_microleaks import probe, wall, CORE, CORE_SLIT, cut
    from visit_seal import inspect, status

    step=1/10**exponent
    passage=dict(id=CORE,lining_cuts=[dict(CORE_SLIT,protected=True)])
    arms={}
    for owner,face in (("hull.0137",0),("hull.0138",1352),("hull.0139",2704)):
        arms[owner]=[dict(cut(face,.12,.58,step,.12,32,reserved),offset_steps=str(delta))
                     for reserved,delta in ((True,-1),(False,1))]
    a,b,c=arms
    def change(frame,owners,leaky):
        return wall(frame,*(dict(id=k,lining_cuts=arms[k][:2 if leaky else 1]) for k in owners))+probe(frame+4)
    events=search("vigie")+probe(14)+wall(16,passage)+probe(20)
    events+=change(22,arms,True)+change(28,[b],False)
    events+=operation(34,"history.undo")+probe(38)+operation(40,"history.redo")+probe(44)
    events+=change(46,[c],False)+change(52,[a],False)
    events+=[dict(frame=59,ctrl=True,key="save"),dict(frame=61,ctrl=False,key="save",down=False)]
    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        start,opened,*rows=replay(f"TroisBrasE{exponent}",events,118,sample)
        assert not any(start["samples"]) and all(opened["samples"])
        assert opened["sync"]["cells"]==6 and opened["sync"]["levels"]==[-40] and opened["sync"]["rerouted"]
        for row,remaining in zip(rows,({a,b,c},{a,c},{a,b,c},{a,c},{a},set()),strict=True):
            current=status(row)
            assert current["protected_cuts"]==4 and not row["blocked"] and row["target"]=="Vigie"
            assert row["left"]==opened["left"] and row["samples"]==opened["samples"] and row["walls"]==opened["walls"]
            assert not row["sync"]["building"]["clipped_parts"]
            assert not row["sync"]["cells"] and not row["sync"]["rerouted"],(row["frame"],row["sync"]["cells"],row["sync"]["levels"])
            gaps=current["fine_gaps"]
            assert len(gaps)==len(remaining) and {g["module"] for g in gaps}==remaining
            assert all(g["cuts"]==[1] and abs(g["width_steps"]-1)<.001 for g in gaps)
        restored,=replay(f"RepriseBrasE{exponent}",search("vigie")+probe(15),use=sample)
        assert restored["samples"]==opened["samples"] and restored["walls"]==opened["walls"]
        assert restored["target"]=="Vigie" and not restored["blocked"] and restored["left"]==opened["left"]
        assert status(restored)==status(rows[-1])
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            saved=client.invoke("walk.seal")["cuts"]
            assert saved=={CORE:passage["lining_cuts"],**{k:v[:1] for k,v in arms.items()}}
        final=inspect(app,sample,dest/f"BrasColmatesE{exponent}.json")
        assert final["satisfactory"] and final["protected_cuts"]==4 and not final["fine_gaps"]
        assert final["ports"]==9 and not final["obstructed"] and not final["exposed_after"]
    result=dict(records=records,files=before,unchanged=True,retained=saved,checks=sum(map(len,records.values())))
    (dest/f"BrasE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Three arms, protected vents and core route verified")


def check_station(app,project,dest,exponent=63):
    """Compare the live grid with a full rebuild on every lining module."""
    import json
    from visit_levels import visit_fixture, search
    from visit_microleaks import probe, wall, cut
    from visit_seal import status
    step=1/10**exponent
    seal=json.loads(project.read_bytes())["walk_layout"]["building"]["envelope"]["seal"]
    panels={}
    for face,(owner,*_) in enumerate(seal["faces"]):
        panels.setdefault(owner,face)
    assert len(panels)==339
    with visit_fixture(app,project,dest) as (_,replay,_,records,_,before):
        # Keep each replay below the 64 KiB input limit and the 64-probe budget.
        for start in range(0,len(panels),64):
            group=list(panels.items())[start:start+64]
            opened=[]
            closed=[]
            for owner,face in group:
                cuts=[dict(cut(face,.25,.375,step,step,face%180,protected),offset_steps=str(delta))
                      for protected,delta in ((True,-1),(False,1))]
                opened.append(dict(id=owner,lining_cuts=cuts))
                closed.append(dict(id=owner,lining_cuts=cuts[:1]))
            events=search("vigie")+probe(14)+wall(16,*opened)+probe(20)+wall(22,*closed)+probe(26)
            assert len(json.dumps(events))<=65536
            first,damaged,repaired=replay(f"Circulation{start+1:03d}E{exponent}",events)
            for row,owners in ((damaged,set(dict(group))),(repaired,set())):
                current=status(row)
                assert current["protected_cuts"]==len(group)
                assert {g["module"] for g in current["fine_gaps"]}==owners
                assert len(current["fine_gaps"])==len(owners)
                assert not row["sync"]["building"]["clipped_parts"]
                assert not row["sync"]["cells"] and not row["sync"]["rerouted"],(row["frame"],row["sync"]["cells"],row["sync"]["levels"])
                assert row["left"]==first["left"] and row["target"]=="Vigie" and not row["blocked"]
                assert row["samples"]==first["samples"] and row["walls"]==first["walls"]
    report=dict(records=records,files=before,unchanged=True,modules=len(panels),checks=sum(map(len,records.values())))
    (dest/f"CirculationE{exponent}.json").write_text(json.dumps(report,indent=2),"utf8")
    print("Station grid retained for all 339 vent pairs")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e63 import build
    check_conversion(app,previous,dest,build,63,45)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 45 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_precision(args.dest.resolve(),63)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve(),63)
    check_arms(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    check_station(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
