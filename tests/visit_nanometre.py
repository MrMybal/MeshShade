# SPDX-License-Identifier: GPL-3.0-or-later
"""Nanometre to subquectometre defects in a full visit. All cuts are made on temporary copies."""
import argparse
import json
from pathlib import Path
from visit_levels import Client, MeshShadeError, visit_fixture, operation, click, search, key
from visit_seal import inspect, status
from visit_microleaks import probe, panel, wall
from visit_microleaks import cut, ARM, CORE, BOW, CORE_SLIT, DOOR


def single(unit):
    return dict(id=ARM,lining_cuts=[cut(0,.12,.58,1/unit,.12,32)])


def local_spacing(near,unit,width_key):
    # The two rounded world points coincide and even the local high part
    # alone loses some of the distance on this face.
    import math
    left,right=near
    assert left["origin_m"]==right["origin_m"] and left["point"]==right["point"]
    fields=["local_m","local_residual_m","local_tail_m"]
    if unit>=10**36: fields.append("local_guard_m")
    if unit>=10**54: fields.append("local_extra_m")
    if unit>=10**69: fields.append("local_remainder_m")
    delta=math.fsum(right[k][1]-left[k][1] for k in fields)
    return abs(delta)*unit-(left[width_key]+right[width_key])/2


def square_input(unit,minimum):
    # From format 36 both fields use fractional qm. Earlier formats use
    # separate width and length units.
    width=f"{1e30/unit:g}" if minimum<=1e-33 else str(round(1/(unit*minimum)))
    height=width if minimum<=1e-33 else f"{.001/(unit*minimum):g}"
    square=panel()+click(44,1100,281)+[dict(frame=50,text=width)]+key(52,"enter")
    square+=click(56,1100,312)+[dict(frame=62,text=height)]+key(64,"enter")
    square+=click(68,1150,347)+probe(75)+click(77,1300,674)+probe(84)
    return square


