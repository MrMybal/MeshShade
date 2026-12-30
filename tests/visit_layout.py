# SPDX-License-Identifier: GPL-3.0-or-later
"""Native controls, incremental masks, inter-deck journeys and persistence on a private copy."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_sdk import Client, MeshShadeError
from visit_confluence import click, key, search
from visit_sync import operation


def change(frame, element, **params):
    return operation(frame,"walk.apply",changes=[dict(id=element,**params)])


def probe(frame,compare=True):
    points=[[211.83,11,0],[212.89,.70,0],[190,-9,-25],[327,-9,-25],
            [190,-9,-40],[0,0,85.5],[298.75,-12,0],[210,1.5,0]]
    return [dict(frame=frame,visit_probe=dict(compare=compare, points=points))]


def check(app, project, dest):
    dest.mkdir(parents=True,exist_ok=True)
    records={}
    def snapshot():
        return {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
                [project,project.with_suffix(".walk"),*project.with_suffix(".assets").rglob("*")] if p.is_file()}
    before=snapshot()
    with tempfile.TemporaryDirectory() as folder:
        root=Path(folder)
        sample=root/project.name
        shutil.copyfile(project,sample)
        shutil.copyfile(project.with_suffix(".walk"),sample.with_suffix(".walk"))
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"))
        env={**os.environ,"LOCALAPPDATA":folder,"MESHSHADE_RECOVERY_DIR":str(root/"Recovery")}
        counts={"interior":161,"furniture":2519,"sign":303,"lift":16}
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            info=client.invoke("scene.open",path=str(sample))
            for kind,n in counts.items():
                assert client.invoke("walk.inspect",kind=kind)["total"]==n
            lifts=client.invoke("walk.inspect",kind="lift")["items"]
            assert sum(len(v["stops"]) for v in lifts)==75
            for params in [dict(closed=[-19]),dict(closed=[-25,-25]),dict(sx=.26),dict(z=12)]:
                try:
                    client.invoke("walk.apply",expected_revision=info["revision"],
                                  changes=[dict(id="room.266",visible=False),dict(id="lift.02",**params)])
                except MeshShadeError:
                    state=client.invoke("walk.inspect",id="room.266")
                    assert state["revision"]==info["revision"] and state["items"][0].get("visible",True)
                else:
                    raise AssertionError(params)
        def run(name, events, frames=None, use=project):
            events=sorted(events,key=lambda e:e["frame"])
            entry=root/"actions.json"
            entry.write_text(json.dumps(events),"utf8")
            report=root/"result.json"
            report.unlink(missing_ok=True)
            count=frames or events[-1]["frame"]+5
            subprocess.run([app,"--open",use,"--visit","--smoke",str(count),"--smoke-input",entry,
                            "--smoke-report",report,"--capture",dest/(name+".png")],env=env,timeout=240,
                            creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0),check=True)
            raw=json.loads(report.read_text("utf8"))
            assert not raw["error"] and raw["frame_errors"]==0,(name,raw["error"])
            rows=raw["visit_checks"]
            assert len(rows)==sum("visit_probe" in event for event in events),name
            for row in rows:
                assert row["free"] and row["sync"]["anchors"]==218 and row["sync"]["placements"]==2999,row
                assert all(row.get(k,True) for k in ("identical_masks","same_access","same_transfer","same_length")),row
                if len(row["sync"]["changed"])>40:
                    row["sync"]["initial_count"]=len(row["sync"].pop("changed"))
            records[name]=rows
            print(name,[(s["frame"],s["leg"],s["blocked"],round(s["left"],2),s["sync"]["cells"],s["samples"]) for s in rows],flush=True)
            return rows

        furniture=search("cafe")+key(15,"layout")+probe(18,False)+click(20,1166,593)+probe(26)
        furniture+=click(28,720,461)+probe(34,False)+click(36,713,650)+probe(42,False)
        a,b,c,d=run("Mobilier",furniture)
        assert a["samples"][:2]==[False,True] and b["samples"][:2]==[True,False]
        assert b["left"]>a["left"] and b["sync"]["changed"]==["kit.comptoir.010"]
        assert d["selected_item"]=="kit.comptoir.010" and b["sync"]["rerouted"]
        box=change(18,"kit.banc.045",x=214,y=0,yaw=90,sx=1.5,sy=1.25)
        box+=probe(23)+change(26,"kit.banc.045",visible=False)+probe(29)
        box+=operation(32,"history.undo")+probe(36)+change(39,"kit.banc.045",reset=True)+probe(43)
        rotated,hidden,back,original=run("Banc",search("cafe")+box)
        assert rotated["left"]==back["left"] and hidden["left"]==original["left"]==a["left"]
        market=change(18,"room.266",x=260)+probe(22)+change(25,"room.266",visible=False)+probe(29)
        market+=operation(32,"history.undo")+probe(35)+operation(38,"history.undo")+probe(41)
        market+=key(45,"layout")+click(50,720,461)+probe(57,False)
        moved,removed,restored,initial,picked=run("Interieur",search("cafe")+market)
        assert moved["destination"]==restored["destination"]==[299.75,-12,0] and removed["blocked"]
        assert initial["destination"]==[298.75,-12,0] and initial["left"]==a["left"]
        assert picked["selected_item"]=="room.265"
        # Real controls. Select Accueil, close only -25 m. Forum takes over.
        divert=search("eau potable")+key(15,"layout")+click(19,1248,115)+probe(25,False)
        divert+=click(27,1238,618)+probe(34)
        direct,via=run("CorrespondanceForum",divert)
        assert direct["leg"]==1 and via["leg"]==2 and via["selected_item"]=="lift.02"
        assert direct["samples"][2:4]==[True,True] and via["samples"][2:4]==[False,True]
        assert via["sync"]["levels"]==[-25] and via["sync"]["rerouted"]
        end=run("ArriveeForum",divert+key(38,"layout")+key(44,"play")+[dict(frame=48,shift=True)]+probe(800,False))[-1]
        assert end["arrived"] and end["level"]==-25 and end["rides"]==1
        future=change(18,"lift.13",closed=[85.5])+probe(22)+operation(26,"history.undo")+probe(29)
        future+=change(32,"lift.02",enabled=False)+probe(36)+change(40,"lift.02",reset=True)+probe(44)
        rows=run("Arrets",search("vigie")+future)
        assert [r["blocked"] for r in rows]==[True,False,True,False]
        assert not rows[0]["samples"][5] and rows[1]["samples"][5]
        assert not rows[2]["samples"][4] and rows[3]["samples"][4]
        lift=change(19,"lift.02",x=190.75,sx=.95,sy=1.05,yaw=5)+probe(22)
        lift+=change(26,"lift.02",speed=1.5)+probe(29)+change(32,"lift.06",closed=[-54])+probe(35)
        rows=run("Cabine",search("hangar transit")+probe(16,False)+lift)
        assert rows[0]["left"]!=rows[1]["left"] and rows[1]["sync"]["rerouted"]
        assert rows[2]["sync"]["tiles_tested"]==0 and not rows[3]["sync"]["rerouted"]
        during=search("vigie")+key(15,"play")+probe(175,False)+change(181,"lift.02",closed=[-40])+probe(184)
        during+=operation(189,"history.undo")+probe(194,False)
        ride,stop,restart=run("EnCabine",during)
        assert ride["riding"]==1 and stop["blocked"] and stop["altitude"]==0
        assert restart["following"] and not restart["blocked"]
        # Single transaction from the editor with the walk suspended. Reopen using the original library.
        save=search("eau potable")+key(15,"visit")+operation(19,"walk.apply",changes=[
            dict(id="lift.02",closed=[-25]),dict(id="room.271",x=198.25),
            dict(id="kit.comptoir.010",x=215,y=1),dict(id="sign.0",visible=False)])
        save+=probe(23)+key(26,"visit")+probe(30)+[dict(frame=34,ctrl=True,key="save"),dict(frame=36,ctrl=False,key="save",down=False)]
        paused,resumed=run("Enregistrer",save,110,sample)
        assert not paused["active"] and resumed["active"] and paused["leg"]==resumed["leg"]==2
        assert resumed["destination"]==[198.25,-46,-25] and resumed["sync"]["overrides"]==4
        layout=json.loads(sample.read_text("utf8"))["walk_layout"]
        assert set(layout["changes"]) | set(layout.get("building",{}).get("edits",{})) == {
            "lift.02","room.271","kit.comptoir.010","sign.0"}
        again,=run("ProjetRouvert",search("eau potable")+probe(19),use=sample)
        assert again["destination"]==resumed["destination"] and again["leg"]==2 and again["samples"]==resumed["samples"]
        assert hashlib.sha256(sample.with_suffix(".walk").read_bytes()).hexdigest()==before[project.with_suffix(".walk").name]
    assert snapshot()==before
    info=dict(catalogue=counts,stops=75,anchors=218,scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              project_unchanged=True,results=records)
    (dest/"amenagement.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],"scenarios,",info["checks"],"probes,",info["comparisons"],"full comparisons")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
