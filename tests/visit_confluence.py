# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the native walk controller and replay real ImGui controls in hidden Vulkan windows."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import tempfile


def key(frame, name, frames=2):
    return [dict(frame=frame, key=name), dict(frame=frame+frames, key=name, down=False)]


def click(frame, x, y):
    return [dict(frame=frame, mouse=[x,y]),dict(frame=frame+2,left=True),dict(frame=frame+4,left=False)]


def search(term, enter=True):
    return key(2,"destinations")+[dict(frame=7,text=term)]+(key(11,"enter") if enter else [])


def run(app, project, dest):
    dest.mkdir(exist_ok=True,parents=True)
    stats = {}
    files = [project, project.with_suffix(".walk"), *project.with_suffix(".assets").rglob("*")]
    def snapshot():
        return {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in files if p.is_file()}
    before = snapshot()
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        def launch(*args):
            subprocess.run([app,*args],timeout=180,check=True,
                           env={**os.environ,"LOCALAPPDATA":temp,"MESHSHADE_RECOVERY_DIR":str(tmp/"Recovery")},
                           creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        launch("--check-visit",project.with_suffix(".walk"),tmp/"network.json")
        graph = json.loads((tmp/"network.json").read_text("utf8"))
        assert [graph[k] for k in ("levels","regions","destinations","lifts","pairs","collision_tests")] == [21,50,231,16,330,231],graph
        print("Network",graph,flush=True)
        def replay(name, frames, events, size="1440x880"):
            playback, report = tmp/"events.json",tmp/"report.json"
            playback.write_text(json.dumps(events),"utf8")
            report.unlink(missing_ok=True)
            launch("--open",project,"--visit","--size",size,"--smoke",str(frames),"--smoke-input",playback,
                   "--smoke-report",report,"--capture",dest/(name+".png"))
            data=json.loads(report.read_text("utf8"))
            assert not (data["modified"] or data["frame_errors"] or data["error"]), (name,data["error"])
            state=data["visit"]
            if state is not None:
                assert state["free"] and abs(state["eye"]-state["altitude"]-1.68)<1e-5, state
                assert not state["status"], state
            stats[name]=state
            print(name,state and (state["target"],state["level"],state["rides"],state["walked"]),flush=True)
            return state
        cafe=replay("Guidage",20,search("cafe"))
        assert cafe["target"]=="Café du quai" and 85<cafe["left"]<105
        assert replay("Recherche",11,search("controle",False))["picker"]
        guided=search("vigie")+key(15,"play")
        manual=guided+key(136,"play")
        stop=replay("Accueil",142,manual)
        assert not stop["following"] and stop["nearby"]==stop["leg"]==1
        lower=replay("Galerie",248,manual+click(142,1360,148))
        assert lower["level"]==-40 and lower["rides"]==1 and lower["leg"]==13 and lower["target"]=="Vigie"
        ride=replay("Descente",197,guided)
        assert ride["riding"]==1 and -40<ride["altitude"]<0
        hand=replay("Reprise",57,guided+key(25,"right",20)+key(47,"turn",5))
        assert not hand["following"] and hand["walked"]>3 and hand["target"]=="Vigie"
        drag=[dict(frame=2,mouse=[720,450]),dict(frame=4,left=True),dict(frame=6,mouse=[820,480]),dict(frame=8,left=False)]
        free=replay("Marche",90,drag+key(11,"forward",60)+key(76,"hud"),"1050x650")
        assert not free["hud"] and free["yaw"]<-.5 and free["pitch"]<-.1 and 4<free["walked"]<5,free
        transit=replay("Transit",23,search("hangar transit",False)+click(11,949,285))
        assert transit["level"]==-54 and not transit["target"]
        assert replay("Retour",16,key(4,"visit")) is None
        reset=replay("Depart",34,key(4,"visit")+key(12,"visit")+key(16,"up",7)+key(26,"home"))
        assert reset["level"]==0 and reset["x"]==210 and reset["y"]==1.5
        vigie=replay("Vigie",1900,guided,"960x600")
        assert vigie["arrived"] and vigie["level"]==85.5 and vigie["rides"]==3 and vigie["walked"]>200, vigie
    assert before==snapshot(),"The editor changed the project, assets or visit data"
    result=dict(network=graph,controls=stats,unchanged=True,files=before)
    (dest/"controle.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    run(args.app.resolve(),args.project.resolve(),args.output.resolve())
