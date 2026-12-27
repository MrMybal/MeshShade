# SPDX-License-Identifier: GPL-3.0-or-later
"""Opt-in production test for seven selected assets. No directory discovery or downloads."""
from pathlib import Path
import argparse
import hashlib
import json
import sys
import tempfile

import numpy as np
from PIL import Image

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_exchange import read_gltf
from meshshade_sdk import Client
from production_sample import save_fixture,read_surface


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()


def verify_levels(app,package):
    assert package["valid"],package["output"]
    assert len(package["levels"])==3 and len(package["collision"])>=1
    base=Path(package["output"]).parent
    assert (base/"collision.obj").stat().st_size>100
    bounds=package["clearance_m"]
    vertices=np.array([[float(v) for v in line.split()[1:]] for line in
                       (base/"collision.obj").read_text().splitlines() if line.startswith("v ")])/100
    assert len(vertices)==8*len(package["collision"])
    for box in vertices.reshape(-1,8,3):
        assert (box.max(axis=0)<bounds["min"]).any() or (box.min(axis=0)>bounds["max"]).any()
    for level in package["levels"]:
        assert level["pbr"]["valid"]
        assert level["clearance"]["surface_clear"]
        doc,blob=read_gltf(base/level["file"])
        prim=doc["meshes"][0]["primitives"][0]
        attrs=prim["attributes"]
        assert {"TEXCOORD_0","TEXCOORD_1","TANGENT","NORMAL"}<=attrs.keys()
        def get(i,n,kind="<f4"):
            accessor=doc["accessors"][i]
            view=doc["bufferViews"][accessor["bufferView"]]
            return np.frombuffer(blob,dtype=kind,count=n*accessor["count"],offset=view.get("byteOffset",0)).reshape(-1,n)
        v=get(attrs["POSITION"],3)
        f=get(prim["indices"],1,{5123:"<u2",5125:"<u4"}[doc["accessors"][prim["indices"]]["componentType"]]).reshape(-1,3)
        uv=get(attrs["TEXCOORD_1"],2)
        assert np.isfinite(uv).all() and uv.min()>=0 and uv.max()<=1
        assert np.isclose(v[:,1].min(),0,atol=.001) and len(f)==level["triangles"]
        with tempfile.TemporaryDirectory() as folder:
            temp=Path(folder)/"uv1.msf"
            save_fixture(temp,v,f,uv)
            obj=app.invoke("mesh.surface.load",path=str(temp))["id"]
            report=app.invoke("mesh.analyze_topology",id=obj,uv_overlaps=True)["welded"]
            assert report["zero_uv_triangles"]==0 and report["uv_overlap_pairs"]==0,(level["name"],report["uv_overlap_pairs"])


