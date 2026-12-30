# SPDX-License-Identifier: GPL-3.0-or-later
"""Submillimetre acceptance on copies of the visit, including the F8 actions."""
import argparse
import json
from pathlib import Path
from visit_levels import Client, MeshShadeError, visit_fixture, operation, click, search
from visit_seal import inspect, status
from visit_microleaks import probe, panel, wall
from visit_microleaks import cut, ARM, CORE, BOW, CORE_SLIT, DOOR
def micron(face,u,v,width_um,length_um,angle=0,protected=False):
    return cut(face,u,v,width_um/1e6,length_um/1e6,angle,protected)

SINGLE=dict(id=ARM,lining_cuts=[micron(0,.12,.58,1,120000,32)])
# Parallel slots separated by one micrometre of intact lining at X=539.36 m.
def bow_slot(offset,width,protected=False):
    return micron(1081,.75-offset/1.e6/12.566667,.185+offset/1.e6/12.566667,width,60000,0,protected)
GROUP=[bow_slot(-5,3,True),bow_slot(0,5),bow_slot(7,7)]
CLUSTER=dict(id=BOW,openings=[DOOR],lining_cuts=GROUP)
CORE_VENT=micron(4074,.49107118,.37142847,50,40000,0,True)
NARROW=micron(4076,.636364,.25,10,250000,0)
BATCH=[dict(id=ARM,lining_cuts=[SINGLE["lining_cuts"][0],micron(0,.15,.41,25,160000,-14),micron(0,.21,.23,150,220000,67)]),
       dict(id=CORE,lining_cuts=[NARROW,micron(4074,.25,.2,100,200000,18),CORE_VENT]),
       dict(id="hull.0100",lining_cuts=[micron(5430,.11,.73,500,230000,40)]),
       dict(CLUSTER,lining_cuts=GROUP+[micron(1081,.5,.34,2,20000,88)]),
       dict(id="hull.0130",lining_cuts=[micron(4212,.2,.2,999,450000,35)])]


