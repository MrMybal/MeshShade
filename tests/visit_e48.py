# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-48 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e45 import check_precision, check_conversion


def check_jambs(app,project,dest,exponent=48):
    """Keep a human-sized passage usable while sealing a one-step overcut at each jamb."""
    import json
    from visit_levels import Client, visit_fixture, operation, search
    from visit_microleaks import probe, wall, CORE, CORE_SLIT
    from visit_seal import inspect, status

    opening=dict(CORE_SLIT,protected=True)
    left,right=[dict(CORE_SLIT,height=.25,offset_steps=str(n)) for n in (-1,1)]
    def edit(frame,*cuts):
        return wall(frame,dict(id=CORE,lining_cuts=list(cuts)))+probe(frame+4)

    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        events=search("vigie")+probe(14)+edit(16,opening)+edit(22,left,opening,right)
        events+=edit(28,opening,right)+edit(34,opening)
        events+=operation(40,"history.undo")+probe(44)+operation(46,"history.redo")+probe(50)
        events+=[dict(frame=54,ctrl=True,key="save"),dict(frame=56,ctrl=False,key="save",down=False)]
        start,opened,both,one,closed,undo,redo=replay(f"PassageE{exponent}",events,110,sample)
        assert not any(start["samples"]) and start["walls"][0]
        assert opened["sync"]["cells"]==6 and opened["sync"]["levels"]==[-40]
        assert opened["sync"]["rerouted"] and all(opened["samples"]) and not opened["walls"][0]
        assert status(opened)==status(closed)==status(redo)
        assert status(one)==status(undo)
        assert sorted(g["cuts"] for g in status(both)["fine_gaps"])==[[0],[2]]
        assert [g["cuts"] for g in status(one)["fine_gaps"]]==[[1]]
        for row in (both,one,closed,undo,redo):
            assert row["target"]=="Vigie" and not row["blocked"] and row["left"]==opened["left"]
            assert row["samples"]==opened["samples"] and row["walls"]==opened["walls"]
            assert not row["sync"]["cells"] and not row["sync"]["rerouted"]
            assert status(row)["protected_cuts"]==1
            for gap in status(row)["fine_gaps"]:
                assert abs(gap["width_steps"]-1)<.001 and abs(gap["length_mm"]-250)<.001
        reopened,=replay(f"PassageRouvertE{exponent}",probe(6),use=sample)
        assert status(reopened)==status(opened) and reopened["samples"]==opened["samples"]
        assert reopened["walls"]==opened["walls"]
        repaired=inspect(app,sample,dest/f"PassageColmateE{exponent}.json")
        assert repaired["satisfactory"] and repaired["protected_cuts"]==1 and not repaired["fine_gaps"]
        assert repaired["ports"]==9 and not repaired["obstructed"] and not repaired["exposed_after"]
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            state=client.invoke("walk.seal")
            assert state["cuts"]=={CORE:[opening]}
            client.invoke("walk.wall",expected_revision=state["revision"],
                          changes=[dict(id=CORE,lining_cuts=[left,opening,right])])
            client.invoke("scene.save",path=str(sample))
        leaked=inspect(app,sample,dest/f"MontantsOuvertsE{exponent}.json")
        assert len(leaked["fine_gaps"])==2 and leaked["protected_cuts"]==1
        assert leaked["exposed_coarse"]==0 and not leaked["satisfactory"]
        assert leaked["air_links"]==2 and repaired["air_links"]==0
    result=dict(records=records,files=before,unchanged=True,opening=opening,
                air_links=leaked["air_links"],checks=sum(len(seq) for seq in records.values()))
    (dest/f"MontantsE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Passage retained, jamb air links before and after repair",leaked["air_links"],repaired["air_links"])


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e48 import build
    check_conversion(app,previous,dest,build,48,40)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 40 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),48)
    check_precision(args.dest.resolve(),48)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
