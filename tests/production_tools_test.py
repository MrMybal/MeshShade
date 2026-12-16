# SPDX-License-Identifier: GPL-3.0-or-later
"""Production tools. Small in-memory geometry, no model installation or network."""
import json
from pathlib import Path
import subprocess
import sys
import os
import tempfile
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
import reconstruction as jobs
import reconstruction_scheduler as scheduler
from meshshade_sdk import Client,MeshShadeError


def reject(fn,*args,**kw):
    try:
        fn(*args,**kw)
    except (ValueError,MemoryError,MeshShadeError,RuntimeError):
        return
    raise AssertionError("Expected refusal")


def resources():
    def host(name,total,free):
        return dict(installed=True,hardware=dict(ram_mb=32000,available_mb=16000,disk_mb=4096,
            gpus=[dict(name=name,total_mb=total,free_mb=free,index=0,uuid="GPU-abc123")]))
    hosts=dict(local=host("T4",15360,10500),render=host("L4",23034,18500))
    args=dict(resolution=1024,schedule=dict(policy="auto",allow_reduce=True))
    route=scheduler.candidates("trellis",args,hosts)
    assert route["selected"]["host"]=="render"
    assert route["choices"][-1]["resolution"]==512
    advice=scheduler.candidates("qwen",{},hosts)
    assert advice["selected"]["host"]=="render" and advice["selected"]["use_gpu"]
    assert not advice["choices"][-1]["use_gpu"]
    with tempfile.TemporaryDirectory() as work, patch.object(jobs.rc,"hardware",return_value=hosts["local"]["hardware"]):
        plan=jobs.rc.budget(hosts["local"]["hardware"],"trellis",{})
        with patch.object(jobs.subprocess,"Popen") as process:
            child=process.return_value.__enter__.return_value
            child.communicate.side_effect=subprocess.TimeoutExpired("test",2)
            child.poll.return_value=None
            reject(jobs.run_engine,["test"],Path(work),dict(plan,reserve_mb=11000))
            child.kill.assert_called_once()
        folder=Path(work)
        (folder/"bin").mkdir()
        (folder/"bin"/("llama-mtmd-cli"+jobs.rc.EXE)).touch()
        (folder/"engine.log").touch()
        (folder/"usage.json").write_text("{}")
        retries=[jobs.VideoMemoryPressure("GPU reserve"),(0,b"Advice",{})]
        with patch.object(jobs.rc,"folder",return_value=folder), patch.object(jobs,"run_engine",side_effect=retries) as run:
            result=jobs.qwen("ai.reference.analyze",dict(comparison_sheet=True),folder,plan)
            assert result["usage"]==dict(device="cpu",fallback="gpu_reserve")
            assert "--no-mmproj-offload" in run.call_args.args[0]
            assert not run.call_args.args[2]["use_gpu"]
    assert not scheduler.candidates("trellis",dict(resolution=1536),hosts)["valid"]
    assert not scheduler.candidates("trellis",dict(schedule=dict(),reserve_ram_mb=14000),hosts)["valid"]
    assert not scheduler.candidates("trellis",dict(schedule=dict(reserve_ram_mb=14000)),hosts)["valid"]
    with patch.dict(os.environ,{"MESHSHADE_AI_SSH":"","MESHSHADE_AI_PEERS":"render"}):
        reject(scheduler.permitted_peers,dict(policy="peer",peers=["untrusted"]))
        assert scheduler.permitted_peers(dict(policy="local",peers=["render"]))==[]
        calls=[]
        def compute(op,params):
            calls.append(params)
            if len(calls)==1:
                raise MemoryError("out of memory")
            return dict(output="ok")
        with patch.object(scheduler,"local_status",return_value=hosts["local"]):
            trial=scheduler.dispatch("ai.mesh.generate",dict(resolution=1024,schedule=dict(
                policy="auto",allow_reduce=True,peers=["render"])),"trellis",lambda *_:hosts["render"],compute)
            assert calls[0]["peer_alias"]=="render" and trial["worker"]["resolution"]==512
            assert len(trial["previous_attempts"])==1
    # Exercise the actual peer status protocol using a subprocess instead of SSH.
    with subprocess.Popen([sys.executable,"-I","-B",jobs.__file__,"--peer"],stdin=subprocess.PIPE,stdout=subprocess.PIPE) as proc:
        jobs.send(proc.stdin,dict(op="scheduler.status",args=dict(component="geometry")),{})
        proc.stdin.close()
        with tempfile.TemporaryDirectory() as work:
            result=jobs.receive(proc.stdout,Path(work),False)
        assert not result["installed"] and result["hardware"]["ram_mb"]>0
        assert proc.wait(timeout=20)==0


