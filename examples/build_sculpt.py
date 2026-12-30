# SPDX-License-Identifier: GPL-3.0-or-later
"""Index exact shared positions in local space, preserving material corners and instance IDs."""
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
    if data["version"]!=20 or not env.get("profiles"):
        raise ValueError("Use a version 20 project with hull profiles")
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
    models,groups={},{}
    controls=0
    for module,v in env["source"].items():
        if v["kind"]!="hull":
            continue
        key=tuple(world["instances"][i][0] for i in v["parts"])
        if key not in groups:
            name=f"model.{len(groups)+1:04d}"
            groups[key]=name
            # One map across materials, with no tolerance weld across nearby sheets.
            points=np.vstack([meshes[k] for k in key])
            xyz,index=np.unique(points,axis=0,return_inverse=True)
            if not np.all(np.isfinite(xyz)) or len(xyz)>65535 or not np.array_equal(xyz[index.reshape(-1)],points):
                raise ValueError("Invalid vertex binding")
            models[name]=dict(points=xyz.astype("<f4").tobytes().hex(),
                               corners=index.astype("<u2").tobytes().hex(),
                               counts=[len(meshes[k]) for k in key])
        v.update(model=groups[key],sculpt=[])
        # A v20 overlay stores a complete module rather than a partial patch.
        # Retain profiles, apertures and transforms on an already edited copy.
        if module in env["edits"]:
            edit=env["edits"][module]
            if edit["parts"]!=v["parts"] or edit["frame"]!=v["frame"]:
                raise ValueError("Incompatible hull reference for "+module)
            edit.update(model=groups[key],sculpt=[])
        controls+=len(models[v["model"]]["points"])//24
    env["models"]=models
    data["version"]=21
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")
    print(len(models),"indexed models,",controls,"independent controls")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    args=parser.parse_args()
    prepare(args.source,args.destination)
