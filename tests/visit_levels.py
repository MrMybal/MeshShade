# SPDX-License-Identifier: GPL-3.0-or-later
"""Check real deck openings, service changes and navigation on a copy of the native project."""
from pathlib import Path
from contextlib import contextmanager
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_sdk import Client, MeshShadeError
from visit_confluence import click, key, search
from visit_sync import operation

POINTS=[[220,0,0],[220,0,10],[220,0,15],[225,0,10],[225,0,15],
        [217,0,10],[217,0,15],[220,0,6],[225,0,0],[220,0,16],[216,0,10],[190,-9,0]]
LOW=dict(id="level.1",type="level",z=10,x=220,y=0,width=26,depth=16,name="Terrasse 1")
HIGH=dict(LOW,id="upper.1",name="Belvédère 1",z=15)
CAR=dict(id="shaft.1",type="shaft",x=220,y=0,levels=["deck.14","level.1","upper.1"],name="Panorama 1")
EXAMPLE=[LOW,HIGH,CAR]


def edit(t,*args):
    return operation(t,"walk.build",changes=args)


def probe(t,full=True):
    return [dict(frame=t,visit_probe=dict(compare=full,points=POINTS,slabs=POINTS))]


@contextmanager
def visit_fixture(app,project,dest):
    dest.mkdir(exist_ok=True,parents=True)
    records,networks={},{}
    def snapshot():
        return {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
                [project,project.with_suffix(".walk"),*project.with_suffix(".assets").rglob("*")] if p.is_file()}
    before=snapshot()
    with tempfile.TemporaryDirectory() as temp:
        root=Path(temp)
        sample=root/project.name
        shutil.copyfile(project,sample)
        shutil.copyfile(project.with_suffix(".walk"),sample.with_suffix(".walk"))
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"))
        env={**os.environ,"LOCALAPPDATA":temp,"MESHSHADE_RECOVERY_DIR":str(root/"Recovery")}
        def launch(*args):
            subprocess.run([app,*args],env=env,timeout=240,check=True,
                           creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        def replay(name,events,frames=None,use=project):
            entry=root/"actions.json"
            events=sorted(events,key=lambda action:action["frame"])
            entry.write_text(json.dumps(events),"utf8")
            report=root/"result.json"
            report.unlink(missing_ok=True)
            launch("--open",use,"--visit","--smoke",str(frames or events[-1]["frame"]+5),
                   "--smoke-input",entry,"--smoke-report",report,"--capture",dest/(name+".png"))
            data=json.loads(report.read_text("utf8"))
            assert not (data["error"] or data["frame_errors"]), (name,data["error"])
            rows=data["visit_checks"]
            assert len(rows)==sum("visit_probe" in event for event in events)
            for row in rows:
                assert row["free"] and not row["edit_error"],row
                assert all(row.get(k,True) for k in ("identical_masks","same_structure","same_access","same_transfer","same_length")),row
                if len(row["sync"]["changed"])>40:
                    row["sync"]["initial_count"]=len(row["sync"].pop("changed"))
            records[name]=rows
            print(name,[(v["frame"],v["target"],v["level"],v["blocked"],v["leg"],round(v["left"],2)) for v in rows],flush=True)
            return rows

        def network(name,changes,expected,tool="walk.build"):
            with Client(app.parent/"bin/meshshade-cli.exe") as c:
                scene=c.invoke("scene.open",path=str(project))
                c.invoke(tool,changes=changes,expected_revision=scene["revision"])
                c.invoke("scene.save",path=str(sample))
            r=root/"network.json"
            r.unlink(missing_ok=True)
            launch("--check-visit",sample.with_suffix(".walk"),r)
            net=json.loads(r.read_text("utf8"))
            assert [net[k] for k in ("levels","lifts","destinations","pairs")]==expected,net
            assert net["destinations"]==net["collision_tests"]
            print(name,net,flush=True)
            networks[name]=net

        yield sample,replay,network,records,networks,before
    assert snapshot()==before


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):

        with Client(app.parent/"bin/meshshade-cli.exe") as c:
            c.invoke("scene.open",path=str(sample))
            model=c.invoke("walk.structure")
            assert len(model["items"])==37 and model["source"]==model["items"]
            invalid=[
                [dict(LOW,z=6)], [dict(LOW,z=8)], [LOW,dict(CAR,levels=["deck.14","level.1","level.1"])],
                [LOW,HIGH,dict(CAR,x=243)], [LOW,HIGH,CAR,dict(CAR,id="clone",x=221)],
                [LOW,HIGH,CAR,dict(id=HIGH["id"],remove=True)],
                [dict(id="deck.14",remove=True)],[dict(CAR,levels=["deck.14"])],
                [dict(id="deck.20",z=86)],[dict(LOW,x=1000)]]
            for bad in invalid:
                try:
                    c.invoke("walk.build",expected_revision=model["revision"],changes=bad)
                except MeshShadeError:
                    assert c.invoke("walk.structure")==model
                else:
                    raise AssertionError(bad)
            c.invoke("walk.build",expected_revision=model["revision"],changes=EXAMPLE)
            try:
                c.invoke("walk.build",expected_revision=model["revision"],changes=[dict(id="shaft.1",x=225)])
            except MeshShadeError as exc:
                assert exc.code=="SceneChanged"
            else:
                raise AssertionError("Stale revision accepted")
            c.invoke("history.undo")
            assert c.invoke("walk.structure")["items"]==model["items"]
            c.invoke("history.redo")
            assert len(c.invoke("walk.structure")["items"])==40
        network("DeuxNiveaux",EXAMPLE,[23,17,233,336])
        network("VigieRehaussee",EXAMPLE+[dict(id="deck.21",z=87.33)],[23,17,233,336])
        network("AccueilDeplace",[dict(id="lift.02",x=190.75,width=5.8,depth=6.4,yaw=5)],[21,16,231,330])
        network("AccueilProlonge",[dict(LOW,x=190,y=-9),dict(id="lift.02",levels=[
                "deck.03","deck.04","deck.09","deck.11","deck.14","level.1"])],[22,16,232,340])

        # Selection, removal of an intermediate stop and restoration using the actual F6 buttons.
        pair=probe(1,False)+key(2,"levels")+click(7,1290,146)+probe(14)
        baseline,ready=replay("Niveaux",pair)
        assert ready["levels_open"] and ready["structure_key"]=="shaft.1"
        assert baseline["slabs"][0] and not ready["slabs"][0]
        assert ready["slabs"][1:5]==[False,False,True,True] and all(ready["samples"][:5])
        assert ready["sync"]["building"]["clipped_parts"]>0
        cut=pair+click(17,1303,510)+probe(23)
        stop=replay("TremieProtegee",cut)[-1]
        assert not stop["samples"][1] and not stop["slabs"][1] and stop["sync"]["levels"]==[10]
        again=replay("DesserteRetablie",cut+click(25,1276,504)+probe(31))[-1]
        assert again["samples"]==ready["samples"]
        # Guide towards the unserved landing, then restore service while the target remains selected.
        walk=cut+key(26,"levels")+[dict(e,frame=e["frame"]+30) for e in search("terrasse 1")]+probe(46)
        walk+=edit(50,CAR)+probe(54)+key(58,"play")+probe(250,False)
        blocked,on,finish=replay("ArriveeTerrasse",walk)[-3:]
        assert blocked["blocked"] and on["leg"]==16 and finish["arrived"] and finish["level"]==10
        assert finish["rides"]==1 and finish["target"]=="Terrasse 1"
        move=edit(3,*EXAMPLE)+search("belvedere 1")+probe(15)
        move+=edit(19,dict(id="shaft.1",x=225))+probe(23)
        move+=edit(27,dict(id="upper.1",z=16))+probe(30)
        move+=edit(33,dict(id="shaft.1",remove=True))+probe(37)
        move+=operation(40,"history.undo")+probe(44)+key(49,"play")+probe(310,False)
        original,moved,raised,gone,restored,arrived=replay("Belvedere",move)
        assert original["left"]<moved["left"] and moved["slabs"][:5]==[True,True,True,False,False]
        assert moved["slabs"][8]==False and moved["samples"][7]
        assert raised["destination"][2]==16 and not raised["samples"][4] and raised["slabs"][9]
        assert gone["blocked"] and gone["slabs"][3] and gone["slabs"][8]
        assert restored["leg"]==16 and restored["slabs"]==raised["slabs"]
        assert arrived["level"]==16 and arrived["arrived"]

        # Adjust the new floor under the visitor and keep the selected destination linked.
        adjusted=replay("DalleRehaussee",walk+edit(255,dict(id="level.1",z=11))+probe(260))[-1]
        assert adjusted["level"]==11 and adjusted["destination"][2]==11
        # Inspect both slab faces and the separate platform of a car starting above ground.
        def cross_section(frame):
            return [dict(frame=frame,visit_probe=dict(compare=True,points=[[225,0,10]],
                slabs=[[225,0,10],[225,0,9.1],[225,0,15]],platforms=[[225,0,10],[225,0,20]]))]
        thick=edit(3,dict(LOW,thickness=.9),HIGH,CAR)+cross_section(9)
        thick+=edit(12,dict(CAR,id="car.2",name="Navette",x=225,levels=["level.1","upper.1"]))+cross_section(17)
        thick+=edit(21,dict(id="car.2",remove=True))+cross_section(26)
        solid,opening,plug=replay("DalleEpaisse",thick)
        assert solid["slabs"]==plug["slabs"]==[True,True,True]
        assert opening["slabs"]==[False,False,False] and opening["platforms"]==[True,False]
        # Losing a landing must not create an island of floating walkable cells.
        isolated=edit(3,dict(LOW,x=500,y=490),dict(CAR,x=500,y=490,levels=["deck.14","level.1"]))
        lonely,=replay("PalierIsole",isolated+search("terrasse 1")+probe(16))
        assert lonely["blocked"] and lonely["sync"]["building"]["isolated"]==[dict(shaft="shaft.1",level="deck.14")]
        # A closed stop remains closed when its source deck changes height.
        closed=search("vigie")+edit(15,dict(id="lift.13",closed=["deck.21"]))+probe(19)
        closed+=edit(23,dict(id="deck.21",z=87.33))+probe(26)
        closed+=edit(29,dict(id="lift.13",closed=[]))+probe(33)
        off,up,opened=replay("VigieDecimale",closed)
        assert off["blocked"] and up["blocked"] and not opened["blocked"]
        assert opened["destination"][2]==up["destination"][2]==87.33
        # Undo a deletion of all new elements, including the current target.
        remove=edit(3,*EXAMPLE)+search("terrasse 1")+probe(17)
        remove+=edit(20,*[dict(id=v["id"],remove=True) for v in EXAMPLE])+probe(24)
        remove+=operation(27,"history.undo")+probe(32)
        start,deleted,undo=replay("SuppressionGroupee",remove)
        assert deleted["target"]=="" and deleted["slabs"]==baseline["slabs"]
        assert start["slabs"]==undo["slabs"] and start["samples"]==undo["samples"]
        # Apply an edit from the editor, save natively and reopen with the unmodified walk library.
        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=edit(3,*EXAMPLE)+search("terrasse 1")+probe(16)+key(19,"visit")
        save+=edit(24,dict(id="level.1",z=11,width=28),dict(id="shaft.1",yaw=25,width=4.5,depth=3.5,x=222))+probe(27)
        save+=key(30,"visit")+probe(34)+[dict(frame=38,ctrl=True,key="save"),dict(frame=40,ctrl=False,key="save",down=False)]
        _,paused,active=replay("SauvegardeNiveaux",save,112,use=sample)
        assert not paused["active"] and active["active"] and active["destination"][2]==11
        again,=replay("NiveauxRouverts",search("terrasse 1")+probe(18),use=sample)
        assert again["destination"]==active["destination"] and again["leg"]==16
        assert again["samples"]==active["samples"] and again["slabs"]==active["slabs"]
        assert hashlib.sha256(sample.with_suffix(".walk").read_bytes()).hexdigest()==before[project.with_suffix(".walk").name]
    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=len(invalid)+1,project_unchanged=True,points=POINTS,networks=networks,results=records)
    (dest/"niveaux.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