def sizes(report):
    return sorted(g["width_um"] for g in report["fine_gaps"])


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        clean=inspect(app,project,dest/"ControleMicron.json")
        minimum=clean["minimum_cut_m"]
        assert minimum in (1e-6,1e-9,1e-12,1e-15,1e-18,1e-21,1e-24,1e-27,1e-30,1e-33,1e-36,1e-39,1e-42,1e-45,1e-48,1e-51,1e-54,1e-57,1e-60,1e-63,1e-66,1e-69,1e-72,1e-75,1e-78)
        assert abs(clean["weld_um"]-(5e-8 if minimum==1e-12 else minimum*1e4))<1e-12
        assert clean["satisfactory"] and clean["ports"]==9 and not clean["fine_gaps"]
        assert clean["exposed_before"]==17 and clean["exposed_after"]==clean["exposed_coarse"]==0
        assert all(p["ports_free"] for p in clean["air"])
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
                r=inspect(app,sample,dest/(name+".json"))
                assert not r["physical_intersections"] and not r["obstructed"]
                return r
            initial=current()
            assert initial["minimum_cut_m"]==minimum
            try:
                change(CLUSTER,dict(id=ARM,lining_cuts=[micron(0,.12,.58,.9*minimum*1e6,20000)]))
            except MeshShadeError:
                assert current()==initial
            else:
                raise AssertionError("Invalid dimension accepted")
            change(SINGLE)
            tiny=verify("UnMicrometre")
            gap,=tiny["fine_gaps"]
            assert not tiny["satisfactory"] and gap["air_link"] and gap["closed_loop"]
            assert abs(gap["width_um"]-1)<.001 and abs(gap["area_mm2"]-.12)<.00001
            assert tiny["exposed_coarse"]==0 and tiny["exposed_after"]==17
            change(dict(id=ARM,lining_cuts=[micron(0,.12,.58,1,1,32)]))
            pin=verify("TrouCarre")
            square,=pin["fine_gaps"]
            assert square["air_link"] and pin["exposed_after"]==17 and pin["exposed_coarse"]==0
            assert abs(square["area_mm2"]-1.e-6)<1.e-9
            change(dict(id=ARM,lining_cuts=[]))
            assert verify("RepareMicron")==clean
            change(*BATCH)
            group=verify("DixFentes")
            expected=[1,2,5,7,10,25,100,150,500,999]
            measured=sizes(group)
            assert len(measured)==len(expected) and all(abs(x-y)<.001 for x,y in zip(expected,measured)),measured
            assert not group["satisfactory"] and group["protected_cuts"]==2 and group["cutouts"]==1
            assert all(g["closed_loop"] and g["outline_um"] and len(g["cuts"])==1 for g in group["fine_gaps"])
            near=sorted((g for g in group["fine_gaps"] if g["module"]==BOW and g["width_um"]>4),
                        key=lambda g:g["width_um"])
            assert [g["cuts"] for g in near]==[[1],[2]]
            sep=(near[1]["point"][1]-near[0]["point"][1])*1.e6-sum(g["width_um"] for g in near)/2
            assert abs(sep-1)<.001 and near[0]["point"][0]>539
            # Close just one of the two slits on the bow. Keep the 3 µm vent.
            change(dict(id=BOW,lining_cuts=[GROUP[0],GROUP[2],BATCH[3]["lining_cuts"][3]]))
            after=verify("ColmatageSelectif")
            assert [round(w) for w in sizes(after)]==[1,2,7,10,25,100,150,500,999]
            assert current()["cuts"][BOW][0]==GROUP[0]
            repairs=[]
            for owner,rows in current()["cuts"].items():
                ids={k for g in after["fine_gaps"] if g["module"]==owner for k in g["cuts"]}
                assert all(not rows[k]["protected"] for k in ids)
                repairs.append(dict(id=owner,lining_cuts=[row for i,row in enumerate(rows) if i not in ids]))
            change(*repairs)
            kept=verify("OuverturesMicron")
            assert kept["satisfactory"] and kept["protected_cuts"]==2 and kept["cutouts"]==1
            assert current()["cuts"]=={BOW:[GROUP[0]],CORE:[CORE_VENT]}
        saved,=replay("PassagesMicron",probe(4),use=sample)
        assert not status(saved)["fine_gaps"] and not saved["walls"][2]
        route=search("vigie")+probe(14)+wall(16,dict(id=CORE,lining_cuts=[NARROW,CORE_VENT]))+probe(20)
        route+=wall(22,dict(id=CORE,lining_cuts=[CORE_VENT]))+probe(26)
        route+=wall(28,dict(id=CORE,lining_cuts=[CORE_SLIT,CORE_VENT]))+probe(32)
        route+=operation(34,"history.undo")+probe(38)+operation(40,"history.redo")+probe(44)
        route+=wall(46,dict(id=CORE,lining_cuts=[CORE_VENT]))+probe(50)
        start,small,fixed,large,undo,redo,done=replay("TrajetMicron",route)
        assert abs(sizes(status(small))[0]-10)<.001 and not sizes(status(fixed))
        for row in (small,fixed):
            assert not row["sync"]["cells"] and not row["sync"]["rerouted"]
            assert row["samples"]==start["samples"]
        for row in (large,undo,redo,done):
            assert row["sync"]["rerouted"] and row["sync"]["levels"]==[-40]
            assert row["sync"]["cells"]==6 and row["target"]=="Vigie" and not row["blocked"]
        for row in (large,redo):
            assert all(row["samples"]) and not row["walls"][0]
        for row in (undo,done):
            assert not any(row["samples"]) and row["walls"][0] and row["left"]==start["left"]
        display=wall(1,SINGLE)+panel()+probe(43)
        shown,=replay("DiagnosticMicron",display)
        assert len(sizes(status(shown)))==1
        _,closed=replay("ColmaterMicron",display+click(45,1110,311)+probe(52))
        assert not sizes(status(closed))
        _,protected=replay("ProtegerMicron",display+click(45,1300,311)+probe(52))
        assert not sizes(status(protected)) and status(protected)["protected_cuts"]==1
        both,one=replay("Voisines",wall(1,CLUSTER)+panel()+probe(43)+click(45,1110,311)+probe(52))
        assert [round(w) for w in sizes(status(both))]==[5,7] and len(sizes(status(one)))==1
        assert status(one)["protected_cuts"]==status(one)["cutouts"]==1
        buttons=panel()+probe(43)+click(45,1150,347)+probe(52)+click(54,1300,674)
        buttons+=click(61,1120,274)+probe(68)+click(70,1300,674)+click(77,1120,311)+probe(84)
        virgin,trial,located,clear=replay("EssaiMicron",buttons)
        assert not sizes(status(virgin)) and not sizes(status(clear))
        assert abs(sizes(status(trial))[0]-100*minimum*1e6)<.001 and status(trial)==status(located)
        network("PassagesProteges",[dict(id=CORE,lining_cuts=[CORE_VENT]),
                dict(id=BOW,openings=[DOOR],lining_cuts=[GROUP[0]])],[21,16,231,330],"walk.wall")
    result=dict(records=records,networks=networks,files=before,unchanged=True,requested_um=expected,
                measured_um=measured,spacing_um=sep,checks=sum(len(rows) for rows in records.values()))
    (dest/"submillimetrique.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")
    print("Validated",len(records),result["checks"],measured)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve())