def check(app,project,dest,pico=False,femto=False,atto=False,zepto=False,yocto=False,ronto=False,quecto=False,subquecto=False,step_exponent=0):
    # Replay the same geometry and edits across all supported precisions.
    if step_exponent: unit,tag,suffix=10**step_exponent,"steps",f"E{step_exponent}"
    elif subquecto: unit,tag,suffix=10**33,"subqm","Subquecto"
    elif quecto: unit,tag,suffix=10**30,"qm","Quecto"
    elif ronto: unit,tag,suffix=10**27,"rm","Ronto"
    elif yocto: unit,tag,suffix=10**24,"ym","Yocto"
    elif zepto: unit,tag,suffix=1e21,"zm","Zepto"
    elif atto: unit,tag,suffix=1e18,"am","Atto"
    elif femto: unit,tag,suffix=1e15,"fm","Femto"
    elif pico: unit,tag,suffix=1e12,"pm","Pico"
    else: unit,tag,suffix=1e9,"nm","Nano"
    extra=suffix if unit>=1e12 else ""
    widthKey,lengthKey,areaKey="width_"+tag,"length_"+tag,"area_"+tag+"2"
    perMicron=unit/1e6
    def slot(face,u,v,width,length_um,angle=0,protected=False):
        return cut(face,u,v,width/unit,length_um/1e6,angle,protected)

    SINGLE=single(unit)
    # Parallel slots separated by one test unit of intact lining at X=539.36 m.
    def bow_slot(offset,width,protected=False):
        if unit>=1e15:
            return dict(slot(1081,.75,.185,width,60000,0,protected),**{"offset_"+tag:offset})
        return slot(1081,.75-offset/unit/12.566667,.185+offset/unit/12.566667,width,60000,0,protected)
    GROUP=[bow_slot(-5,3,True),bow_slot(0,5),bow_slot(7,7)]
    CLUSTER=dict(id=BOW,openings=[DOOR],lining_cuts=GROUP)
    CORE_VENT=slot(4074,.49107118,.37142847,50,40000,0,True)
    NARROW=slot(4076,.636364,.25,10,250000,0)
    BATCH=[dict(id=ARM,lining_cuts=[SINGLE["lining_cuts"][0],slot(0,.15,.41,25,160000,-14),slot(0,.21,.23,150,220000,67)]),
           dict(id=CORE,lining_cuts=[NARROW,slot(4074,.25,.2,100,200000,18),CORE_VENT]),
           dict(id="hull.0100",lining_cuts=[slot(5430,.11,.73,500,230000,40)]),
           dict(CLUSTER,lining_cuts=GROUP+[slot(1081,.5,.34,2,20000,88)]),
           dict(id="hull.0130",lining_cuts=[slot(4212,.2,.2,999,450000,35)])]
    RESERVED=slot(0,.12,.58,3,121000,32,True)
    OVERLAP=dict(id=ARM,lining_cuts=[slot(0,.12,.58,5,120000,32),RESERVED])


    def sizes(report):
        return sorted(g[widthKey] for g in report["fine_gaps"])
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        clean=inspect(app,project,dest/("Controle"+suffix+".json"))
        minimum=clean["minimum_cut_m"]
        assert minimum in (1e-9,1e-12,1e-15,1e-18,1e-21,1e-24,1e-27,1e-30,1e-33,1e-36,1e-39,1e-42,1e-45,1e-48,1e-51,1e-54,1e-57,1e-60,1e-63,1e-66,1e-69,1e-72,1e-75,1e-78) and minimum<=1/unit
        if minimum<=1e-36:
            assert clean["cut_step_m"]==minimum and abs(clean["weld_steps"]-.01)<1.e-12
            assert abs(clean["weld_qm"]/(minimum*1e28)-1)<1.e-12
            if step_exponent: assert minimum==1/unit
        elif minimum==1e-33:
            assert clean["subqm_m"]==minimum and abs(clean["weld_subqm"]-.01)<1.e-12
            assert abs(clean["weld_qm"]-1.e-5)<1.e-16
        elif minimum==1e-30: assert abs(clean["weld_qm"]-.01)<1.e-12
        elif minimum==1e-27: assert abs(clean["weld_rm"]-.01)<1.e-12
        elif minimum==1e-24: assert abs(clean["weld_ym"]-.01)<1.e-12
        elif minimum==1e-21: assert abs(clean["weld_zm"]-.01)<1.e-12
        elif minimum==1e-18: assert abs(clean["weld_am"]-.01)<1.e-12
        elif minimum==1e-15: assert abs(clean["weld_fm"]-.01)<1.e-12
        elif minimum==1e-12: assert clean["weld_pm"]==.05
        else: assert clean["weld_nm"]==.01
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
                assert all(p["ports_free"] for p in r["air"]) and r["ports"]==9
                return r
            initial=current()
            assert initial["minimum_cut_m"]==minimum
            for w,h in ((.9*minimum*unit,20000),(10,.9*minimum*1e6)):
                try:
                    change(CLUSTER,dict(id=ARM,lining_cuts=[slot(0,.12,.58,w,h)]))
                except MeshShadeError:
                    assert current()==initial
                else:
                    raise AssertionError("Invalid dimension accepted")
            if unit>=1e15:
                offsetKey="offset_"+tag
                limit=int(unit)//10**6
                invalid=[{offsetKey:value} for value in (0.25,limit+1,-limit-1)]
                if atto: invalid.append(dict(offset_fm=1,offset_am=1))
                if zepto: invalid.extend([dict(offset_zm=1,offset_am=1),dict(offset_zm=1,offset_fm=1)])
                if yocto: invalid.extend([{"offset_ym":1,"offset_"+k:1} for k in ("fm","am","zm")])
                if unit>=10**27:
                    keys=("fm","am","zm","ym","rm","qm","subqm","steps")
                    older=keys[:keys.index(tag)]
                    invalid.extend({offsetKey:"1","offset_"+k:1} for k in older)
                    invalid.extend({offsetKey:v} for v in ("", "01", "-0", "+1", " 3", "1.5", "1e9", "2x",
                                   str(limit+1), str(-limit-1), "0"*24))
                for offsets in invalid:
                    try:
                        change(dict(id=ARM,lining_cuts=[dict(SINGLE["lining_cuts"][0],**offsets)]))
                    except MeshShadeError:
                        assert current()==initial
                    else:
                        raise AssertionError("Invalid fine offset accepted")
            for length,name in ((120000,"Un"+suffix+"metre"),(1/perMicron,"TrouCarre"+suffix)):
                # A round trip through micrometres can round a single step below the project minimum.
                height=1/unit if length==1/perMicron else length/1e6
                change(dict(id=ARM,lining_cuts=[cut(0,.12,.58,1/unit,height,32)]))
                r=verify(name)
                gap,=r["fine_gaps"]
                assert not r["satisfactory"] and gap["air_link"] and gap["closed_loop"]
                assert abs(gap[widthKey]-1)<.001 and abs(gap[lengthKey]-length*perMicron)<.001
                if step_exponent:
                    step_qm=1e30/unit
                    assert abs(gap["width_qm"]/step_qm-1)<.001
                    assert abs(gap["area_qm2"]/(gap[areaKey]*step_qm**2)-1)<1.e-12
                if subquecto:
                    assert abs(gap["width_qm"]-.001)<1.e-9
                    assert abs(gap["area_qm2"]/(gap[areaKey]*1e-6)-1)<1.e-12
                assert abs(gap[areaKey]/(length*perMicron)-1)<.001
                assert r["exposed_coarse"]==0 and r["exposed_after"]==17
            # One tool crosses a protected aperture. Only the two exposed
            # margins matter, and both must map to the unprotected tool.
            change(OVERLAP)
            split=verify("Event"+suffix)
            assert split["protected_cuts"]==1 and split["air_links"]==2
            assert len(sizes(split))==2 and all(abs(x-1)<.001 for x in sizes(split))
            assert all(g["cuts"]==[0] for g in split["fine_gaps"])
            change(dict(id=ARM,lining_cuts=[RESERVED]))
            vent=verify("EventConserve"+extra)
            assert vent["satisfactory"] and vent["protected_cuts"]==1 and not vent["exposed_after"]
            change(dict(id=ARM,lining_cuts=[]))
            assert verify("Repare"+suffix)==clean
            change(*BATCH)
            group=verify("DixFentes"+suffix)
            expected=[1,2,5,7,10,25,100,150,500,999]
            measured=sizes(group)
            assert len(measured)==len(expected) and all(abs(x-y)<.001 for x,y in zip(expected,measured)),measured
            assert not group["satisfactory"] and group["protected_cuts"]==2 and group["cutouts"]==1
            assert all(g["closed_loop"] and g["outline_um"] and len(g["cuts"])==1 for g in group["fine_gaps"])
            near=sorted((g for g in group["fine_gaps"] if g["module"]==BOW and g[widthKey]>4),
                        key=lambda g:g[widthKey])
            assert [g["cuts"] for g in near]==[[1],[2]]
            coords="local_m" if unit>=1e12 else "point"
            if unit>=1e12: assert near[1]["origin_m"]==near[0]["origin_m"]
            sep=abs(near[1][coords][1]-near[0][coords][1])*unit-sum(g[widthKey] for g in near)/2
            if unit>=10**27:
                sep=local_spacing(near,unit,widthKey)
                assert abs(sep-1)<1e-10,sep
            assert abs(sep-1)<.005 and near[0]["point"][0]>539,sep
            if unit>=1e15:
                assert all("local_residual_m" in g for g in group["fine_gaps"])
                if unit>=10**27: assert all("local_tail_m" in g for g in group["fine_gaps"])
                assert abs(sep-1)<.0001
            change(dict(id=BOW,lining_cuts=[GROUP[0],GROUP[2],BATCH[3]["lining_cuts"][3]]))
            after=verify("Colmatage"+suffix)
            assert [round(w) for w in sizes(after)]==[1,2,7,10,25,100,150,500,999]
            assert current()["cuts"][BOW][0]==GROUP[0]
            repairs=[]
            for owner,rows in current()["cuts"].items():
                ids={k for g in after["fine_gaps"] if g["module"]==owner for k in g["cuts"]}
                assert all(not rows[k]["protected"] for k in ids)
                repairs.append(dict(id=owner,lining_cuts=[row for i,row in enumerate(rows) if i not in ids]))
            change(*repairs)
            kept=verify("Ouvertures"+suffix)
            assert kept["satisfactory"] and kept["protected_cuts"]==2 and kept["cutouts"]==1
            assert current()["cuts"]=={BOW:[GROUP[0]],CORE:[CORE_VENT]}
        saved,=replay("Passages"+suffix,probe(4),use=sample)
        assert not status(saved)["fine_gaps"] and not saved["walls"][2]
        route=search("vigie")+probe(14)+wall(16,dict(id=CORE,lining_cuts=[NARROW,CORE_VENT]))+probe(20)
        route+=wall(22,dict(id=CORE,lining_cuts=[CORE_VENT]))+probe(26)
        route+=wall(28,dict(id=CORE,lining_cuts=[CORE_SLIT,CORE_VENT]))+probe(32)
        route+=operation(34,"history.undo")+probe(38)+operation(40,"history.redo")+probe(44)
        route+=wall(46,dict(id=CORE,lining_cuts=[CORE_VENT]))+probe(50)
        if step_exponent>=42:
            route+=wall(52,dict(id=CORE,lining_cuts=[dict(NARROW,width=1/unit),CORE_VENT]))+probe(56)
            route+=wall(58,dict(id=CORE,lining_cuts=[CORE_VENT]))+probe(62)
        start,small,fixed,large,undo,redo,done,*at_limit=replay("Trajet"+suffix,route)
        if step_exponent>=42:
            opened,closed=at_limit
            width,=sizes(status(opened))
            assert abs(width-1)<.001 and not sizes(status(closed))
            for row in at_limit:
                assert status(row)["protected_cuts"]==1 and not row["blocked"]
                assert row["left"]==done["left"] and row["walls"]==done["walls"]
        assert abs(sizes(status(small))[0]-10)<.001 and not sizes(status(fixed))
        for row in (small,fixed,*at_limit):
            assert not row["sync"]["cells"] and not row["sync"]["rerouted"]
            assert row["samples"]==start["samples"] and row["target"]=="Vigie"
        for row in (large,undo,redo,done):
            assert row["sync"]["rerouted"] and row["sync"]["levels"]==[-40]
            assert row["sync"]["cells"]==6 and row["target"]=="Vigie" and not row["blocked"]
        for row in (large,redo):
            assert all(row["samples"]) and not row["walls"][0]
        for row in (undo,done):
            assert not any(row["samples"]) and row["walls"][0] and row["left"]==start["left"]
        display=wall(1,SINGLE)+panel()+probe(43)
        shown,=replay("Diagnostic"+suffix,display)
        assert abs(sizes(status(shown))[0]-1)<.001
        _,closed=replay("Colmater"+suffix,display+click(45,1110,311)+probe(52))
        assert not sizes(status(closed))
        _,protected=replay("Proteger"+suffix,display+click(45,1300,311)+probe(52))
        assert not sizes(status(protected)) and status(protected)["protected_cuts"]==1
        both,one=replay("Voisines"+suffix,wall(1,CLUSTER)+panel()+probe(43)+click(45,1110,311)+probe(52))
        assert [round(w) for w in sizes(status(both))]==[5,7] and len(sizes(status(one)))==1
        assert status(one)["protected_cuts"]==status(one)["cutouts"]==1
        two,none=replay("BordsEvent"+extra,wall(1,OVERLAP)+panel()+probe(43)+click(45,1110,311)+probe(52))
        assert len(sizes(status(two)))==2 and not sizes(status(none)) and status(none)["protected_cuts"]==1
        buttons=panel()+probe(43)+click(45,1150,347)+probe(52)+click(54,1300,674)
        buttons+=click(61,1120,274)+probe(68)+click(70,1300,674)+click(77,1120,311)+probe(84)
        virgin,trial,located,clear=replay("Essai"+suffix,buttons)
        assert not sizes(status(virgin)) and not sizes(status(clear))
        assert abs(sizes(status(trial))[0]-100*minimum*unit)<.001 and status(trial)==status(located)
        square=square_input(unit,minimum)
        typed,shown=replay("CarreSaisi"+extra,square)
        assert status(typed)==status(shown)
        hole,=status(shown)["fine_gaps"]
        assert all(abs(hole[k]-1)<.001 for k in (widthKey,lengthKey,areaKey))
        network("PassagesProteges"+suffix,[dict(id=CORE,lining_cuts=[CORE_VENT]),
                dict(id=BOW,openings=[DOOR],lining_cuts=[GROUP[0]])],[21,16,231,330],"walk.wall")
    result=dict(records=records,networks=networks,files=before,unchanged=True,
                checks=sum(len(rows) for rows in records.values()))
    result.update({"requested_"+tag:expected,"measured_"+tag:measured,"spacing_"+tag:sep})
    (dest/(suffix.lower()+"fuites.json")).write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")
    print("Validated",len(records),result["checks"],measured)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve())
