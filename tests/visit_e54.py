# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-54 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e45 import check_precision, check_conversion


def check_adjustments(app,project,dest,exponent=54):
    """The reciprocal of a rounded 1e24 can move an input by one ULP."""
    import json
    from visit_levels import visit_fixture, click
    from visit_microleaks import probe, wall, panel
    from visit_nanometre import square_input, single
    from visit_seal import status

    with visit_fixture(app,project,dest) as (_,replay,_,records,_,before):
        first=[r for r in square_input(10**exponent,1/10**exponent) if r["frame"]<68]
        replay(f"SaisieE{exponent}",first+probe(69))
        for name,x,y,area in (("Largeur",1242,281,2),("Longueur",1267,313,2),
                              ("Minimum",1237,313,1)):
            events=first+click(69,x,y)+click(76,1150,347)+probe(83)
            events+=click(86,1300,674)+probe(93)+click(95,1110,311)+probe(103)
            start,shown,closed=replay(name+f"PasE{exponent}",events)
            gap,=status(shown)["fine_gaps"]
            assert abs(gap["area_steps2"]-area)<.001 and abs(gap["width_steps"]-1)<.001
            assert abs(gap["length_steps"]-area)<.001
            assert status(start)==status(shown) and not status(closed)["fine_gaps"]
            assert not closed["sync"]["cells"] and not closed["sync"]["rerouted"]
        example=single(10**exponent)
        vent=example["lining_cuts"][0]
        vent["protected"]=True
        example["lining_cuts"].append(dict(vent,protected=False,offset_steps="3"))
        events=wall(1,example)+panel()+probe(43)+click(45,1160,379)+probe(53)
        a,b=replay(f"PassageReserveE{exponent}",events)
        assert status(a)==status(b) and status(a)["protected_cuts"]==1
        gap,=status(a)["fine_gaps"]
        assert gap["cuts"]==[1] and abs(gap["width_steps"]-1)<.001
    result=dict(records=records,files=before,unchanged=True,checks=sum(len(seq) for seq in records.values()))
    (dest/f"ReglagesE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("F8 verified both increments, clamping, repair and adjacent vent")


def check_rotations(app,project,dest,exponent=54):
    """Repair one-step squares beside reserved vents on six rotated axes."""
    import json
    from visit_microleaks import cut, ARM
    from visit_levels import Client, visit_fixture
    from visit_seal import inspect

    step=1/10**exponent
    angles=[0,17,45,73,90,132]
    pairs=[]
    for i,angle in enumerate(angles):
        sign=-1 if i%2 else 1
        pairs.append([dict(cut(0,.12,.58,step,step,angle,reserved),offset_steps=str(sign*(10**(exponent-6)-shift)))
                      for reserved,shift in ((True,2),(False,0))])
    reports=[]
    with visit_fixture(app,project,dest) as (sample,_,_,_,_,before), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(sample))
        for keep in (6,3,0):
            rows=[r for index,pair in enumerate(pairs) for r in pair if r["protected"] or index<keep]
            current=client.invoke("walk.seal")
            client.invoke("walk.wall",expected_revision=current["revision"],changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,sample.parent/"angles.json")
            gaps=report["fine_gaps"]
            assert len(gaps)==report["air_links"]==keep and report["protected_cuts"]==6
            assert report["satisfactory"]==(not keep) and not report["obstructed"]
            assert report["ports"]==9 and report["exposed_after"]==(17 if keep else 0)
            assert sorted(g["cuts"] for g in gaps)==[[i] for i,r in enumerate(rows) if not r["protected"]]
            for g in gaps:
                assert g["closed_loop"] and len(g["local_extra_m"])==3
                assert ("local_remainder_m" in g)==(exponent>=69)
                assert all(abs(g[k]-1)<.001 for k in ("width_steps","length_steps","area_steps2"))
            reports.append(dict(cuts=rows,contours=gaps,air_links=report["air_links"],free_ports=report["ports"],
                                protected=report["protected_cuts"],exposed=report["exposed_after"]))
    result=dict(files=before,unchanged=True,angles=angles,stages=reports)
    (dest/f"RotationsE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Six rotated pairs verified after both repairs and reloads")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e54 import build
    check_conversion(app,previous,dest,build,54,42)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 42 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),54)
    check_precision(args.dest.resolve(),54)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),54)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),54)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
