# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline regression tests. No model or driver required."""
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
import reconstruction as jobs
import reconstruction_components as rc
from meshshade_exchange import write_glb
from meshshade_sdk import Client, MeshShadeError


def reject(fn,*args,**kwargs):
    try:
        fn(*args,**kwargs)
    except (MeshShadeError, ValueError, RuntimeError, MemoryError, PermissionError, EOFError):
        return
    raise AssertionError(f"Unexpected success {args}")


def profiles():
    assert jobs.crop_suggestions("arch [300,50,900,950] [0,0,0,0] [.1,0,.8,1]")==[[.3,.05,.9,.95],[.1,0,.8,1]]
    for model,total,free,low in [("T4",14910,14000,True),("L4",23034,21500,True),("A100",80000,76000,False)]:
        gpu=dict(name=model,index=0,uuid="GPU-test",total_mb=total,free_mb=free)
        hw=dict(ram_mb=65536,available_mb=40000,gpus=[gpu])
        plan=rc.budget(hw,"trellis",dict(resolution=512))
        assert plan["low_vram"]==low and plan["gpu_budget_mb"]+plan["reserve_mb"]<=free
        gpu["free_mb"]=1000
        reject(rc.budget,hw,"trellis",dict(resolution=512))
        hw["available_mb"]=200
        reject(rc.budget,hw,"qwen",{})
    reject(rc.install,"qwen",False)


def glb(directory):
    path=directory/"binding.glb"
    # Synthetic buffer records for structural validation. The auditor does not decode pixel data.
    image=b"\x89PNG\r\n\x1a\n"+struct.pack(">I4sII",13,b"IHDR",2,2)
    doc=dict(asset=dict(version="2.0"),buffers=[dict(byteLength=256)],
             bufferViews=[dict(buffer=0,byteOffset=0,byteLength=24),dict(buffer=0,byteOffset=24,byteLength=232)],
             accessors=[dict(count=3,type=t,componentType=5126,bufferView=1) for t in ("VEC3","VEC2","VEC4")],
             images=[dict(mimeType="image/png",bufferView=0)],textures=[dict(source=0)],
             materials=[dict(pbrMetallicRoughness=dict(baseColorTexture=dict(index=0),metallicRoughnessTexture=dict(index=0)),
                             normalTexture=dict(index=0),occlusionTexture=dict(index=0))],
             meshes=[dict(primitives=[dict(material=0,attributes=dict(POSITION=0,TEXCOORD_0=1,NORMAL=0,TANGENT=2))])])
    write_glb(path,doc,image+bytes(232))
    assert jobs.validate_glb(path)["valid"]
    assert jobs.validate_glb(path,profile="metal_rough",reference=path)["triangles"]==1
    assert not jobs.validate_glb(path,profile="qanga")["valid"]
    reject(jobs.validate_glb,path,["baseColorTexture"],"color")
    doc["meshes"][0]["primitives"][0]["attributes"].pop("TANGENT")
    write_glb(path,doc,image+bytes(232))
    assert jobs.validate_glb(path)["errors"][0]["channel"]=="normalTexture"
    assert jobs.validate_glb(path,profile="metal_rough")["valid"]
    doc["images"][0]["bufferView"]=-1
    write_glb(path,doc,image+bytes(232))
    assert jobs.validate_glb(path)["error_count"]==4


def checkpoint(directory):
    jobs.rc.HOME=directory/"store"
    original=directory/"sample.png"
    original.write_bytes(b"fixture")
    p=dict(input=str(original),workspace=str(directory),seed=38)
    old=jobs.compute
    def fixture(op,args,out):
        (out/"dual.npz").write_bytes(b"surface")
        return {"output":"dual.npz"}
    try:
        jobs.compute=fixture
        first=jobs.execute("ai.mesh.generate",p)
        second=jobs.execute("ai.mesh.generate",p)
        assert not first["reused"] and second["reused"]
        Path(first["output"]).write_bytes(b"invalid")
        assert not jobs.execute("ai.mesh.generate",p)["reused"]
        assert not jobs.execute("ai.mesh.generate",dict(p,seed=39))["reused"]
        original.write_bytes(b"changed")
        assert not jobs.execute("ai.mesh.generate",p)["reused"]
        assert jobs.execute("ai.job.status",dict(workspace=str(directory)))["state"]=="complete"
    finally:
        jobs.compute=old
    data=io.BytesIO()
    jobs.send(data,{"ok":True},{"dual.npz":original})
    body=data.getvalue()
    for payload in (body[:-1],body[:-1]+b"!",body.replace(b"dual.npz",b"../x.npz")):
        with tempfile.TemporaryDirectory() as dest:
            reject(jobs.receive,io.BytesIO(payload),Path(dest),False)


