# SPDX-License-Identifier: GPL-3.0-or-later
"""Opt-in real files. Uses existing packs. Never installs components or invokes SSH."""
from pathlib import Path
import argparse
import json
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
import reconstruction as jobs
from meshshade_sdk import Client


def roundtrip(script,source,expected):
    with tempfile.TemporaryDirectory() as temp:
        with subprocess.Popen([sys.executable,"-B","-I",script,"--peer"],
                              stdin=subprocess.PIPE,stdout=subprocess.PIPE) as proc:
            try:
                jobs.send(proc.stdin,dict(op="ai.mesh.resume",args={"size_m":2}),{"input":source})
                proc.stdin.close()
                result=jobs.receive(proc.stdout,Path(temp),False)
                assert proc.wait(timeout=30)==0
                assert result["triangles"]==expected["triangles"]
                assert jobs.rc.sha(Path(temp)/"surface.msf")==jobs.rc.sha(Path(expected["output"]))
            finally:
                if proc.poll() is None:
                    proc.kill()


def passage(c,obj):
    """FA13 in the decoder frame. Test the full depth of the passage in metres."""
    box=dict(min=[-2,-1.9,0],max=[2,1.9,2.25])
    initial=c.invoke("mesh.clearance.validate",id=obj,**box)
    if not initial["surface_clear"]:
        crest=c.invoke("mesh.region.protect",id=obj,min=[-2,-4,3.4],max=[2,4,5],apply=True)
        assert crest["changed"]
        for side in (-1,1):
            left,right=(-4,-1) if side<0 else (1,4)
            c.invoke("mesh.region.deform",id=obj,min=[-2,left,-1],max=[2,right,2.26],
                     offset=[0,.63*side,0],falloff=1.1,apply=True)
    final=c.invoke("mesh.clearance.validate",id=obj,**box)
    print("FA13 passage 3.80 x 2.25 m",initial["intersections"],"->",final["intersections"],flush=True)
    assert final["surface_clear"]
    return box


def check(options):
    work=options.workspace.resolve()
    data=options.trellis.resolve()
    raw=data/"Pilote_AL03/High/dual.npz"
    finished=data/"Finition_High/Reprise/FA16"
    work.mkdir(parents=True,exist_ok=True)
    with Client(options.cli) as c:
        job=dict(input=str(raw),workspace=str(work),size_m=2)
        decoded=c.invoke("ai.mesh.resume",**job)
        assert c.invoke("ai.mesh.resume",**job)["reused"]
        assert decoded["triangles"]==920382 and decoded["vertices"]==434109
        roundtrip(options.cli.resolve().parent/"resources/reconstruction.py",raw,decoded)
        print("AL03 recovery, checkpoint reuse and peer transfer OK",flush=True)
        if finished.exists():
            batch=c.invoke("shaderixel.exchange",workspace=str(work),input=str(finished/"FA16.glb"),
                           mask=str(finished/"PBR/T_FA16_Masques.png"),
                           semantics={"r":"metal","g":"oxydation","b":"depot"})
            spec=json.loads(Path(batch["output"]).read_bytes())[0]
            assert Path(spec["maps"]["masks"]).is_file() and spec["preserveUvs"]
            assert c.invoke("export.validate",path=spec["source"])["valid"]
            print("FA16",batch["output"],flush=True)
        if options.bake:
            high=c.invoke("mesh.surface.load",path=decoded["output"])["id"]
            solid=c.invoke("mesh.reconstruct_volume",id=high,resolution=56,mode="solid",smooth=1,apply=True)
            result=c.project_low(solid["id"],work,resolution=256,faces=6000,rays=4)
            assert result["ok"] and result["steps"][-1]["result"]["attached"]
            print("AL03 UV + reprojection OK",flush=True)
        if options.generate:
            result=c.decode(data/"Fanons/FA13_Porte.png",work,seed=42,size_m=6)
            assert result["ok"] and Path(result["steps"][1]["result"]["checkpoint"]).is_file()
            print("FA13 TRELLIS.2",result["steps"][1]["result"]["triangles"],flush=True)
            if options.bake:
                solid=c.invoke("mesh.reconstruct_volume",id=result["steps"][-1]["result"]["id"],
                               resolution=56,mode="solid",smooth=1,apply=True)
                if options.passage:
                    box=passage(c,solid["id"])
                product=c.project_low(solid["id"],work,resolution=512,faces=8000 if options.passage else 6000,rays=4,
                                      reference=result["steps"][0]["result"]["output"])
                assert product["ok"]
                last=product["steps"][-1]["result"]
                assert last["validation"]["valid"]
                if not options.passage:
                    assert 5.8<max(last["dimensions_m"])<6.2
                assert c.invoke("export.validate",path=product["output"])["valid"]
                maps={k:str(Path(product["output"]).parent/(k+".png")) for k in ("base_color","normal","orm")}
                loaded=c.reconstruction([
                    dict(op="mesh.surface.load",args=dict(path=product["surface"])),
                    dict(op="material.shaderixel_textures",args=dict(id="$previous.id",maps=dict(maps,directx_normal=False)))
                ])
                assert loaded["ok"]
                if options.passage:
                    obj=loaded["steps"][0]["result"]["id"]
                    assert c.invoke("mesh.clearance.validate",id=obj,**box)["surface_clear"]
                print("FA13 PBR",product["output"],flush=True)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli",type=Path)
    parser.add_argument("trellis",type=Path,help="Alien/Trellis data directory")
    parser.add_argument("workspace",type=Path)
    parser.add_argument("--bake",action="store_true")
    parser.add_argument("--generate",action="store_true")
    parser.add_argument("--passage",action="store_true",help="With --generate --bake, widen the FA13 supports before UVs")
    check(parser.parse_args())
