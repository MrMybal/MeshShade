# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise edits, real mesh faces, pedestrian contacts and routing in the native visit."""
import argparse
from copy import deepcopy
import json
from pathlib import Path
import shutil
from visit_levels import Client, MeshShadeError, visit_fixture, edit, operation, click, key, search

DOOR=dict(at=.5,width=2.4,sill=0,height=2.7,open=True)
CLOSED=dict(DOOR,open=False)
WALL=dict(id="sas",kind="wall",level="deck.14",a=[220,-6],b=[220,6],openings=[DOOR])
MARKET=dict(id="panel.0439",openings=[dict(DOOR,at=.8)])
POINTS=[[220,0,0],[220,2,0],[220,4,0],[220,5,0],[220,-4,0],[219,0,0],[221,0,0],
        [232.5,-11,0],[231.5,-11,0],[233.5,-11,0],[232.5,-14,0],[545,0,0],[535,0,0],
        [220,0,10],[220,3,10],[220,0,-.4],[220,1,0],[220,-3,0],[220,3,0],
        *[[230.5+i*.25,-11,0] for i in range(17)]]
FACES=[[220.125,0,1.35],[220.125,0,3.2],[220.125,4,1.5],[220.08,0,1.35],
       [232.22,-11,1.35],[232.22,-14,1.35],[232.22,-11,3.4],[232.78,-11,1.35],
       [220.125,0,.7],[220.125,0,11.35],[220.125,3,11.35],[220.125,0,13.2]]


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,slabs=POINTS,walls=FACES))]