def production(cli,root):
    resources()
    with Client(cli) as app:
        positions=[[-1,-1,0],[1,-1,0],[0,2,0],[-1,-1,.1],[1,-1,.1],[0,2,.1]]
        obj=app.invoke("mesh.create",name="Rings",positions=positions,indices=[0,2,1,3,4,5])["id"]
        rings=dict(id=obj,first=[0,1,2],second=[3,4,5])
        reject(app.invoke,"mesh.organic.bridge",**dict(rings,second=[2,4,5]))
        preview=app.invoke("mesh.organic.bridge",**rings)
        assert preview["valid"] and preview["added_triangles"]==6 and preview["welded"]["boundary_edges"]==0
        joined=app.invoke("mesh.organic.bridge",**rings,apply=True,expected_document_stamp=preview["document_stamp"])
        assert joined["applied"] and joined["id"]!=obj
        assert app.invoke("mesh.analyze_topology",id=obj)["welded"]["boundary_edges"]==6
        low,high=[-2,-2,-1],[2,3,.01]
        guard=app.invoke("mesh.region.protect",id=obj,min=[-2,-2,.09],max=[2,3,.11],apply=True)
        reject(app.organic,obj,"inflate",low,high,expected_document_stamp=guard["document_stamp"])
        test=app.organic(obj,"solidify",low,high,falloff=0,detail=1,amount_cm=14,max_move_cm=4)
        assert test["valid"] and not test["applied"]
        assert abs(app.thickness(obj)["center_cm"]-10)<.001
        done=app.organic(obj,"solidify",low,high,falloff=0,detail=1,amount_cm=14,max_move_cm=4,
                         apply=True,expected_document_stamp=test["document_stamp"])
        assert done["applied"] and abs(app.thickness(done["id"])["center_cm"]-14)<.001
        assert abs(app.thickness(obj)["center_cm"]-10)<.001
        case=app.organic(obj,"flatten",low,high,plane_m=-.02,detail=1,apply=True,falloff=0)
        assert abs(app.thickness(case["id"])["center_cm"]-12)<.001
        for mode in ("inflate","carve","organic","relax","erode","fracture","squash","patch"):
            opts=dict(falloff=.1,detail=.8,amount_cm=.5,seed=19)
            trial=app.organic(joined["id"],mode,[-2]*3,[3]*3,**opts)
            assert trial["valid"] and trial["changed"]>0,mode
            assert trial["indices_preserved"] and not trial["applied"]
        variants=app.variants(obj,low,high,["inflate","inflate"],detail=1,apply=True)
        assert variants["accepted"]==1 and variants["variants"][1]["reason"]=="too_similar"
        same=app.compare_views(joined["id"],joined["id"],root,resolution=96)
        assert len(same["views"])==7 and same["min_iou"]==1 and Path(same["output"]).is_file()
        assert same["edit_to_source"]["max_m"]<1.e-5
        diff=app.compare_views(obj,done["id"],root,resolution=128,minimum_iou=1)
        assert not diff["valid"] and diff["min_iou"]<1 and diff["edit_to_source"]["max_m"]>.03
        guide=app.invoke("mesh.surface.save",id=done["id"],path=str(root/"guide.msf"))["output"]
        fitted=app.organic(obj,"patch",low,high,guide=guide,fit_guide=False,search_m=4,falloff=.05)
        assert fitted["guided"] and fitted["valid"]
        graph=[dict(key="measure",op="mesh.thickness",args=dict(id="$node/load/id",center=[0]*3,direction=[0,0,1])),
               dict(key="load",op="mesh.surface.load",args=dict(path=guide))]
        original=app.thickness(obj)["document_stamp"]
        reject(app.run_graph,[graph[0]],root)
        reject(app.run_graph,[graph[0],dict(graph[1],after=["measure"])],root)
        reject(app.run_graph,[graph[1],graph[1]],root)
        reject(app.run_graph,[dict(key="invalid",op="scene.new",args={})],root)
        assert app.run_graph(graph,root,plan_only=True)["order"]==["load","measure"]
        result=app.run_graph(graph,root)
        assert result["complete"] and Path(result["report"]).exists() and Path(result["document"]).exists()
        replay=app.run_graph(result["graph"],root)
        assert replay["results"]["measure"]["center_cm"]==result["results"]["measure"]["center_cm"]
        assert app.thickness(obj)["document_stamp"]==original
        bad=app.run_graph([dict(graph[1],args=dict(path=str(root/"no-file.msf"))),graph[0]],root)
        assert bad["blocked"]=="load" and not bad["complete"] and not bad["results"]
        assert not json.loads(Path(bad["report"]).read_bytes())["ok"]
        reject(app.game_ready,obj,root,"../bad")
        reject(app.adaptive_project,obj,joined["id"],root)


if __name__=="__main__":
    with tempfile.TemporaryDirectory() as td:
        os.environ["MESHSHADE_AI_HOME"]=str(Path(td)/"test")
        production(sys.argv[1],Path(td))
    print("Organic, comparison, graph and scheduling checks passed")
