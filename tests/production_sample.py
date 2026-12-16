# SPDX-License-Identifier: GPL-3.0-or-later
"""Opt-in production regressions. Requires the geometry pack. Only the six named GLBs are opened.
AL03 lives in reconstruction_integration.py. No crawling, model download or modification of inputs.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile

import numpy as np
from PIL import Image

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_sdk import Client


def read_surface(path):
    with Path(path).open("rb") as f:
        magic,version,n,t=struct.unpack("<4sIII",f.read(16))
        assert magic==b"MSF1" and version==2
        return (np.fromfile(f,"<f4",3*n).reshape(n,3),np.fromfile(f,"<u4",3*t).reshape(t,3),
                np.fromfile(f,"<f4",2*n).reshape(n,2))


def save_fixture(path,v,indices,uv):
    with path.open("xb") as f:
        f.write(struct.pack("<4sIII",b"MSF1",2,len(v),len(indices)))
        v.tofile(f)
        indices.astype("<u4").tofile(f)
        uv.tofile(f)


def compare_pixels(before,repair):
    stats={}
    size=repair["resolution"]
    for key in ("base_color","orm"):
        with Image.open(before[key]) as a, Image.open(repair["maps"][key]) as b:
            changed=np.any(np.array(a.convert("RGBA"))!=np.array(b.convert("RGBA")),axis=2)
        stats[key]=int(changed.sum())
        for patch in repair["patches"]:
            x,y=patch["origin_px"]
            margin=repair["margin_px"]
            side=patch.get("copy_px",repair["patch_px"])
            changed[size-y-side-margin:size-y+margin,x-margin:x+side+margin]=False
        assert not changed.any(),key
    return stats


def validate(cli,qanga,alien,workspace,review=False):
    sources={key:qanga/(key+".glb") for key in ("F08","C18","B19","A17-final")}
    sources["FA13"]=alien/"Finition_High/FA13/FA13.glb"
    sources["FA16"]=alien/"Finition_High/Reprise/FA16/FA16.glb"
    digests={k:hashlib.sha256(v.read_bytes()).hexdigest() for k,v in sources.items()}
    workspace.mkdir(exist_ok=True,parents=True)
    out=Path(tempfile.mkdtemp(prefix="sample-",dir=workspace))
    result=dict(source_sha256=digests)
    print(out,flush=True)
    def record(key,row):
        result[key]=row
        (out/"results.json").write_text(json.dumps(result,indent=2),encoding="utf-8")
        print(key,str(row)[:200],flush=True)

    with Client(cli) as app:
        for label,names in [("QANGA",("F08","C18","B19","A17-final")),("Alien",("FA13","FA16"))]:
            rows=[dict(path=sources[name],name=name,**({"minimum_cm":10} if name=="F08" else {})) for name in names]
            audit=app.quality_batch(rows,out,profile="qanga" if label=="QANGA" else "full",
                                    raster=True,roundtrip=label=="QANGA",uv_overlaps=label=="QANGA")
            record(label,dict(report=audit["output"],passed=audit["passed"],processed=audit["processed"]))
            assert audit["complete"] and audit["processed"]==len(rows)
            for item in audit["items"]:
                assert "error" not in item,item.get("error")
                assert item["pbr"]["valid"] and item["welded"]["self_intersections"]==0 and item["welded"]["boundary_edges"]==0
                if label=="QANGA":
                    assert item["roundtrip"]["textures_ready"] and item["roundtrip"]["validation"]["valid"]
            if label=="QANGA":
                base={row["name"]:row for row in audit["items"]}

        def load(name):
            app.invoke("scene.new")
            return app.invoke("asset.open",workspace=str(out),input=str(sources[name]))

        def snapshot(obj,key):
            return read_surface(app.invoke("mesh.surface.save",id=obj,path=str(out/(key+".msf")),keep_uv=True)["output"])

        def raster(obj):
            return {str(side):app.invoke("uv.raster_check",id=obj,resolution=side) for side in (2048,4096)}

        obj=load("F08")["id"]
        v,f,uv=snapshot(obj,"F08-before")
        start=app.thickness(obj)["center_cm"]
        assert 1.8<start<2.1
        if review:
            reference=out/"underside-before.png"
            app.invoke("render.image",mode="raster",isolate=obj,frame_isolated=True,width=896,height=896,
                       view={"pitch":-1.38},path=str(reference))
        app.invoke("mesh.region.protect",id=obj,min=[-2,-2,.875],max=[2,2,2],apply=True)
        args=dict(lower=[-.03,-.03,-1],upper=[.03,.03,1],target_cm=85.31,max_move_cm=84,falloff=.2)
        preview=app.consolidate(obj,**args)
        assert not preview["applied"] and preview["valid"] and app.thickness(obj)["center_cm"]==start
        edit=app.consolidate(obj,**args,apply=True,expected_document_stamp=preview["document_stamp"])
        end=app.thickness(obj)["center_cm"]
        assert edit["applied"] and edit["review"]["evaluated"]["introduced"]==0 and abs(end-85.31)<.1
        vv,ff,st=snapshot(obj,"F08-after")
        assert np.array_equal(f,ff) and np.array_equal(uv,st) and np.array_equal(v[v[:,2]>=.875],vv[v[:,2]>=.875])
        record("F08",dict(start_cm=start,end_cm=end,protected_vertices=int((v[:,2]>=.875).sum()),
                          changed=edit["changed"],uv_review=edit["review"]["uv_change"]["review_triangles"]))
        if review:
            advice=app.quality_review(obj,out,reference=reference,columns=17,rows=17,spacing_cm=4,
                                      prompt="Compare the first and last views of the underside.")
            assert advice["advisory_only"] and not advice["stale"] and advice["analysis"]
            assert abs(advice["measurements"]["center_cm"]-end)<.001
            # A depth-writing editor grid used to hide the whole model from below.
            with Image.open(reference) as before,Image.open(advice["views"]["underside"]) as after:
                diff=np.abs(np.asarray(before,dtype=np.int16)-np.asarray(after,dtype=np.int16))
                assert np.count_nonzero(diff.max(axis=2)>5)>100
            record("F08_review",advice)

        obj=load("B19")["id"]
        shift=dict(id=obj,min=[0,-10,-10],max=[10,10,10],offset=[-.1,0,0],falloff=.05,apply=True)
        trial=app.invoke("mesh.region.deform",**shift)
        check=trial["review"]["requested"]
        assert not trial["applied"] and check["existing"]==0 and check["introduced"]>0
        reduced=app.invoke("mesh.region.deform",**shift,reduce_on_collision=True,expected_document_stamp=trial["document_stamp"])
        assert reduced["applied"] and not reduced["review"]["evaluated"]["introduced"]
        assert len(snapshot(obj,"B19-reduced")[1])==233596
        record("B19",dict(controlled_trial_pairs=check["introduced"],fraction=reduced["review"]["accepted_fraction"],
                          remaining_new_pairs=reduced["review"]["evaluated"]["introduced"]))

        opened=load("C18")
        obj=opened["id"]
        v,f,uv=snapshot(obj,"C18-before")
        assert base["C18"]["raw_boundary_edges"]==40044
        proposal=app.invoke("uv.repair_local",id=obj)
        repair=app.invoke("uv.repair_local",id=obj,apply=True,expected_document_stamp=proposal["document_stamp"],workspace=str(out))
        assert proposal["repaired"]==repair["repaired"]==17
        vv,ff,st=snapshot(obj,"C18-after")
        keep=np.ones(len(f),bool)
        keep[[p["triangle"] for p in proposal["patches"]]]=False
        assert np.array_equal(f[keep],ff[keep]) and np.array_equal(uv,st[:len(uv)]) and np.array_equal(v[f],vv[ff])
        rr=raster(obj)
        counts={}
        for res,row in rr.items():
            counts[res]=row["extra_writes"]
            assert not row["zero_uv"] and counts[res]==base["C18"]["raster"][res]["extra_writes"]
        pixels=compare_pixels(opened["maps"],repair)
        exported=app.invoke("asset.export",id=obj,workspace=str(out),profile="qanga")
        assert exported["validation"]["valid"]
        record("C18",dict(repaired=repair["repaired"],raster_extra_writes=counts,changed_pixels_inside=pixels,
                          changed_pixels_outside=0,output=exported["output"]))
        clean=app.invoke("uv.repair_local",id=obj,resolve_overlaps=True,apply=True,workspace=str(out))
        assert clean["applied"] and clean["relocated"] and clean["remaining_overlaps"]==0
        counts={key:row["extra_writes"] for key,row in raster(obj).items()}
        assert not any(counts.values())
        pixels=compare_pixels(repair["maps"],clean)
        exported=app.invoke("asset.export",id=obj,workspace=str(out),profile="qanga")
        verify=app.quality_batch([exported["output"]],out,profile="qanga",raster=True,uv_overlaps=True)
        assert verify["valid"],verify["output"]
        record("C18_relocated",dict(relocated=clean["relocated"],raster_extra_writes=counts,
                                    changed_pixels_inside=pixels,changed_pixels_outside=0,
                                    output=exported["output"],audit=verify["output"]))
        # The supplied C18 is already oriented. Reverse exactly two faces in an isolated copy.
        faces=[236988,236989]
        f[faces]=f[faces,::-1]
        fixture=out/"C18-reversed.msf"
        save_fixture(fixture,v,f,uv)
        obj=app.invoke("mesh.surface.load",path=str(fixture))["id"]
        plan=app.invoke("mesh.repair_orientation",id=obj)
        assert sorted(plan["faces"])==faces
        app.invoke("mesh.repair_orientation",id=obj,apply=True,expected_document_stamp=plan["document_stamp"])
        topo=app.invoke("mesh.analyze_topology",id=obj)
        assert topo["welded"]["winding_conflicts"]==0 and topo["raw"]["boundary_edges"]==40044
        record("C18_controlled_orientation",faces)

        obj=load("A17-final")["id"]
        v,f,uv=snapshot(obj,"A17-archived")
        assert base["A17-final"]["welded"]["zero_uv_triangles"]==0
        # The archived final has no collapsed UVs. Duplicate only corners in the test fixture.
        fixture=out/"A17-controlled.msf"
        affected=f[:104].ravel().copy()
        f[:104]=np.arange(len(v),len(v)+len(affected)).reshape(-1,3)
        save_fixture(fixture,np.vstack((v,v[affected])),f,np.vstack((uv,np.repeat(uv[affected[::3]],3,axis=0))))
        obj=app.invoke("mesh.surface.load",path=str(fixture))["id"]
        orig=raster(obj)
        repaired=app.invoke("uv.repair_local",id=obj,apply=True)
        assert repaired["repaired"]==104
        after=raster(obj)
        for res,row in orig.items():
            assert row["zero_uv"]==104 and after[res]["zero_uv"]==0
            assert row["extra_writes"]==after[res]["extra_writes"]
        _,ff,st=snapshot(obj,"A17-after")
        assert np.array_equal(ff[104:],f[104:]) and np.array_equal(uv,st[:len(uv)])
        record("A17_controlled_uv",dict(injected=104,repaired=repaired["repaired"],archive_defects=0))
        assert digests=={k:hashlib.sha256(v.read_bytes()).hexdigest() for k,v in sources.items()}
        record("sources_unchanged",True)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("cli","qanga","trellis","workspace"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--review",action="store_true",help="Require local Qwen and the desktop raster renderer")
    opt=parser.parse_args()
    validate(opt.cli.resolve(),opt.qanga.resolve(),opt.trellis.resolve(),opt.workspace.resolve(),opt.review)
