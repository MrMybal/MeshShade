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
from unittest import mock

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
import reconstruction as jobs
import reconstruction_components as rc
from meshshade_exchange import write_glb
from meshshade_sdk import Client, MeshShadeError, assembly_names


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


def exchange(directory):
    def model(name,materials,samplers=()):
        """One triangle list per material. materials holds (uvs, extra texture binding fields)."""
        image=b"\x89PNG\r\n\x1a\n"+struct.pack(">I4sII",13,b"IHDR",2048,2048)
        data,views,accessors,slots,prims=bytearray(image),[dict(buffer=0,byteOffset=0,byteLength=len(image))],[],[],[]
        for i,(uvs,binding) in enumerate(materials):
            tex=dict(index=0,**binding)
            slots.append(dict(name=f"M{i}",pbrMetallicRoughness=dict(baseColorTexture=tex,metallicRoughnessTexture=tex),
                              normalTexture=tex,occlusionTexture=tex))
            if uvs is None:
                continue
            attributes={}
            for key,width in (("POSITION",3),("NORMAL",3),("TANGENT",4),("TEXCOORD_0",2),("TEXCOORD_1",2)):
                values=[x for uv in uvs for x in uv] if width==2 else [0.]*width*len(uvs)
                attributes[key]=len(accessors)
                accessors.append(dict(count=len(uvs),type=f"VEC{width}",componentType=5126,bufferView=len(views)))
                views.append(dict(buffer=0,byteOffset=len(data),byteLength=4*len(values)))
                data+=struct.pack(f"<{len(values)}f",*values)
            prims.append(dict(material=i,attributes=attributes))
        path=directory/(name+".glb")
        write_glb(path,dict(asset=dict(version="2.0"),buffers=[dict(byteLength=len(data))],bufferViews=views,accessors=accessors,
                  images=[dict(mimeType="image/png",bufferView=0)],textures=[dict(source=0,**({"sampler":0} if samplers else {}))],
                  samplers=list(samplers),materials=slots,meshes=[dict(primitives=prims)]),bytes(data))
        return path
    def run(path,**kw):
        result=jobs.execute("shaderixel.exchange",dict(input=str(path),workspace=str(directory/"exchange"),**kw))
        folder=Path(result["directory"])
        assert json.loads((folder/"channels.json").read_bytes())["preflight"]==result["preflight"]
        return result["preflight"],json.loads(Path(result["output"]).read_bytes()),folder
    def refused(path,*words):
        try:
            run(path)
        except ValueError as error:
            text=str(error)
            assert all(word in text for word in words),text
            state=json.loads((directory/"exchange/.meshshade-ai/status.json").read_bytes())
            assert not (Path(state["directory"])/"paint3d.json").exists()
            figures=json.loads((Path(state["directory"])/"channels.json").read_bytes())["preflight"]
            assert figures["route"]=="none"
            return figures
        raise AssertionError("Recipe written for "+path.name)
    inside=[(0,0),(1,0),(0,1)]
    crossing=[(.5,.5),(1.5,.5),(.5,.75)]
    beyond=[(2.25,.5),(2.75,.5),(2.25,.75)]
    moved=dict(extensions=dict(KHR_texture_transform=dict(scale=[2,2])))
    store=os.environ.get("LOCALAPPDATA")
    os.environ["LOCALAPPDATA"]=str(directory/"local")
    app=directory/"local/Programs/Shaderixel"
    try:
        check,recipe,folder=run(model("single",[(inside,{})]))
        assert check["route"]=="direct" and not check["refused"] and check["shaderixel"] is None
        plain=dict(id="asset_"+folder.name,source=str(folder/"asset.glb"),resolution=4096,preserveUvs=True,
                   maps=dict(embedded=True),project=True)
        assert (folder/"paint3d.json").read_text("utf-8")==json.dumps([plain],indent=2)
        # preserveUvs lets a single material repeat.
        assert run(model("repeated",[(crossing,{})]))[0]["route"]=="direct"
        pair=model("pair",[(inside,{}),(inside+crossing+beyond,{})])
        check,recipe,folder=run(pair)
        job=recipe[0]
        assert check["route"]=="reproject" and "maps" not in job and job["autoUv"] and not job["preserveUvs"]
        assert job["reproject"]["sourceMesh"]==job["source"] and job["reproject"]["embedded"]
        slot=check["materials"][1]
        assert [slot[k] for k in ("name","triangles","crossing_triangles","outside_triangles")]==["M1",3,1,2]
        assert slot["uv_min"]==[0,0] and slot["uv_max"]==[2.75,1] and slot["wrap"]==["REPEAT","REPEAT"]
        assert (check["triangles"],check["crossing_triangles"],check["outside_triangles"])==(4,1,2)
        mask=directory/"mask.png"
        mask.write_bytes(b"mask")
        assert Path(run(pair,mask=str(mask),semantics={"r":"rust"})[1][0]["reproject"]["masks"]).read_bytes()==b"mask"
        check=run(model("moved",[(inside,moved)]))[0]
        assert check["route"]=="reproject" and check["materials"][0]["uv_max"]==[2,2]
        assert check["materials"][0]["transforms"]==[dict(scale=[2,2],offset=[0,0],rotation=0)]
        # An unused material still counts for the direct import.
        assert run(model("unused",[(inside,{}),(None,{})]))[0]["route"]=="reproject"
        clamped=model("clamped",[(crossing,{})],[dict(wrapS=33071)])
        check=run(clamped)[0]
        assert check["materials"][0]["wrap"]==["CLAMP_TO_EDGE","REPEAT"] and "CLAMP_TO_EDGE" in check["notes"][0]
        rotated=dict(extensions=dict(KHR_texture_transform=dict(rotation=1.5)))
        refused(model("rotated",[(inside,rotated)]),"M0","rotates")
        refused(model("second",[(inside,dict(texCoord=1))]),"M0","TEXCOORD_0")
        refused(model("nan",[([(0,0),(float("nan"),0),(0,1)],{})]),"M0","non-finite")
        # Installed builds without repeated UVs, then with them.
        app.mkdir(parents=True)
        (app/"Shaderixel.exe").write_bytes(b"MZ shaderixel.paint3d_reproject")
        figures=refused(model("old",[(inside,{}),(crossing+beyond,{})]),"M1 (1 of 2 triangles cross a tile, 2 leave 0-1)",
                        "material.bake_high_to_low")
        assert figures["shaderixel"]==dict(path=str(app),repeated_uvs=False)
        refused(pair,"M1")  # not the recipe cached before that build was installed
        # A whole tile away is a UDIM cell for that build.
        assert run(model("tiles",[(inside,{}),(beyond,{})]))[0]["route"]=="reproject"
        assert run(model("bounded",[(inside,{}),(inside[::-1],{})]))[0]["route"]=="reproject"
        (app/"Shaderixel.exe").write_bytes(b"MZ shaderixel.paint3d_check_source")
        assert run(model("old",[(inside,{}),(crossing+beyond,{})]))[0]["route"]=="reproject"
    finally:
        os.environ.pop("LOCALAPPDATA")
        if store is not None:
            os.environ["LOCALAPPDATA"]=store


