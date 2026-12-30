# SPDX-License-Identifier: GPL-3.0-or-later
"""Test original deck contours in the native controller, renderer and SDK."""
from pathlib import Path
from copy import deepcopy
import argparse
import hashlib
import json
import shutil
from visit_levels import Client, MeshShadeError, visit_fixture, edit, operation, click, key, search

POINTS=[[220,0,0],[219,1,0],[217,0,0],[220,3,0],[225,0,0],[190,-9,0],[190,-9,-25],
        [208,0,0],[210,1.5,0],[230,0,0],[545,0,0],[550,0,0],[215,0,0],[220,0,10],
        [220,0,-.4],[222,1,0],[221,0,0],[217.5,-1.5,0],[217.5,1.5,0],[219,0,6],
        [228,0,0],[239,0,0],[535,0,0],[510,0,0],[-110,190.5,0],[532.5,0,0]]
HOLE=[[217,-2],[223,-2],[223,2],[217,2]]
ENTRY=[[185,-14],[195,-14],[195,-4],[185,-4]]


def probe(t,full=True):
    return [dict(frame=t,visit_probe=dict(compare=full,points=POINTS,slabs=POINTS))]


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            model=client.invoke("walk.structure")
            decks={k:v["contours"] for k,v in model["items"].items() if v["type"]=="level"}
            assert len(decks)==21 and sum(map(len,decks.values()))==508

            def ground(*holes,delta=0):
                r=deepcopy(decks["deck.14"])
                for i in [4,5]:
                    r[0][i][0]+=delta
                return dict(id="deck.14",contours=r+list(holes))

            bad=[[],[[[205,1],[212,1]]],[[[1000,0],[210,-2],[210,2]]],
                 [[[195,0],[200,5],[200,0],[195,5]]],
                 [[[215,0],[216,0],[216,0],[216,1]]],[HOLE,HOLE],
                 [HOLE,[[221,0],[225,1],[225,0]]],[[[0,0],[1,1],[2,2]]]]
            for rings in bad:
                try:
                    client.invoke("walk.build",expected_revision=model["revision"],changes=[
                        dict(id="deck.21",z=87),dict(id="deck.14",contours=rings)])
                except MeshShadeError:
                    assert client.invoke("walk.structure")==model
                else:
                    raise AssertionError(rings)

        def resized(key,factor):
            r=deepcopy(decks[key])
            center=[sum(p[i] for p in r[0])/len(r[0]) for i in [0,1]]
            r[0]=[[center[i]+factor*(p[i]-center[i]) for i in [0,1]] for p in r[0]]
            return dict(id=key,contours=r)

        # Complete all destinations, including a diversion via Forum when Accueil loses support.
        network("CourEtExtension",[ground(HOLE,delta=10)],[21,16,231,330])
        network("AccueilIsole",[ground(ENTRY)],[21,16,231,322])
        network("TransitEtVigie",[resized("deck.03",1.005),resized("deck.21",1.03)],[21,16,231,330])
        low=dict(id="new",type="level",name="Jardin",z=10,x=234,y=0)
        car=dict(id="car",type="shaft",x=234,y=0,levels=["deck.14","new"])
        network("Jardin",[ground(HOLE,delta=10),low,car],[22,17,232,332])

        # Mouse edits are committed at release, and each counts as one undo.
        cut=search("cafe")+probe(14)+key(16,"contours")+click(21,1315,416)+probe(28)
        start,hole=replay("VideProtege",cut+key(30,"contours"),39)
        assert start["slabs"][0] and start["slabs"][14]
        assert hole["contour_level"]=="deck.14" and hole["contour_ring"]==3
        assert not hole["slabs"][0] and not hole["slabs"][14] and not hole["samples"][0]
        assert hole["sync"]["building"]["contours"][0]["removed_m2"]==24
        assert start["left"]<hole["left"] and hole["sync"]["levels"]==[0]
        assert hole["samples"][24]==start["samples"][24] and hole["slabs"][19]==start["slabs"][19]
        drag=cut+[dict(frame=30,mouse=[440,499]),dict(frame=32,left=True),
                  dict(frame=35,mouse=[513,499]),dict(frame=38,left=False)]+probe(42)
        moved=replay("Contours",drag)[-1]
        assert moved["sync"]["building"]["contours"][0]["removed_m2"]==18
        assert not hole["samples"][17] and moved["samples"][17] and moved["slabs"][17]
        assert start["left"]<moved["left"]<hole["left"]
        log=drag+click(45,1095,550)+probe(52)+click(54,1212,550)+probe(60)
        log+=click(62,1354,550)+probe(69)+click(72,1122,114)
        undone,redone,baseline=replay("TroisBras",log)[-3:]
        assert undone["samples"]==hole["samples"] and redone["slabs"]==moved["slabs"]
        assert baseline["samples"]==start["samples"] and baseline["slabs"]==start["slabs"]
        assert baseline["left"]==start["left"]
        # Draw a polygon point by point, then insert and remove an intermediate vertex.
        draw=search("cafe")+key(16,"contours")+click(21,1325,115)+click(27,1111,415)
        for i,(x,y) in enumerate([(636,495),(765,495),(765,450),(698,405),(636,425)]):
            draw+=click(33+6*i,x,y)
        draw+=click(65,1115,416)+probe(72)+click(75,1115,368)+probe(82)+click(85,1310,372)+probe(92)
        traced,split,joined=replay("TraceLibre",draw)
        assert traced["sync"]["building"]["contours"][0]["removed_m2"]==29.8125
        assert split["contour_vertex"]==1 and traced["slabs"]==split["slabs"]==joined["slabs"]
        assert traced["samples"]==split["samples"]==joined["samples"]
        # Move the two actual bow vertices in the original plan. The other arms stay in place.
        stretch=key(2,"contours")+probe(7,False)
        for frame,y in [(10,389),(24,511)]:
            stretch+=[dict(frame=frame,mouse=[915,y]),dict(frame=frame+2,left=True),
                      dict(frame=frame+6,mouse=[942,y]),dict(frame=frame+9,left=False)]
        old,wide=replay("EmpriseEtendue",stretch+probe(40))
        assert not old["samples"][10] and wide["samples"][10] and wide["slabs"][10]
        assert wide["samples"][24]==old["samples"][24]
        # A retreat of the outer edge must remove an actual destination, then restore it.
        edge=search("belvedere")+probe(16)+edit(19,ground(delta=-8))+probe(23)
        edge+=edit(27,ground(delta=10))+probe(31)+key(35,"contours")
        first,short,long=replay("Proue",edge,42)
        assert first["destination"]==[532.5,0,0] and short["blocked"] and not long["blocked"]
        assert short["slabs"][25]==short["samples"][25]==False and long["slabs"][25]
        assert not first["slabs"][10] and long["slabs"][10] and long["samples"][10]
        # The door closes only on the affected deck. Undo recovers its original service.
        divert=search("eau potable")+probe(15)+edit(19,ground(ENTRY))+probe(23)
        direct,via=replay("ContourAccueil",divert+key(26,"contours")+click(32,1322,116),41)
        assert direct["leg"]==1 and via["leg"]==2
        assert via["samples"][5:7]==[False,True] and not via["slabs"][5]
        assert via["sync"]["building"]["isolated"]==[dict(shaft="lift.02",level="deck.14")]
        back=replay("AccueilRetabli",divert+operation(26,"history.undo")+probe(30))[-1]
        assert back["samples"]==direct["samples"] and back["leg"]==1
        # A new shaft pierces the restored original slab and becomes isolated if its support is cut.
        link=edit(3,dict(low,x=220),dict(car,x=220))+search("jardin")+probe(16)
        link+=edit(20,ground(HOLE))+probe(24)+edit(27,ground())+probe(31)
        link+=edit(34,dict(id="car",x=225))+probe(39)+key(43,"play")+probe(310,False)
        opened,lost,again,offset,arrived=replay("GaineEtContour",link)
        assert opened["leg"]==16 and lost["blocked"] and not lost["samples"][0]
        assert again["leg"]==16 and again["samples"][0] and not again["slabs"][0]
        assert offset["slabs"][0] and not offset["slabs"][4]
        assert arrived["arrived"] and arrived["level"]==10
        # Reposition the visitor if a hole is cut underfoot.
        under=[[209,0],[211,0],[211,3],[209,3]]
        safe,=replay("BordLibre",edit(3,ground(under))+probe(8))
        assert not safe["samples"][8] and safe["sync"]["relocated"] and safe["free"]
        # A concave cut survives save from the editor, reopening and synchronization.
        notch=[[216,-2],[224,-2],[224,2],[221,2],[221,0],[219,0],[219,2],[216,2]]
        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=search("cafe")+key(16,"visit")+edit(20,ground(notch,delta=10))+probe(26)
        save+=key(29,"visit")+probe(34)+[dict(frame=37,ctrl=True,key="save"),dict(frame=39,ctrl=False,key="save",down=False)]
        paused,resumed=replay("ContourSauve",save,110,sample)
        assert not paused["active"] and resumed["active"] and resumed["slabs"][10]
        assert not resumed["samples"][15] and not resumed["slabs"][15]
        doc=json.loads(sample.read_text("utf8"))
        assert doc["version"]==json.loads(project.read_text("utf8"))["version"]
        assert doc["walk_layout"]["building"]["edits"]["deck.14"]["contours"][-1]==notch
        opened,=replay("ContourRouvert",search("cafe")+probe(16)+key(19,"contours")+click(24,1322,116),33,use=sample)
        assert opened["left"]==resumed["left"] and opened["samples"]==resumed["samples"]
        assert opened["slabs"]==resumed["slabs"] and opened["destination"]==resumed["destination"]
        assert hashlib.sha256(sample.with_suffix(".walk").read_bytes()).hexdigest()==before[project.with_suffix(".walk").name]
    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=len(bad),project_unchanged=True,points=POINTS,networks=networks,results=records)
    (dest/"contours.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
