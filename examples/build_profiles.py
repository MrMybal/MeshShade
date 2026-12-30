# SPDX-License-Identifier: GPL-3.0-or-later
"""Bind a common local reference frame to the pieces of each editable hull."""
from pathlib import Path
import argparse
import json
import shutil
import struct
import numpy as np


def prepare(src,dest):
    data=json.loads(src.read_text("utf8"))
    layout=data["walk_layout"]
    building=layout["building"]
    env=building["envelope"]
    if data["version"]!=19 or env["edits"] or layout["changes"] or building["edits"]:
        raise ValueError("Use the intact reference project of lot 14")
    if src.name!=dest.name or any(p.exists() for p in (dest,dest.with_suffix(".walk"),dest.with_suffix(".assets"))):
        raise ValueError("Keep the filename and use a new destination")
    with src.with_suffix(".walk").open("rb") as f:
        magic,n=struct.unpack("<8sI",f.read(12))
        if magic!=b"MSWALK03":
            raise ValueError("Expected a layered visit")
        world=json.loads(f.read(n))
        w,h,*_=world["grid"]
        f.seek((len(world["levels"])+len(world["layers"]["fixed"]))*w*h//8,1)
        meshes=[np.fromfile(f,dtype="<f4",count=count*4).reshape(-1,4)[:,:3] for count in world["meshes"]]
    levels={k:v["z"] for k,v in building["source"].items() if v["type"]=="level"}
    count=0
    for v in env["source"].values():
        v.update(spine=[],profile=[])
        if v["kind"]!="hull":
            continue
        pieces=[]
        for i in v["parts"]:
            index,x,y,z,yaw,lift=world["instances"][i]
            if lift!=-1 or not np.allclose([x,y,z,yaw],[v[k] for k in ("x","y","z","yaw")],atol=.001):
                raise ValueError("Incompatible mounting point")
            pieces.append(meshes[index])
        points=np.vstack(pieces).astype(float)
        lo=points.min(0)
        hi=points.max(0)
        axis=int(np.argmax((hi-lo)[:2]))
        if min(hi[axis]-lo[axis],hi[2]-lo[2])<.001:
            raise ValueError("Degenerate module")
        deck=min(levels,key=lambda k:abs(levels[k]-(v["z"]+lo[2])))
        v.update(frame=dict(axis=axis,lo=lo.tolist(),hi=hi.tolist(),deck=deck),openings=[])
        count+=1
    env["profiles"]=True
    data["version"]=20
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")
    print(count,"hull frames,",len(env["source"])-count,"profiled wall references")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    args=parser.parse_args()
    prepare(args.source,args.destination)
