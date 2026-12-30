# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-72 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion
from visit_e60 import check_origins, check_modules
from visit_e63 import check_arms, check_station
from visit_e66 import check_migrated_vents
from visit_e69 import check_frame_precision


def check_four_sides(app,project,dest,exponent=72):
    """Repair one of four overcuts touching a tilted vent, then its three neighbours."""
    import json
    from visit_levels import Client, visit_fixture, operation, click, search
    from visit_microleaks import probe, panel, ARM, cut
    from visit_seal import inspect, status

    step=1/10**exponent
    vent=cut(0,.12,.58,3*step,3*step,32,True)
    overcuts=[dict(cut(0,.12,.58,3*step,step,angle,False),offset_steps=str(delta))
              for angle in (32,122) for delta in (-1,1)]
    initial=[vent]+overcuts
    suffix=f"E{exponent}"
    stages=[]
    def menu():
        events=panel()
        for action in events:
            action["frame"]+=20
        return events
    def save(frame):
        return [dict(frame=frame,ctrl=True,key="save"),dict(frame=frame+2,ctrl=False,key="save",down=False)]
    def verify_saved(expected):
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:expected}
        report=inspect(app,sample,sample.parent/"borders.json")
        gaps=report["fine_gaps"]
        n=len(expected)-1
        assert report["minimum_cut_m"]==step and report["protected_cuts"]==1
        assert report["ports"]==9 and not report["obstructed"]
        assert report["exposed_after"]==(17 if n else 0) and report["satisfactory"]==(n==0)
        assert len(gaps)==report["air_links"]==n
        assert sorted(g["cuts"] for g in gaps)==[[i] for i in range(1,n+1)]
        for g in gaps:
            assert g["closed_loop"] and g["air_link"]
            assert all(abs(g[k]-1)<.001 for k in ("width_steps","length_steps","area_steps2"))
        stages.append(dict(cuts=expected,contours=gaps,air_links=report["air_links"],protected=report["protected_cuts"],
                           exposed=report["exposed_after"],free_ports=report["ports"]))
        print("Saved vent borders",n,report["air_links"],flush=True)

    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            opened=client.invoke("scene.open",path=str(sample))
            client.invoke("walk.wall",expected_revision=opened["revision"],
                          changes=[dict(id=ARM,lining_cuts=initial)])
            client.invoke("scene.save",path=str(sample))
        verify_saved(initial)
        events=search("vigie")+probe(14)+menu()+probe(63)
        events+=click(65,1300,274)+probe(71)+click(73,1110,311)+probe(81)+save(84)
        start,shown,second,one=replay("BordChoisi"+suffix,events,135,sample)
        assert status(start)==status(shown)==status(second)
        selected,=status(second)["fine_gaps"][1]["cuts"]
        assert 1<=selected<=4
        remaining=initial[:selected]+initial[selected+1:]
        verify_saved(remaining)
        events=search("vigie")+probe(14)+menu()+probe(63)
        events+=click(65,1110,542)+probe(72)
        events+=operation(74,"history.undo")+probe(80)+operation(82,"history.redo")+probe(89)+save(92)
        again,listed,closed,undo,redo=replay("TroisBords"+suffix,events,142,sample)
        assert status(one)==status(again)==status(listed)==status(undo)
        assert status(closed)==status(redo)
        assert [len(status(r)["fine_gaps"]) for r in (start,one,closed,undo,redo)]==[4,3,0,3,0]
        verify_saved([vent])
        reopened,=replay("EventQuatreBords"+suffix,search("vigie")+probe(15),use=sample)
        assert status(reopened)==status(closed)
        for rows in records.values():
            for r in rows:
                assert status(r)["protected_cuts"]==1 and not r["blocked"]
                assert r["target"]=="Vigie" and r["left"]==start["left"]
                assert r["samples"]==start["samples"] and r["walls"]==start["walls"]
        for r in (one,closed,undo,redo):
            assert not r["sync"]["cells"] and not r["sync"]["rerouted"]
    result=dict(records=records,files=before,unchanged=True,removed_index=selected,stages=stages,
                checks=sum(len(seq) for seq in records.values()))
    (dest/f"QuatreBords{suffix}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Selected vent border, three adjacent borders, route and saved protection verified")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e72 import build
    check_conversion(app,previous,dest,build,72,48)
    check_migrated_vents(app,previous,dest,build,72)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 48 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_precision(args.dest.resolve(),72)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_frame_precision(args.dest.resolve(),72)
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_arms(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_station(args.app.resolve(),args.project.resolve(),args.dest.resolve(),72)
    check_four_sides(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