def native(cli,directory):
    with Client(cli) as app:
        hw=app.invoke("ai.hardware.inspect")
        assert hw["ram_mb"]>=hw["available_mb"]>=0
        assert all(item["state"]=="absent" for item in app.invoke("ai.components.list")["components"])
        reject(app.invoke,"ai.components.install",component="trellis",confirm=False)
        obj=app.invoke("mesh.create",name="Arch",positions=[[-1,-1,0],[1,-1,0],[0,2,0],[0,2,0],[1,-1,0],[2,2,0]],
                       uv=[[0,0],[1,0],[0,1],[0,0],[.5,0],[.5,.5]],indices=[0,1,2,3,4,5])["id"]
        area=dict(id=obj,min=[-.1,-.1,-.1],max=[.1,.1,.1])
        assert app.invoke("mesh.clearance.validate",**area)["intersections"]==1
        check=app.reconstruction([dict(op="mesh.clearance.validate",args=area),
                                  dict(op="ai.reference.analyze",args={})])
        assert not check["ok"] and len(check["steps"])==1
        guard=dict(id=obj,min=[-2,1,-1],max=[2,2,1])
        before=app.invoke("mesh.region.protect",**guard)
        assert not before["applied"] and before["changed"]==3
        app.invoke("mesh.region.protect",**guard,apply=True)
        edit=dict(id=obj,min=[-3]*3,max=[3]*3,offset=[0,0,1])
        blocked=app.invoke("mesh.region.deform",**edit,apply=True,clearance=dict(min=[.9,-1.1,.9],max=[1.1,-.9,1.1]))
        assert not blocked["applied"] and not blocked["surface_clear"]
        assert app.invoke("mesh.region.rebuild",id=obj,min=[-3]*3,max=[3]*3,iterations=3)["protected"]==3
        reject(app.invoke,"mesh.region.deform",**edit,apply=True,expected_document_stamp=before["document_stamp"])
        moved=app.invoke("mesh.region.deform",**edit,apply=True)
        assert moved["protected"]==3
        positions=app.invoke("mesh.read",id=obj)["positions"]
        assert positions[2]==positions[3]==[0,2,0] and positions[1]==positions[4]==[1,-1,1]
        assert app.invoke("mesh.region.relax",id=obj,min=[-3]*3,max=[3]*3)["changed"]>0
        uv=dict(id=obj,vertex=0,expected_uv=[0,0],resolution=4096,offset_px=[1.65,0])
        assert app.invoke("uv.repair",**uv)["requires_rebake"]
        reject(app.invoke,"uv.repair",**uv)
        msf=str(directory/"test.msf")
        result=app.reconstruction([dict(op="mesh.surface.save",args=dict(id=obj,path=msf)),
                                   dict(op="mesh.surface.load",args=dict(path="$previous.output")),
                                   dict(op="mesh.surface.load",args=dict(path="$steps/0/result/output"))])
        assert result["steps"][1]["result"]["id"]!=obj
        assert result["steps"][2]["result"]["id"]!=obj
        reject(app.invoke,"mesh.surface.save",id=obj,path=msf)
        Path(msf).write_bytes(b"bad")
        reject(app.invoke,"mesh.surface.load",path=msf)


