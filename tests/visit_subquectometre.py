# SPDX-License-Identifier: GPL-3.0-or-later
"""Cuts of 0.001 qm, preserved vents, editable lining and pedestrian sync."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square
from visit_yoctometre import check_large_offsets
from visit_quectometre import check_full_panel


def check_saved_vents(app,project,dest,step_exponent=0):
    """Mark a slit as intentional, repair its neighbour, then reopen the saved panel."""
    import json
    from visit_levels import Client, visit_fixture, click
    from visit_microleaks import probe, panel, ARM, cut, wall
    from visit_seal import inspect, status

    suffix,tag,unit=(f"E{step_exponent}","steps",10**step_exponent) if step_exponent else ("Subquecto","subqm",10**33)
    rows=[dict(cut(0,.12,.58,1/unit,.12,32,i==1),**{"offset_"+tag:str(-(unit//10**6)+1+2*i)})
          for i in range(3)]
    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        events=wall(1,dict(id=ARM,lining_cuts=rows))+panel()+probe(43)
        events+=click(45,1300,311)+probe(52)+click(54,1300,674)+probe(61)
        events+=click(63,1110,311)+probe(70)
        events+=[dict(frame=74,ctrl=True,key="save"),dict(frame=76,ctrl=False,key="save",down=False)]
        start,marked,selected,fixed=replay("Protection"+suffix,events,135,sample)
        gaps=status(start)["fine_gaps"]
        assert len(gaps)==2 and {tuple(g["cuts"]) for g in gaps}=={(0,),(2,)}
        assert gaps[0]["point"]==gaps[1]["point"]
        assert status(marked)==status(selected)
        assert [status(r)["protected_cuts"] for r in (start,marked,fixed)]==[1,2,2]
        assert [g["cuts"] for g in status(marked)["fine_gaps"]]==[gaps[1]["cuts"]]
        assert not status(fixed)["fine_gaps"]
        for r in (marked,selected,fixed):
            assert not r["sync"]["cells"] and not r["sync"]["rerouted"] and not r["blocked"]
        kept=[dict(row,protected=True) for i,row in enumerate(rows) if i!=gaps[1]["cuts"][0]]
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:kept}
        reopened,=replay("EventsRouverts"+suffix,probe(6),use=sample)
        assert status(reopened)==status(fixed)
        report=inspect(app,sample,dest/("EventsSauves"+suffix+".json"))
        assert report["satisfactory"] and report["protected_cuts"]==2
        assert report["ports"]==9 and not report["obstructed"] and report["exposed_after"]==0
    data=dict(records=records,files=before,unchanged=True,retained=kept,
              checks=sum(len(seq) for seq in records.values()))
    (dest/("Protection"+suffix+".json")).write_text(json.dumps(data,ensure_ascii=False,indent=2),"utf8")
    print("New and pre-existing vent persisted after selective repair in F8")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    paths=args.app.resolve(),args.project.resolve(),args.dest.resolve()
    check(*paths,subquecto=True)
    check_coincident(*paths,subquecto=True)
    check_saved_square(*paths,subquecto=True)
    check_large_offsets(*paths,subquecto=True)
    check_full_panel(*paths,subquecto=True)
    check_saved_vents(*paths)
