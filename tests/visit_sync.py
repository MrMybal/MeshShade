# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify synchronization against a fresh reconstruction, using the shipped application."""
import argparse
from pathlib import Path
import tempfile
import json
import os
import subprocess
import shutil
import hashlib

from visit_confluence import click, key, search


def change(frame, *changes):
    return operation(frame, "plan.apply", changes=list(changes))


def operation(frame, tool, **args):
    return [dict(frame=frame, visit_edit=dict(tool=tool, args=args))]


def probe(frame, compare=True):
    points=[[265,-18.68,-54],[275,-18.68,-54],[265,-18.33,-54],[265,-30,-54],
            [265,-27,-54],[265,-42,-54],[407,-28.68,-57],[210,1.5,0]]
    return [dict(frame=frame,visit_probe=dict(compare=compare, points=points))]


def verify(app, project, dest):
    dest.mkdir(parents=True,exist_ok=True)
    records={}
    files=[project,project.with_suffix('.walk'),*project.with_suffix('.assets').rglob('*')]
    def hashes():
        return {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in files if p.is_file()}
    before=hashes()
    with tempfile.TemporaryDirectory() as folder:
        root=Path(folder)
        env={**os.environ,"LOCALAPPDATA":folder,"MESHSHADE_RECOVERY_DIR":str(root/"Recovery")}
        # Preserve the relative .assets path inside the binary project.
        sample=root/project.name
        shutil.copyfile(project,sample)
        shutil.copyfile(project.with_suffix(".walk"),sample.with_suffix(".walk"))
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"))
        def run(name, events, frames=None, use=project):
            events=sorted(events,key=lambda e:e["frame"])
            entry=root/"actions.json"
            entry.write_text(json.dumps(events),"utf8")
            report=root/"result.json"
            report.unlink(missing_ok=True)
            count=frames or events[-1]["frame"]+5
            subprocess.run([app,"--open",use,"--visit","--smoke",str(count),"--smoke-input",entry,
                            "--smoke-report",report,"--capture",dest/(name+".png")],env=env,timeout=180,
                            creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0),check=True)
            raw=json.loads(report.read_text("utf8"))
            assert not raw["error"] and raw["frame_errors"]==0,(name,raw["error"])
            rows=raw["visit_checks"]
            assert len(rows)==sum("visit_probe" in event for event in events),name
            for row in rows:
                assert row["free"] and row.get("identical_masks",True) and row.get("same_access",True),row
                sync=row["sync"]
                if len(sync["changed"])>40:
                    sync["initial_count"]=len(sync.pop("changed"))
            records[name]=rows
            print(name,[(s["frame"],s["blocked"],round(s["left"],2),s["sync"]["cells"],s["sync"]["rerouted"]) for s in rows],flush=True)
            return rows

        # Inspect the transit door from the sorting area, looking towards the hangar.
        gate=search("tri transit",False)+click(11,949,285)
        gate+=[dict(e, frame=e["frame"]+19) for e in search("hangar transit")]
        gate+=key(36,"doors")
        initial,=run("Ouverture",gate+probe(40,False))
        assert initial["samples"][:3]==[True,False,True] and initial["left"]==54
        assert initial["sync"]["initial_count"]==191 and not initial["blocked"]
        close=gate+click(43,1149,222)
        closed,=run("Fermeture",close+probe(51))
        assert closed["blocked"] and not closed["samples"][2] and closed["sync"]["changed"]==["escale.murT.shutter"]
        assert closed["target"]==initial["target"] and closed["sync"]["rerouted"]
        # The same buttons edit the undo history of the actual open document.
        history=close+click(52,1135,269)+probe(60)+click(62,1314,269)+probe(70)
        rows=run("Historique",history+click(72,1135,269)+probe(80))
        assert [r["blocked"] for r in rows]==[False,True,False]
        assert rows[-1]["samples"]==initial["samples"]

        shift=change(43,dict(id="escale.porteT",center_from_start=54,width=6))
        shifted,=run("Deplacement",gate+shift+probe(48)+key(50,"doors"))
        assert shifted["samples"][:3]==[False,True,False] and shifted["left"]>54
        assert shifted["sync"]["rerouted"] and len(shifted["sync"]["changed"])==3
        # F9 leaves the walk. While editing, update the inactive walk, then return to the same viewpoint.
        paused=gate+key(42,"visit")+change(47,dict(id="escale.porteT",open=False))+probe(51)
        paused+=key(56,"visit")+probe(61)+operation(65,"history.undo")+probe(69)
        a,b,c=run("Editeur",paused)
        assert not a["active"] and b["active"] and b["blocked"] and c["left"]==54
        assert (b["x"],b["y"],b["level"])==(265,-42,-54)
        unrelated=change(43,dict(id="chantiers.porteL",open=False))+probe(46)
        unrelated+=change(49,dict(id="residence.routeT",seconds=85))+probe(51)
        unrelated+=change(54,dict(id="core",width=66))+probe(57)
        rows=run("Independance",gate+unrelated)
        assert all(not r["sync"]["rerouted"] and r["left"]==54 for r in rows)
        assert rows[1]["sync"]["tiles_tested"]==0 and rows[2]["sync"]["cells"]>0
        variants=change(43,dict(id="chantiers.porteL",width=6))+probe(47)
        variants+=change(50,dict(id="porteL",width=8))+probe(54)
        variants+=change(56,dict(id="chantiers.porteL",reset="width"))+probe(60)
        rows=run("Heritage",gate+variants)
        assert [len(r["sync"]["changed"]) for r in rows]==[3,6,3]
        assert not any(name.startswith("chantiers.") for name in rows[1]["sync"]["changed"])

        next_id=max(o["id"] for o in json.loads(project.read_text("utf8"))["objects"])+1
        box=operation(42,"mesh.add",type="box",name="Obstacle mobile",position=[265,-30,-53],dimensions=[3,1,2])
        box+=probe(44)+operation(47,"object.transform",id=next_id,position=[265,-27,-53])+probe(50)
        box+=operation(52,"mesh.array",id=next_id,count=2,step=[0,-3,0])+probe(56)
        box+=operation(58,"object.visibility",id=next_id,visible=False)+probe(61)
        box+=operation(63,"history.undo")+probe(66)+operation(68,"object.remove",id=next_id)+probe(71)
        rows=run("Obstacle",gate+box)
        assert [r["samples"][3:5] for r in rows]==[[False,True],[True,False],[False,False],[True,True],[False,False],[True,True]]
        assert rows[0]["left"]>54 and rows[-1]["left"]==54
        overlap=operation(43,"mesh.add",type="box",dimensions=[2,2,2],position=[265,-42,-53])+probe(47)
        pos,=run("Position",gate+overlap)
        assert pos["sync"]["relocated"] and not pos["samples"][5]
        future=search("hangar transit")+probe(17,False)+change(21,dict(id="escale.porteT",open=False))+probe(24)
        future+=change(26,dict(id="escale.porteT",open=True))+probe(29)
        rows=run("Correspondance",future)
        assert [r["blocked"] for r in rows]==[False,True,False] and rows[0]["leg"]==rows[-1]["leg"]==1
        # Save only to a private copy and load it with the unchanged scenery.
        save=close+[dict(frame=54,ctrl=True,key="save"),dict(frame=56,ctrl=False,key="save",down=False)]
        run("Sauvegarde",save,110,sample)
        assert sample.read_bytes()!=project.read_bytes(),"Save did not complete"
        reopened,=run("Reouverture",gate+probe(40),use=sample)
        assert reopened["blocked"] and not reopened["samples"][2]
        assert before[project.with_suffix(".walk").name]==hashlib.sha256(sample.with_suffix(".walk").read_bytes()).hexdigest()
    assert hashes()==before
    info=dict(scenarios=len(records),checks=sum(len(v) for v in records.values()),
              full_comparisons=sum("identical_masks" in r for v in records.values() for r in v),
              project_unchanged=True,results=records)
    (dest/"synchronisation.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],"scenarios,",info["checks"],"probes,",info["full_comparisons"],"full comparisons")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    verify(args.app.resolve(),args.project.resolve(),args.output.resolve())
