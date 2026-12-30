# SPDX-License-Identifier: GPL-3.0-or-later
"""Sub-metre hull defects. Test the final surfaces, native airflow, UI and live routing."""
from pathlib import Path
import argparse
import json
from visit_levels import Client, MeshShadeError, visit_fixture, operation, click, key, search
from visit_walls import DOOR, wall
from visit_seal import inspect, status

ARM="hull.0137"
CORE="hull.0113"
BOW="hull.0428"


def cut(face,u,v,width,height,angle=0,protected=False):
    return dict(face=face,u=u,v=v,width=width,height=height,angle=angle,protected=protected)


SLITS=[cut(0,.12,.58,.001,.12,32),cut(0,.15,.41,.005,.16,-14),cut(0,.21,.23,.02,.22,67)]
CORE_SLIT=cut(4076,.636364,.25,.9,3)
VENT=cut(4074,.49107118,.37142847,.15,.4,protected=True)
DOOR_SLIT=cut(1081,.75,.185,.05,.22,-10)
CASES=[dict(id=ARM,lining_cuts=SLITS),
       dict(id=CORE,lining_cuts=[CORE_SLIT,cut(4074,.25,.2,.08,.2,18),VENT]),
       dict(id="hull.0100",lining_cuts=[cut(5430,.11,.73,.01,.23,40)]),
       dict(id=BOW,openings=[DOOR],lining_cuts=[DOOR_SLIT]),
       dict(id="hull.0130",lining_cuts=[cut(4212,.2,.2,.3,.45,35)])]
POINTS=[[109.5,65.75,-40],[109.75,65.25,-40],[109.75,65.5,-40],
        [109.75,65.75,-40],[110.5,66,-40],[110.5,66.25,-40]]
WALLS=[[110.1396,65.8331,-38.5],[112.8677,60.9675,-29.75],
       [539.36,0,1.65],[539.36,2.9677,1.65],[539.36,4,1.65]]


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,walls=WALLS))]


def panel():
    return (key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
            +[dict(frame=26,text="0137")]+click(29,1140,214)+click(36,1310,675))


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        clean=inspect(app,project,dest/"EtancheiteFine.json")
        assert clean["satisfactory"] and clean["ports"]==9 and not clean["fine_gaps"]
        assert clean["exposed_before"]==17 and clean["exposed_after"]==clean["exposed_coarse"]==0
        assert all(p["ports_free"] for p in clean["air"])
        single=dict(id=ARM,lining_cuts=SLITS[:1])
        with Client(app.parent/"bin/meshshade-cli.exe") as c:
            c.invoke("scene.open",path=str(project))
            def current():
                return c.invoke("walk.seal")
            def change(*ops):
                c.invoke("walk.wall",expected_revision=current()["revision"],changes=list(ops))
            def verify(name):
                expected=current()["cuts"]
                c.invoke("scene.save",path=str(sample))
                c.invoke("scene.open",path=str(sample))
                assert current()["cuts"]==expected
                return inspect(app,sample,dest/(name+".json"))
            initial=current()
            assert c.invoke("walk.seal",id=ARM)["faces"][0]["face"]==0
            for invalid in [dict(width=initial.get("minimum_cut_m",.001)/10),dict(height=5),dict(u=.9,v=.9),dict(face=4076)]:
                try:
                    change(dict(id=CORE,lining_cuts=[VENT]),dict(id=ARM,lining_cuts=[dict(SLITS[0],**invalid)]))
                except MeshShadeError:
                    assert current()==initial
                else:
                    raise AssertionError(invalid)
            change(single)
            tiny=verify("UnMillimetre")
            gap,=tiny["fine_gaps"]
            assert not tiny["satisfactory"] and gap["air_link"] and gap["closed_loop"]
            assert not tiny["physical_intersections"] and abs(gap["width_mm"]-1)<.05
            assert tiny["exposed_coarse"]==0 and tiny["exposed_after"]==17
            change(dict(id=ARM,lining_cuts=[]))
            assert verify("Colmatage")==clean
            change(*CASES)
            multiple=verify("FentesMultiples")
            assert not multiple["satisfactory"] and not multiple["physical_intersections"]
            assert multiple["cutouts"]==multiple["protected_cuts"]==1
            sizes=[1,5,10,20,50,80,300,900]
            measured=sorted(g["width_mm"] for g in multiple["fine_gaps"])
            assert len(measured)==len(sizes) and all(abs(x-y)<.1 for x,y in zip(sizes,measured)),measured
            assert all(g["closed_loop"] and len(g["cuts"])==1 for g in multiple["fine_gaps"])
            # Repair only the measured intervals. Never reset a whole module.
            targets={}
            for g in multiple["fine_gaps"]:
                targets.setdefault(g["module"],set()).update(g["cuts"])
            ops=[]
            for owner,indices in targets.items():
                rows=current()["cuts"][owner]
                assert not any(rows[k]["protected"] for k in indices)
                ops.append(dict(id=owner,lining_cuts=[v for i,v in enumerate(rows) if i not in indices]))
            change(*ops)
            saved=verify("OuverturesFines")
            assert saved["satisfactory"] and not saved["fine_gaps"] and not saved["obstructed"]
            assert saved["cutouts"]==saved["protected_cuts"]==1
        restored,=replay("PassagesConserves",probe(4),use=sample)
        assert restored["walls"]==[True,False,False,True,True],restored["walls"]
        route=search("vigie")+probe(14)+wall(16,CASES[1])+probe(20)
        route+=wall(22,dict(id=CORE,lining_cuts=[VENT]))+probe(26)
        route+=operation(28,"history.undo")+probe(32)+operation(34,"history.redo")+probe(38)
        route+=wall(40,single)+probe(44)+wall(46,dict(id=ARM,lining_cuts=[]))+probe(50)
        start,breach,done,undo,redo,micro,again=replay("GuidageFin",route)
        for row in (breach,done,undo,redo):
            assert row["sync"]["rerouted"] and row["sync"]["levels"]==[-40]
            assert row["sync"]["cells"]==6 and row["target"]=="Vigie" and not row["blocked"]
        for row in (breach,undo):
            assert len(status(row)["fine_gaps"])==2 and all(row["samples"]) and not row["walls"][0]
        for row in (done,redo,micro,again):
            assert row["walls"][:2]==[True,False] and not any(row["samples"]) and row["left"]==start["left"]
        assert len(status(micro)["fine_gaps"])==1 and not status(again)["fine_gaps"]
        assert all(not r["sync"]["cells"] and not r["sync"]["rerouted"] for r in (micro,again))
        display=wall(1,single)+panel()+probe(43)
        shown,=replay("DiagnosticFin",display)
        assert len(status(shown)["fine_gaps"])==1
        _,fixed=replay("Colmater",display+click(45,1110,311)+probe(52))
        assert not status(fixed)["fine_gaps"]
        _,protected=replay("Proteger",display+click(45,1300,311)+probe(52))
        assert not status(protected)["fine_gaps"] and status(protected)["protected_cuts"]==1
        network("ApresColmatage",[dict(id=CORE,lining_cuts=[VENT]),dict(id=BOW,openings=[DOOR])],
                [21,16,231,330],"walk.wall")
    result=dict(records=records,networks=networks,files=before,unchanged=True,requested_mm=sizes,measured_mm=measured,
                checks=sum(len(rows) for rows in records.values()))
    (dest/"microfuites.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")
    print("Validated",len(records),result["checks"],measured)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve())