def wall(t,*changes):
    return operation(t,"walk.wall",changes=changes)


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            env=client.invoke("walk.envelope")
            assert len(env["items"])==2313 and len(client.invoke("walk.envelope",kind="hull")["items"])==627
            assert env["items"]["hull.0428"]["parts"]==[630,631,632]
            ground=client.invoke("walk.structure")["items"]["deck.14"]["contours"]
            forward=deepcopy(ground)
            for i in [4,5]:
                forward[0][i][0]+=10
            invalid=[dict(WALL,b=WALL["a"]),dict(WALL,level="absent"),dict(WALL,thickness=.01),
                     dict(WALL,openings=[DOOR,DOOR]),dict(WALL,openings=[dict(DOOR,at=.01)]),
                     dict(WALL,openings=[dict(DOOR,sill=2)]),dict(WALL,a=[1001,0]),
                     dict(id="panel.0439",remove=True),dict(id="hull.0428",sx=0),
                     dict(id="hull.0428",openings=[dict(DOOR,at=0)])]
            for bad in invalid:
                try:
                    client.invoke("walk.wall",changes=[MARKET,bad],expected_revision=env["revision"])
                except MeshShadeError:
                    assert client.invoke("walk.envelope")==env
                else:
                    raise AssertionError(bad)
            client.invoke("walk.wall",changes=[WALL],expected_revision=env["revision"])
            try:
                client.invoke("walk.wall",changes=[MARKET],expected_revision=env["revision"])
            except MeshShadeError:
                assert client.invoke("walk.envelope",id="panel.0439")["items"]["panel.0439"]["openings"]==[]
            else:
                raise AssertionError("stale revision")
        network("Marche",[MARKET],[21,16,231,330],"walk.wall")
        network("Sas",[WALL],[21,16,231,330],"walk.wall")

        ui=search("cafe")+probe(14)+key(16,"walls")+click(21,1115,218)+probe(28)
        start,opened=replay("Parois",ui)
        assert opened["walls_open"] and opened["wall_selected"]=="wall.1"
        assert opened["samples"][:3]==[True,False,False] and opened["walls"][:3]==[False,True,True]
        assert start["samples"][:3]==[True]*3 and not any(start["walls"][:3])
        toggle=ui+click(30,1052,515)+probe(37)+click(39,1100,562)+probe(46)
        toggle+=click(48,1212,562)+probe(55)+click(57,1052,515)+probe(64)+key(66,"walls")
        closed,undo,redo,again=replay("PorteOuverte",toggle,76)[-4:]
        assert closed["walls"][3] and not closed["samples"][0] and closed["left"]>opened["left"]
        assert closed["sync"]["rerouted"] and closed["sync"]["levels"]==[0]
        assert undo["samples"]==again["samples"]==opened["samples"] and again["left"]==opened["left"]
        assert redo["left"]==closed["left"] and redo["walls"]==closed["walls"]
        drag=ui+[dict(frame=31,mouse=[513,304]),dict(frame=33,left=True),
                 dict(frame=36,mouse=[610,304]),dict(frame=39,left=False)]+probe(43)
        moved=replay("Poignee",drag)[-1]["sync"]["building"]["walls"]["wall.1"]
        assert moved["b"]==[224,6] and moved["openings"][0]["center"]==[222,0,0]
        assert moved["openings"][0]["width"]==2.4

        actions=probe(2)+wall(4,MARKET)+probe(8)
        actions+=wall(10,dict(MARKET,openings=[dict(CLOSED,at=.8)]))+probe(14)
        actions+=wall(16,dict(id="panel.0439",visible=False))+probe(19)
        actions+=wall(22,dict(id="panel.0439",reset=True))+probe(26)
        original,through,shut,removed,restored=replay("ParoiMarche",actions)
        assert original["walls"][4:8]==[True]*4 and not original["samples"][7]
        assert through["walls"][4:8]==[False,True,True,False] and all(through["samples"][19:])
        assert not shut["samples"][7] and removed["samples"][10] and not any(removed["walls"][4:8])
        assert original["samples"]==restored["samples"] and original["walls"]==restored["walls"]

        bench=dict(id="kit.banc.045",x=220,y=0,yaw=90,sx=1.5,sy=1.25)
        scenario=wall(3,WALL)+probe(7)+operation(9,"walk.apply",changes=[bench])+probe(12)
        scenario+=operation(14,"walk.apply",changes=[dict(id=bench["id"],reset=True)])+probe(17)
        scenario+=wall(19,dict(WALL,openings=[dict(DOOR,sill=1,height=1.5)]))+probe(22)
        scenario+=wall(24,dict(WALL,openings=[dict(DOOR,at=.25),dict(DOOR,at=.75)]))+probe(28)
        passage,furniture,free,window,double=replay("DeuxBaies",scenario)
        assert passage["samples"][0] and not furniture["samples"][0] and free["samples"]==passage["samples"]
        assert not window["samples"][0] and window["walls"][8] and not window["walls"][0]
        assert not double["samples"][0] and all(double["samples"][17:19])

        # Full cross-section. A closed gate requires a lift detour, then restores direct walking.
        cross=dict(WALL,kind="facade",a=[220,-31],b=[220,31])
        path=search("cafe")+wall(15,cross)+probe(18)+wall(20,dict(id="sas",openings=[CLOSED]))+probe(24)
        path+=wall(26,dict(id="sas",openings=[DOOR]))+probe(30)
        direct,via,back=replay("Facade",path)
        assert direct["leg"]==back["leg"]==-1 and via["leg"]>=0 and not via["blocked"]
        assert direct["left"]==back["left"] and via["sync"]["rerouted"]
        # A hole removes the corresponding span of a wall. It is restored on undo.
        courtyard=[[217,-2],[223,-2],[223,2],[217,2]]
        cut=wall(3,dict(WALL,openings=[]))+probe(6)
        cut+=edit(8,dict(id="deck.14",contours=ground+[courtyard]))+probe(12)+operation(14,"history.undo")+probe(18)
        full,hole,whole=replay("Cour",cut)
        assert full["walls"][0] and not hole["walls"][0] and hole["walls"][2] and not hole["slabs"][0]
        assert hole["sync"]["building"]["walls"]["sas"]["length"]==8 and whole["walls"]==full["walls"]
        top=dict(id="new",type="level",z=10,x=220,y=0,width=26,depth=16,name="Terrasse")
        deck=edit(3,top)+wall(6,dict(WALL,level="new"))+probe(9)
        deck+=wall(12,dict(id="sas",openings=[CLOSED]))+probe(15)+edit(17,dict(id="new",remove=True))+probe(20)
        upstairs,locked,gone=replay("Terrasse",deck)
        assert upstairs["samples"][13:15]==[True,False] and upstairs["walls"][9:]==[False,True,True]
        assert not locked["samples"][13] and locked["samples"][0] and locked["sync"]["levels"]==[10]
        assert gone["sync"]["building"]["wall_edits"]==0 and not gone["slabs"][13]

        # Original prow. All three meshes move together on an explicit translation.
        deck=edit(8,dict(id="deck.14",contours=forward))
        bow=wall(3,dict(id="panel.1545",openings=[DOOR]))+probe(6)+deck+probe(12)
        module=env["items"]["hull.0428"]
        bow+=wall(14,dict(id="hull.0428",follow=False,x=module["x"]+5))+probe(18)
        bow+=wall(20,dict(id="hull.0428",visible=False))+probe(24)+operation(26,"history.undo")+probe(30)
        old,new,shift,hidden,restore=replay("Coque",bow+key(32,"walls")+click(38,1313,80)+click(44,1100,183),54)
        def panel(row):
            return row["sync"]["building"]["walls"]["panel.1545"]
        assert panel(old)["b"]==[540,-28] and panel(new)["b"]==[550,-28]
        assert panel(old)["openings"][0]["center"]==[522,-28,0] and panel(new)["openings"][0]["center"]==[527,-28,0]
        assert not old["samples"][11] and new["samples"][11] and new["slabs"][11]
        assert new["sync"]["building"]["modules"]["630"]["now"][0]>module["x"]+4
        for part in ["630","631","632"]:
            obj=shift["sync"]["building"]["modules"][part]
            assert abs(obj["now"][0]-obj["center"][0]-5)<.001
            assert not hidden["sync"]["building"]["modules"][part]["visible"]
            assert restore["sync"]["building"]["modules"][part]==obj
        # F8 hull selection and reversible visibility change from the native controls.
        tab=key(3,"walls")+click(9,1322,81)+probe(16)+click(18,1052,215)+probe(25)
        selected,mask=replay("Modules",tab)
        assert selected["hull_tab"] and mask["wall_selected"].startswith("hull.")
        assert mask["sync"]["building"]["wall_edits"]==1

        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=search("cafe")+wall(16,MARKET,WALL,dict(id="hull.0428",yaw=5,sy=1.02))+probe(20)
        save+=[dict(frame=23,ctrl=True,key="save"),dict(frame=25,ctrl=False,key="save",down=False)]
        written,=replay("SauvegardeParois",save,95,sample)
        doc=json.loads(sample.read_text("utf8"))
        assert doc["version"]==json.loads(project.read_text("utf8"))["version"]
        assert len(doc["walk_layout"]["building"]["envelope"]["edits"])==3
        loaded,=replay("ReouvertureParois",search("cafe")+probe(16),use=sample)
        for k in ["samples","walls","slabs","left","destination"]:
            assert loaded[k]==written[k]
        assert loaded["sync"]["building"]==written["sync"]["building"]
    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=len(invalid)+1,project_unchanged=True,points=POINTS,faces=FACES,
              networks=networks,results=records)
    (dest/"parois.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