def validate(cli,qanga,alien,arch,workspace,donor,generate=False):
    files={k:qanga/(k+".glb") for k in ("F08","B19","A17-final","C18")}
    files.update(AL03=alien/"Pilote_AL03/High/dual.npz",FA13=arch,FA16=alien/"Finition_High/Reprise/FA16/FA16.glb")
    original={key:digest(file) for key,file in files.items()}
    workspace.mkdir(exist_ok=True,parents=True)
    root=Path(tempfile.mkdtemp(dir=workspace,prefix="verified-"))
    print(root,flush=True)
    report=dict(source_sha256=original)
    def save(key,**values):
        report[key]=values
        (root/"evidence.json").write_text(json.dumps(report,indent=2),encoding="utf-8")
        print(key,str(values)[:230],flush=True)

    with Client(cli) as app:
        def load(name):
            app.invoke("scene.new")
            return app.invoke("asset.open",workspace=str(workspace),input=str(files[name]))["id"]
        def surface(obj,name):
            r=app.invoke("mesh.surface.save",id=obj,keep_uv=True,path=str(root/(name+".msf")))
            return read_surface(r["output"])
        a=load("F08")
        v,f,uv=surface(a,"F08-before")
        app.invoke("mesh.region.protect",id=a,min=[-2,-2,.875],max=[2,2,2],apply=True)
        edit=app.organic(a,"solidify",[-.03,-.03,-1],[.03,.03,1],apply=True,detail=1,amount_cm=85.31,max_move_cm=84,falloff=.2)
        assert edit["applied"] and not edit["review"]["evaluated"]["introduced"]
        b=edit["id"]
        vv,ff,st=surface(b,"F08-after")
        assert np.array_equal(f,ff) and np.array_equal(uv,st) and np.array_equal(v[v[:,2]>=.875],vv[v[:,2]>=.875])
        views=app.compare_views(a,b,root,resolution=224,minimum_iou=.98)
        assert views["valid"] and views["source_to_edit"]["max_m"]>0
        save("F08",before_cm=app.thickness(a)["center_cm"],after_cm=app.thickness(b)["center_cm"],
             protected=int((v[:,2]>=.875).sum()),uv_review=edit["review"]["uv_change"]["review_triangles"],comparison=views)
        a=load("B19")
        variants=app.variants(a,[-5]*3,[5]*3,["organic","erode","fracture"],amount_cm=1,apply=True)
        assert variants["accepted"]==3
        assert all(not x["review"]["evaluated"]["introduced"] for x in variants["variants"])
        save("B19",rms_cm=[x["nearest_rms_cm"] for x in variants["variants"]])
        a=load("C18")
        uv=app.invoke("uv.repair_local",id=a,workspace=str(workspace),resolve_overlaps=True,apply=True)
        assert uv["collapsed_repaired"]==17 and uv["relocated"]==50 and uv["remaining_overlaps"]==0
        assert not app.invoke("uv.raster_check",id=a,resolution=4096)["extra_writes"]
        save("C18",collapsed_repaired=uv["collapsed_repaired"],relocated=uv["relocated"])
        a=load("A17-final")
        area=app.thickness(a,columns=9,rows=9,spacing_cm=5)
        assert area["center_cm"]>0
        assert app.invoke("export.validate",path=str(files["A17-final"]),profile="qanga")["valid"]
        save("A17",archived_centre_cm=area["center_cm"])
        a=load("FA13")
        clearance=dict(min=[-2,-1.9,0],max=[2,1.9,2.25])
        game=app.game_ready(a,root,"SM_FA13",ratios=[.85,.65],lightmap=512,collision_parts=4,clearance=clearance)
        verify_levels(app,game)
        save("FA13_game",triangles=[i["triangles"] for i in game["levels"]],manifest=game["output"],
             uv1_checked=True,passage_checked=True,collision_boxes=len(game["collision"]))
        x=app.organic(a,"organic",[-2,-4,-1],[2,4,5],amount_cm=1,max_move_cm=2,detail=1,apply=True)
        bake=app.adaptive_project(a,x["id"],root,resolution=256,rays=4,attach=True,transfer_material=True)
        assert bake["attached"] and bake["valid"] and bake["miss_ratio"]<=.01
        with Image.open(bake["review_mask"]) as img:
            assert img.mode=="RGB" and img.size==(256,256)
        glb=app.invoke("asset.export",id=x["id"],workspace=str(root))
        exchange=app.invoke("shaderixel.exchange",input=glb["output"],workspace=str(root),mask=bake["review_mask"],
                            semantics={"r":"miss","g":"nearest","b":"density_change"})
        save("FA13_projection",miss_ratio=bake["miss_ratio"],nearest=bake["nearest_texels"],review=bake["review_mask"],
             exchange=exchange["output"],glb=glb["output"])
        if donor or generate:
            image=alien/"Fanons/FA13_Porte.png" if generate else donor
            trial=app.patch(a,image,workspace/"FA13",[-1.25,2.,-.05],[1.25,3.55,1.5],falloff=.25,max_move_cm=3,
                            search_m=1.,detail=.8,iterations=4,apply=True,clearance=clearance,resume=not generate,
                            seed=56,reserve_mb=4096,resolution=512,crop=[.55,.47,.96,.96])
            assert trial["applied"] and trial["changed"] and not trial["review"]["evaluated"]["introduced"]
            assert app.invoke("mesh.clearance.validate",id=trial["id"],**clearance)["surface_clear"]
            metrics=app.compare_views(a,trial["id"],root,minimum_iou=.97)
            assert metrics["valid"]
            save("FA13_patch",changed=trial["changed"],conditioning=trial["conditioning"],min_iou=metrics["min_iou"],sheet=metrics["output"])
        graph=[dict(key="decode",op="ai.mesh.resume",args=dict(input=str(files["AL03"]),size_m=2)),
               dict(key="raw",op="mesh.surface.load",args=dict(path="$node/decode/output")),
               dict(key="solid",op="mesh.reconstruct_volume",args=dict(id="$node/raw/id",resolution=56,mode="solid",smooth=1,apply=True)),
               dict(key="surface",op="mesh.surface.save",args=dict(id="$node/solid/id")),
               dict(key="unwrap",op="ai.mesh.retopology",args=dict(input="$node/surface/output",faces=6000,
                    focus=dict(min=[-.2,-.2,0],max=[.2,.2,.4],weight=2.5)))]
        first=app.run_graph(graph,workspace/"AL03",schedule=dict(policy="local"))
        assert first["ok"],first
        second=app.run_graph(first["graph"],workspace/"AL03",schedule=dict(policy="local"))
        assert second["reused"]==2 and second["results"]["unwrap"]["focus"]["weight"]==2.5
        reduced=app.invoke("mesh.surface.load",path=second["results"]["unwrap"]["surface"])["id"]
        audit=app.invoke("mesh.analyze_topology",id=reduced,intersections=True,uv_overlaps=True)["welded"]
        checks={k:audit[k] for k in ("winding_conflicts","self_intersections","zero_uv_triangles",
                                      "uv_overlap_pairs","boundary_edges","non_manifold_edges","degenerate_triangles")}
        assert not any(checks.values()) and audit["triangles"]==6000,checks
        save("AL03",graph=first["graph"],reused=second["reused"],triangles=audit["triangles"],checks=checks)
        batch=app.quality_batch([files["FA16"]],workspace,profile="full",raster=True)
        assert batch["valid"]
        save("FA16",audit=batch["output"],triangles=batch["items"][0]["welded"]["triangles"])
    assert original=={key:digest(file) for key,file in files.items()}
    save("validation",unchanged=True,models=len(files))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("cli","qanga","alien","arch","workspace"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--donor",type=Path,help="Existing FA13 donor dual.npz")
    parser.add_argument("--generate",action="store_true",help="Use installed TRELLIS.2 to generate a cropped donor")
    opt=parser.parse_args()
    validate(*(getattr(opt,k).resolve() for k in ("cli","qanga","alien","arch","workspace")),opt.donor,opt.generate)
