# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-60 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion


def check_origins(app,project,dest,exponent=60):
    """Measure retained contours after reordering cuts changes the local frame."""
    import json
    from decimal import Decimal, localcontext
    from visit_microleaks import cut, ARM
    from visit_levels import Client, visit_fixture
    from visit_seal import inspect

    fields=("origin_m","local_m","local_residual_m","local_tail_m","local_guard_m","local_extra_m")
    if exponent>=69: fields+=("local_remainder_m",)
    def centre(g):
        return tuple(sum(Decimal.from_float(g[k][i]) for k in fields) for i in range(3))

    step=1/10**exponent
    groups=[]
    for u,v,angle,sign in ((.12,.58,32,1),(.15,.41,-14,-1),(.21,.23,67,1)):
        groups.append([dict(cut(0,u,v,step,.12,angle,i==1),offset_steps=str(sign*(10**(exponent-6)-2*i)))
                       for i in range(3)])
    all_cuts=[r for group in groups for r in group]
    vents=[group[1] for group in groups]
    partial=[r for group in (groups[1],groups[2],groups[0]) for r in group[1:]]
    last=vents+[groups[2][2]]
    stages=[]
    positions={}
    drifts=[]
    with (visit_fixture(app,project,dest) as (sample,_,_,_,_,before),
          Client(app.parent/"bin/meshshade-cli.exe") as client, localcontext() as ctx):
        ctx.prec=108
        client.invoke("scene.open",path=str(sample))
        # The third site yields a contour but no clear local air path.
        # A negative ray test alone must never pass the geometric audit.
        for rows,expected,links in ((all_cuts,6,4),(all_cuts[::-1],6,4),(partial,3,2),(last,1,0),(vents,0,0)):
            revision=client.invoke("walk.seal")["revision"]
            client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,sample.parent/"origins.json")
            gaps=report["fine_gaps"]
            print("Origins",expected,len(gaps),report["air_links"],report["protected_cuts"],flush=True)
            assert report["protected_cuts"]==3 and all(vent in rows for vent in vents)
            assert report["ports"]==9 and not report["obstructed"]
            assert report["satisfactory"]==(expected==0) and report["exposed_after"]==(17 if links else 0)
            assert len(gaps)==expected and report["air_links"]==links
            assert sorted(g["cuts"] for g in gaps)==[[i] for i,r in enumerate(rows) if not r["protected"]]
            for g in gaps:
                assert g["closed_loop"] and abs(g["width_steps"]-1)<.001 and abs(g["length_mm"]-120)<.001
                index,=g["cuts"]
                key=all_cuts.index(rows[index])
                assert g["probed"] and g["air_link"]==(key<6)
                point=centre(g)
                if key in positions:
                    delta=sum((a-b)**2 for a,b in zip(point,positions[key])).sqrt()*10**exponent
                    drifts.append(delta)
                else:
                    positions[key]=point
            stages.append(dict(cuts=rows,contours=gaps,air_links=report["air_links"],
                               protected=report["protected_cuts"],exposed=report["exposed_after"],
                               satisfactory=report["satisfactory"],free_ports=report["ports"]-report["obstructed"]))
        anchors={tuple(g["origin_m"]) for stage in stages for g in stage["contours"]}
        assert len(anchors)==3 and len(positions)==6 and len(drifts)==10
        assert max(drifts)<Decimal("1e-12"),max(drifts)
    result=dict(files=before,unchanged=True,stages=stages,origins=len(anchors),comparisons=len(drifts),
                max_drift_steps=str(max(drifts)))
    (dest/f"OriginesE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Reordered, re-anchored and repaired cuts",len(drifts),"centres rechecked",max(drifts))


def check_modules(app,project,dest,exponent=60):
    """Inject and repair one minimum square beside a reserved vent on each module."""
    import json
    from visit_microleaks import cut
    from visit_levels import Client, visit_fixture
    from visit_seal import inspect

    step=1/10**exponent
    seal=json.loads(project.read_bytes())["walk_layout"]["building"]["envelope"]["seal"]
    panels={}
    for face,(owner,*_) in enumerate(seal["faces"]):
        panels.setdefault(owner,face)
    assert len(panels)==339
    summary=[]
    with (visit_fixture(app,project,dest) as (sample,_,_,_,_,before),
          Client(app.parent/"bin/meshshade-cli.exe") as client):
        client.invoke("scene.open",path=str(sample))
        initial=client.invoke("walk.seal")
        assert not initial["cuts"] and initial["minimum_cut_m"]==step
        expected={}
        def update(changes):
            current=client.invoke("walk.seal")
            client.invoke("walk.wall",expected_revision=current["revision"],
                          changes=[dict(id=k,lining_cuts=v) for k,v in changes.items()])
            expected.update(changes)
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]==expected
            report=inspect(app,sample,sample.parent/"panels.json")
            assert report["ports"]==9 and not report["obstructed"]
            assert report["protected_cuts"]==len(expected)
            return report
        # The air probe covers up to 64 contours in one pass.
        for start in range(0,len(panels),64):
            batch={}
            for owner,face in list(panels.items())[start:start+64]:
                batch[owner]=[dict(cut(face,.25,.375,step,step,face%180,protected),
                                   offset_steps=str(delta)) for protected,delta in ((True,-1),(False,1))]
            opened=update(batch)
            gaps=opened["fine_gaps"]
            print("Panel batch",start,len(batch),len(gaps),opened["air_links"],flush=True)
            assert not opened["satisfactory"] and len(gaps)==len(batch)
            assert {g["module"] for g in gaps}==set(batch)
            repair={}
            for g in gaps:
                owner=g["module"]
                assert g["closed_loop"] and g["probed"] and g["cuts"]==[1]
                assert all(abs(g[k]-1)<.001 for k in ("width_steps","length_steps","area_steps2"))
                repair[owner]=[r for i,r in enumerate(batch[owner]) if i not in g["cuts"]]
                assert repair[owner]==[batch[owner][0]]
            closed=update(repair)
            assert closed["satisfactory"] and not closed["fine_gaps"]
            assert not closed["air_links"] and not closed["exposed_after"]
            summary.append(dict(contours=gaps,air_links=opened["air_links"],
                                retained=closed["protected_cuts"],free_ports=closed["ports"],
                                residual=len(closed["fine_gaps"]),exposed=closed["exposed_after"]))
    result=dict(files=before,unchanged=True,modules=len(panels),batches=summary)
    (dest/f"ModulesE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("All lining modules repaired, protected vents preserved",len(expected))


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e60 import build
    check_conversion(app,previous,dest,build,60,44)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 44 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),60)
    check_precision(args.dest.resolve(),60)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),60)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),60)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),60)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),60)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
