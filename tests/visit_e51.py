# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-51 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e45 import check_precision, check_conversion


def check_passage_ui(app,project,dest,exponent=51):
    """Repair both edges in F8 while guiding a visitor through the core."""
    import json
    from visit_levels import Client, visit_fixture, operation, click, search
    from visit_microleaks import probe, wall, panel, CORE, CORE_SLIT, VENT
    from visit_seal import inspect, status

    opening=dict(CORE_SLIT,protected=True)
    left,right=[dict(CORE_SLIT,height=.25,offset_steps=str(n)) for n in (-1,1)]
    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        events=search("vigie")+probe(14)
        events+=wall(16,dict(id=CORE,lining_cuts=[left,opening,right,VENT]))+probe(20)
        for action in panel():
            action["frame"]+=20
            if "text" in action:
                action["text"]=CORE.split(".")[1]
            events.append(action)
        events+=click(65,1110,311)+probe(72)
        events+=click(74,1300,674)+click(81,1110,542)+probe(89)
        events+=operation(91,"history.undo")+probe(97)+operation(99,"history.redo")+probe(105)
        events+=[dict(frame=108,ctrl=True,key="save"),dict(frame=110,ctrl=False,key="save",down=False)]
        start,both,one,closed,undo,redo=replay(f"ReparationPassageE{exponent}",events,150,sample)
        assert not any(start["samples"]) and start["walls"][0]
        assert all(both["samples"]) and not any(both["walls"][:2]) and both["sync"]["rerouted"]
        assert both["sync"]["cells"]==6 and both["sync"]["levels"]==[-40]
        assert [len(status(r)["fine_gaps"]) for r in (both,one,closed)]==[2,1,0]
        assert status(undo)==status(one) and status(redo)==status(closed)
        for r in (both,one,closed,undo,redo):
            assert status(r)["protected_cuts"]==2
            assert all(abs(g["width_steps"]-1)<.001 for g in status(r)["fine_gaps"])
            assert r["samples"]==both["samples"] and r["walls"]==both["walls"]
            assert r["target"]=="Vigie" and not r["blocked"] and r["left"]==both["left"]
            if r is not both:
                assert not r["sync"]["cells"] and not r["sync"]["rerouted"]
        reopened,=replay(f"ReprisePassageE{exponent}",search("vigie")+probe(15),use=sample)
        assert reopened["samples"]==both["samples"] and reopened["walls"]==both["walls"]
        assert status(reopened)==status(closed) and reopened["target"]=="Vigie"
        assert not reopened["blocked"] and reopened["left"]==both["left"]
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={CORE:[opening,VENT]}
        report=inspect(app,sample,dest/f"PassageEtEventE{exponent}.json")
        assert report["satisfactory"] and report["protected_cuts"]==2 and not report["air_links"]
        assert report["ports"]==9 and not report["obstructed"] and not report["exposed_after"]
    result=dict(records=records,files=before,unchanged=True,protected=[opening,VENT],
                checks=sum(len(seq) for seq in records.values()))
    (dest/f"PassageF8E{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("F8 selective and panel repairs retain passage, vent and route after reload")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e51 import build
    check_conversion(app,previous,dest,build,51,41)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 41 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),51)
    check_precision(args.dest.resolve(),51)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),51)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
