# SPDX-License-Identifier: GPL-3.0-or-later
"""Yoctometre cuts, air probes, selective repairs, F8 and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square


def check_large_offsets(app,project,dest,ronto=False,quecto=False,subquecto=False,step_exponent=0):
    """At both ends of a 2 µm span, integer offsets differ by only two units."""
    import math
    from visit_levels import Client, visit_fixture
    from visit_microleaks import ARM, cut
    from visit_seal import inspect

    # The centres are two units from each vent edge, at 32 degrees. Within
    # each pair a conversion of the offsets to double would lose the gap.
    if step_exponent>=42:
        suffix,tag,unit=f"E{step_exponent}","steps",10**step_exponent
        vents=[dict(cut(0,.12,.58,1000/unit,.122,32,True),offset_steps=str(unit//10**6)),
               dict(cut(0,.12,.58,1000000/unit,.122,32,True),offset_steps=str(-(unit//10**6)))]
    elif step_exponent==39:
        suffix,tag,unit="E39","steps",10**39
        vents=[dict(cut(0,.12,.58,1e-36,.122,32,True),offset_steps=str(10**33)),
               dict(cut(0,.12,.58,1e-33,.122,32,True),offset_subqm=str(-10**27))]
    elif step_exponent==36:
        suffix,tag,unit="E36","steps",10**36
        vents=[dict(cut(0,.12,.58,1e-33,.122,32,True),offset_subqm=str(10**27)),
               dict(cut(0,.12,.58,1e-30,.122,32,True),offset_qm=str(-10**24))]
    elif subquecto:
        suffix,tag,unit="Subquecto","subqm",10**33
        vents=[dict(cut(0,.12,.58,1e-30,.122,32,True),offset_qm=str(10**24)),
               dict(cut(0,.12,.58,1e-27,.122,32,True),offset_rm=str(-10**21))]
    elif quecto:
        suffix,tag,unit="Quecto","qm",10**30
        vents=[dict(cut(0,.12,.58,1e-27,.122,32,True),offset_rm=str(10**21)),
               dict(cut(0,.12,.58,1e-24,.122,32,True),offset_ym=-10**18)]
    elif ronto:
        suffix,tag,unit="Ronto","rm",10**27
        vents=[dict(cut(0,.12,.58,1e-24,.122,32,True),offset_ym=10**18),
               dict(cut(0,.12,.58,1e-21,.122,32,True),offset_zm=-10**15)]
    else:
        suffix,tag,unit="Yocto","ym",10**24
        vents=[dict(cut(0,.12,.58,1e-21,.122,32,True),offset_zm=10**15),
               dict(cut(0,.12,.58,1e-18,.122,32,True),offset_am=-10**12)]
    limit=unit//10**6
    offsets=[limit-502,limit-504,-limit+500002,-limit+500004]
    if unit>=10**27: offsets=list(map(str,offsets))
    slits=[dict(cut(0,.12,.58,1/unit,.12,32),**{"offset_"+tag:d}) for d in offsets]
    def distance(a,b):
        assert a["origin_m"]==b["origin_m"]
        fields=["local_m","local_residual_m"]
        if unit>=10**27: fields.append("local_tail_m")
        if unit>=10**36: fields.append("local_guard_m")
        if unit>=10**54: fields.append("local_extra_m")
        if unit>=10**69: fields.append("local_remainder_m")
        return math.hypot(*(math.fsum(a[k][i]-b[k][i] for k in fields) for i in range(3)))*unit

    with visit_fixture(app,project,dest) as (sample,*_), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(project))
        def verify(name,extra):
            rows=vents+extra
            revision=client.invoke("walk.seal")["revision"]
            client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,dest/(name+".json"))
            assert report["protected_cuts"]==2 and report["ports"]==9 and not report["obstructed"]
            assert report["air_links"]==len(extra) and report["satisfactory"]==(not extra)
            assert report["exposed_after"]==(17 if extra else 0)
            gaps=sorted(report["fine_gaps"],key=lambda g:g["cuts"])
            assert [g["cuts"] for g in gaps]==[[i+2] for i in range(len(extra))]
            assert all(abs(g["width_"+tag]-1)<.001 for g in gaps)
            return gaps
        original=verify("DecalagesExtremes"+suffix,slits)
        for i in (0,2):
            assert original[i]["point"]==original[i+1]["point"]
            assert abs(distance(original[i],original[i+1])-2)<.01
        kept=verify("ColmatageExtremes"+suffix,slits[1::2])
        for a,b in zip(original[1::2],kept):
            assert distance(a,b)<.01
        assert not verify("EventsExtremes"+suffix,[])
    print("Both signed limits verified, selective repair and legacy vents retained")

    # Exercise the actual panel command, with the two vents on the same panel.
    import json
    from visit_levels import operation, click
    from visit_microleaks import probe, panel, wall
    from visit_seal import status
    with visit_fixture(app,project,dest) as (_,replay,_,records,_,before):
        show=wall(1,dict(id=ARM,lining_cuts=vents+slits))+panel()+probe(43)
        shown,=replay("BordsLimites"+suffix,show)
        assert len(status(shown)["fine_gaps"])==4
        events=show+click(45,1110,542)+probe(53)
        events+=operation(55,"history.undo")+probe(61)+operation(63,"history.redo")+probe(69)
        initial,closed,undo,redo=replay("PanneauLimites"+suffix,events)
        assert status(initial)==status(undo)==status(shown)
        assert status(closed)==status(redo) and not status(closed)["fine_gaps"]
        for row in (initial,closed,undo,redo):
            assert status(row)["protected_cuts"]==2
            assert row["identical_masks"] and row["same_structure"] and not row["blocked"]
        for row in (closed,undo,redo):
            assert not row["sync"]["cells"] and not row["sync"]["rerouted"]
    report=dict(records=records,files=before,unchanged=True,**{"offsets_"+tag:offsets},
                checks=sum(len(rows) for rows in records.values()))
    (dest/("LimitesF8"+suffix+".json")).write_text(json.dumps(report,ensure_ascii=False,indent=2),"utf8")
    print("F8 panel repair, undo and redo verified at both offset limits")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    paths=args.app.resolve(),args.project.resolve(),args.dest.resolve()
    check(*paths,yocto=True)
    check_coincident(*paths,yocto=True)
    check_saved_square(*paths,yocto=True)
    check_large_offsets(*paths)