def unreal_package(directory):
    # LOD files share the folder with the other sources.
    labels={1:"Crate",2:"crate LOD1",3:"CRATE",4:"sm_SM_Pipe",5:"SM_",6:"\u00c9t\u00e9 / n\u00b04"}
    assert assembly_names(labels,{},{1:2,2:0,3:1,4:0,5:0,6:0})=={1:"SM_Crate",2:"SM_crate_LOD1_2",3:"SM_CRATE_2",
        4:"SM_Pipe",5:"SM_Mesh_5",6:"SM_Ete_n_4"}
    assert assembly_names({1:"Crate",2:"Lid"},{2:"SM_crate"},{1:0,2:0})=={2:"SM_crate",1:"SM_Crate_2"}
    for names in ({1:"SM_X",2:"SM_X_LOD1"},{1:"SM_X",2:"SM_x"},{1:"X"},{1:"SM_SM_X"},{1:"SM_X/Y"},{3:"SM_X"}):
        reject(assembly_names,{1:"A",2:"B"},names,{1:1,2:0})

    class Node(dict):
        def __init__(self,kind=""):
            self.kind,self.inputs=kind,{}
        set_editor_property=dict.__setitem__
        def add_instance(self,_):
            self["count"]=self.get("count",0)+1
        def get_instance_count(self):
            return self["count"]
        def __getattr__(self,_):
            return lambda *a: None
    class StaticMesh(Node): pass
    class Texture2D(Node): pass
    u=mock.MagicMock(StaticMesh=StaticMesh,Texture2D=Texture2D)
    nodes,parents,instances,imported=[],[],[],{}
    class Task:
        def get_objects(self):
            made=(StaticMesh if self.filename.endswith(".fbx") else Texture2D)()
            imported[self.destination_name]=made
            return [made]
    def expression(parent,cls,*_):
        nodes.append(Node(cls))
        return nodes[-1]
    def connect(source,channel,target,pin):
        target.inputs[pin]=source
        return True
    def create(name,*_):
        node=Node(name)
        (parents if name.startswith("M_") else instances).append(node)
        return node
    u.AssetImportTask=Task
    u.CustomInput=Node
    u.AssetToolsHelpers.get_asset_tools.return_value.create_asset=create
    u.EditorAssetLibrary.does_directory_exist.return_value=False
    u.StaticMeshEditorSubsystem.import_lod=lambda mesh,level,path: level
    u.MaterialUsage=type("Usage",(),dict(MATUSAGE_INSTANCED_STATIC_MESHES=1))
    edit=u.MaterialEditingLibrary
    edit.create_material_expression=expression
    edit.connect_material_expressions=connect
    edit.get_material_expression_input_names=lambda _: ["UVs","DDX(UVs)","DDY(UVs)"]
    edit.set_material_instance_scalar_parameter_value=lambda mi,name,value: mi.__setitem__(name,value)
    component=Node()
    u.get_engine_subsystem.return_value.add_new_subobject.return_value=(1,"")
    u.SubobjectDataBlueprintFunctionLibrary.get_object_for_blueprint.return_value=component
    root=directory/"package"
    root.mkdir()
    maps={k:f"T_{i:064x}.png" for i,k in enumerate(("base_color","normal","orm","height"))}
    for name in ("SM_Slab.fbx",*maps.values()):
        (root/name).write_bytes(b"x")
    slot=dict(color=[1,1,1],roughness=1,metallic=1,directx=True,mr_only=False,**maps)
    slots=[dict(slot,parallax=dict(depth=depth,min_steps=6,max_steps=20)) for depth in (.02,0)]
    place=dict(location=[0,0,0],rotation=[0,0,0],scale=[1,1,1])
    (root/"assembly.json").write_text(json.dumps(dict(format="MeshShade.Assembly.1",unit="m",component="ISM",
        sources=[dict(id=1,name="SM_Slab",lods=[])],groups=[dict(source=1,materials=slots,placements=[place])])))
    with mock.patch.dict(sys.modules,unreal=u):
        sys.modules.pop("unreal_assembly",None)
        import unreal_assembly
        unreal_assembly.build(root,"/Game/Test")
    assert "SM_Slab" in imported and len(parents)==len(instances)-1==2  # and one Blueprint
    height=next(tex for name,tex in imported.items() if name.startswith("T_Height_"))
    assert height["srgb"] is False and height["compression_settings"] is u.TextureCompressionSettings.TC_GRAYSCALE
    trace,=[n for n in nodes if n.kind is u.MaterialExpressionCustom]
    assert [pin["input_name"] for pin in trace["inputs"]]==list(trace.inputs)==["UV0","EyeTS","Height","DX","DY","Depth","MinSteps","MaxSteps"]
    samples=[n for n in nodes if n.kind is u.MaterialExpressionTextureSampleParameter2D]
    assert len(samples)==6
    for sample in samples[:3]:
        assert list(sample.inputs.values())==[trace,trace.inputs["DX"],trace.inputs["DY"]]
        assert sample["mip_value_mode"] is u.TextureMipValueMode.TMVM_DERIVATIVE
    assert not any(sample.inputs for sample in samples[3:])  # zero depth: plain material
    values=[n for n in instances if n.kind.startswith("MI_")]
    assert [values[0]["parallax_"+k] for k in ("depth","min_steps","max_steps")]==[.02,6,20]
    assert "parallax_depth" not in values[1]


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
        exchange(directory)
        unreal_package(directory)
        checkpoint(directory)
        native(sys.argv[1],directory)
        quality(sys.argv[1],directory)
    print("Reconstruction offline checks passed")
