# SPDX-License-Identifier: GPL-3.0-or-later
"""Femtometre cuts, air probes, selective repairs, F8 and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check

def check_coincident(app,project,dest,atto=False,zepto=False,yocto=False,ronto=False,quecto=False,subquecto=False,step_exponent=0):
    """Three separate slits whose centres have the same rounded world coordinates."""
    import json
    import math
    from visit_levels import Client, visit_fixture
    from visit_microleaks import ARM, cut, click, panel, probe, wall
    from visit_seal import inspect, status

    if step_exponent: unit,tag,suffix=10**step_exponent,"steps",f"E{step_exponent}"
    elif subquecto: unit,tag,suffix=10**33,"subqm","Subquecto"
    elif quecto: unit,tag,suffix=10**30,"qm","Quecto"
    elif ronto: unit,tag,suffix=10**27,"rm","Ronto"
    elif yocto: unit,tag,suffix=10**24,"ym","Yocto"
    elif zepto: unit,tag,suffix=1e21,"zm","Zepto"
    elif atto: unit,tag,suffix=1e18,"am","Atto"
    else: unit,tag,suffix=1e15,"fm","Femto"
    reportSuffix=suffix if unit>=1e18 else ""
    slots=[dict(cut(0,.12,.58,1/unit,.12,protected=k==4),**{"offset_"+tag:k}) for k in (-2,0,2,4)]
    def localDistance(a,b):
        # Add residual differences after subtracting the large components.
        fields=["local_m","local_residual_m"]
        if unit>=10**27: fields.append("local_tail_m")
        if unit>=10**36: fields.append("local_guard_m")
        if unit>=10**54: fields.append("local_extra_m")
        if unit>=10**69: fields.append("local_remainder_m")
        return math.hypot(*(math.fsum(a[k][i]-b[k][i] for k in fields) for i in range(3)))*unit
    with visit_fixture(app,project,dest) as (sample,replay,*_), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(project))
        def verify(name,rows):
            revision=client.invoke("walk.seal")["revision"]
            client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,dest/(name+reportSuffix+".json"))
            assert report["protected_cuts"]==1 and not report["obstructed"]
            assert report["ports"]==9 and report["air_links"]==len(rows)-1
            gaps=sorted(report["fine_gaps"],key=lambda g:g["cuts"])
            assert [g["cuts"] for g in gaps]==[[k] for k in range(len(rows)-1)]
            assert all(abs(g["width_"+tag]-1)<.001 for g in gaps)
            assert report["satisfactory"]==(len(rows)==1)
            return gaps
        original=verify("PositionsLocales",slots)
        assert len({tuple(g["point"]) for g in original})==1
        for a,b in zip(original,original[1:]):
            assert a["origin_m"]==b["origin_m"]
            assert abs(localDistance(a,b)-2)<.01
        # Select the middle contour in F8 before repairing it. The order
        # of traversal need not be the same as the ordering of edit indices.
        order=json.loads((dest/("PositionsLocales"+reportSuffix+".json")).read_text("utf8"))["fine_gaps"]
        index=next(i for i,g in enumerate(order) if g["cuts"]==[1])
        display=wall(1,dict(id=ARM,lining_cuts=slots))+panel()
        for step in range(index):
            display+=click(43+7*step,1300,274)
        frame=44+7*index
        display+=probe(frame)
        shown,=replay("Decalage"+suffix,display)
        assert status(shown)["fine_gaps"][index]["cuts"]==[1]
        _,closed=replay("Choix"+suffix,display+click(frame+2,1110,311)+probe(frame+10))
        remaining=status(closed)
        assert remaining["protected_cuts"]==1 and len(remaining["fine_gaps"])==2
        for g in remaining["fine_gaps"]:
            assert min(localDistance(g,old) for old in original[::2])<.01
        middle=original[1]["cuts"][0]
        pair=verify("PositionCentraleReparee",[s for i,s in enumerate(slots) if i!=middle])
        for before,after in zip(original[::2],pair):
            assert localDistance(before,after)<.01
        assert not verify("PositionReservee",slots[-1:])
    print("Three rounded positions distinguished, middle slit repaired, reserved vent retained")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve(),femto=True)
    check_coincident(args.app.resolve(),args.project.resolve(),args.dest.resolve())