def quality(cli,directory):
    with Client(cli) as app:
        def create(name,vs,**kw):
            return app.invoke("mesh.create",name=name,positions=vs,indices=list(range(len(vs))),**kw)["id"]
        def plane(z,up):
            p=[[-1,-1,z],[1,-1,z],[0,2,z]]
            return p if up else p[::-1]
        model=create("Air gap",plane(0,False)+plane(.1,True)+plane(.8,False)+plane(1,True))
        ray=app.thickness(model,minimum_cm=31,columns=3,rows=3,spacing_cm=2)
        assert abs(ray["center_cm"]-30)<1.e-4 and ray["below_minimum"]==9 and ray["section"][1]["hits"]==4
        assert app.thickness(model,center=[5,5,0])["center_cm"] is None
        reject(app.thickness,model,columns=2)
        reject(app.thickness,model,direction=(0,0,0))
        hole=create("Sheet",plane(0,True))
        assert app.thickness(hole)["center_cm"]==-1
        # A local edit must never turn a preview into a silent commit.
        lower,upper=[-2,-2,-.01],[2,3,.01]
        slab=create("Slab",plane(0,False)+plane(.1,True))
        trial=app.consolidate(slab,lower,upper,target_cm=30,max_move_cm=4)
        assert not trial["applied"] and trial["changed"]==3 and trial["valid"]
        assert abs(app.thickness(slab)["center_cm"]-10)<1.e-4
        assert app.consolidate(slab,lower,upper,target_cm=30,max_move_cm=4,apply=True,
                               expected_document_stamp=trial["document_stamp"])["applied"]
        assert abs(app.thickness(slab)["center_cm"]-14)<1.e-4
        cross=create("Crossing",plane(0,True)+[[0,-.3,1],[0,.3,1],[0,0,2]])
        spec=dict(id=cross,min=[-1,-1,.9],max=[1,1,3],offset=[0,0,-1.5],apply=True)
        blocked=app.invoke("mesh.region.deform",**spec)
        assert not blocked["applied"] and not blocked["valid"] and blocked["review"]["requested"]["introduced"]==1
        assert not app.reconstruction([dict(op="mesh.region.deform",args=spec)])["ok"]
        limited=app.invoke("mesh.region.deform",**spec,reduce_on_collision=True)
        assert limited["applied"] and limited["review"]["accepted_fraction"]==.5
        tri=plane(0,False)+plane(1,True)
        uv=[[.5,.5],[1,.5],[.5,1]]+[[.6,.6]]*3
        obj=create("Atlas",tri,uv=uv)
        assert app.invoke("uv.raster_check",id=obj,resolution=64)["zero_uv"]==1
        patch=app.invoke("uv.repair_local",id=obj,resolution=64)
        assert not patch["applied"] and patch["repaired"]==1
        fixed=app.invoke("uv.repair_local",id=obj,resolution=64,apply=True,expected_document_stamp=patch["document_stamp"])
        assert fixed["applied"] and fixed["patches"]==patch["patches"] and fixed["requires_reprojection"]
        assert app.invoke("uv.raster_check",id=obj,resolution=64)["zero_uv"]==0
        reject(app.invoke,"uv.repair_local",id=obj,apply=True,expected_document_stamp=patch["document_stamp"])
        full=create("No space",tri,uv=[[0,0],[1,0],[0,1]]+uv[3:])
        reject(app.invoke,"uv.repair_local",id=full,resolution=64,apply=True)
        assert app.invoke("uv.raster_check",id=full,resolution=64)["zero_uv"]==1
        overlap=create("Stacked",tri,uv=uv[:3]*2)
        assert app.invoke("uv.raster_check",id=overlap,resolution=64)["extra_writes"]>0
        # A fully occupied conservative tile can never be reused.
        reject(app.invoke,"uv.repair_local",id=overlap,resolution=64,resolve_overlaps=True)
        patch=create("Small overlap",tri,uv=[[.75,.75],[.85,.75],[.75,.85]]*2)
        result=app.invoke("uv.repair_local",id=patch,resolution=128,apply=True,resolve_overlaps=True)
        assert result["applied"] and result["relocated"]==1 and result["remaining_overlaps"]==0
        assert app.invoke("uv.raster_check",id=patch,resolution=128)["extra_writes"]==0
        report=app.quality_batch([directory/"missing.glb",directory/"absent.glb"],directory)
        assert report["complete"] and report["processed"]==2 and report["passed"]==0
        assert all("error" in row for row in json.loads(Path(report["output"]).read_bytes())["items"])


if __name__=="__main__":
    with tempfile.TemporaryDirectory() as temp:
        directory=Path(temp)
        os.environ["MESHSHADE_AI_HOME"]=str(directory/"isolated")
        profiles()
        glb(directory)
        checkpoint(directory)
        native(sys.argv[1],directory)
        quality(sys.argv[1],directory)
    print("Reconstruction offline checks passed")
