# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a copy with editable shell modules and upright panels from the paired visit."""
import argparse
from pathlib import Path
import math
import shutil
import json
import struct
import numpy as np


def labels(path):
    names={}
    if path:
        with path.open("rb") as f:
            n=struct.unpack("<I",f.read(20)[12:16])[0]
            glb=json.loads(f.read(n))
        for node in glb["nodes"]:
            m=glb["meshes"][node["mesh"]]
            if m["extras"]["family"]!="coque":
                continue
            x,z,y=node["translation"]
            angle=math.degrees(2*math.atan2(node["rotation"][1],node["rotation"][3]))
            names[tuple(round(a,3) for a in (x,-y,z,angle))]=m["name"].split(" / ")[-1].replace("_"," ")
    return names


def boxes(tri,levels):
    # A true closed rectangular panel must have eight distinct corners and
    # twelve triangles. Ignore furniture, frames, thin trim and shaft linings.
    low=tri[:,:,2].min(1)
    high=tri[:,:,2].max(1)
    ids=np.flatnonzero((high-low>=2.04)&(high-low<=10.01))
    last=0
    for j in ids:
        if j<last:
            continue
        level=min(levels,key=lambda k:abs(levels[k]-low[j]))
        if abs(levels[level]-low[j])>.14:
            continue
        for start in range(max(last,j-10),min(j+1,len(tri)-11),2):
            box=tri[start:start+12]
            if box[:,:,2].min()<low[j]-.003 or box[:,:,2].max()>high[j]+.003:
                continue
            # Infer horizontal axes directly from the tall face.
            v=tri[j]
            d=v[1:,:2]-v[0,:2]
            axis=d[np.argmax(np.linalg.norm(d,axis=1))]
            if np.linalg.norm(axis)<.02:
                continue
            axis=axis/np.linalg.norm(axis)
            perp=np.array([-axis[1],axis[0]])
            r=box.reshape(-1,3)
            q=np.column_stack([r[:,:2]@axis,r[:,:2]@perp,r[:,2]])
            a,b=q.min(0),q.max(0)
            if np.maximum(0,np.minimum(q-a,b-q)).max()>.002:
                continue
            sides=(q>(a+b)*.5).astype(int)
            if len(set(sides@[1,2,4]))!=8:
                continue
            faces=sides.reshape(-1,3,3)
            flat=faces.min(1)==faces.max(1)
            if (flat.sum(1)!=1).any() or (flat.sum(0)!=4).any():
                continue
            last=start+12
            w,t,h=b-a
            if t>w:
                w,t,axis=t,w,perp
            if .079<=t<=1.2 and w>=1.8 and w>3*t:
                c=(r[:,:2].max(0)+r[:,:2].min(0))*.5
                if axis[np.argmax(np.abs(axis))]<0:
                    axis=-axis
                yield level,c-axis*w*.5,c+axis*w*.5,t,h,int(start)
            break


def collect(src,data,names):
    with src.with_suffix(".walk").open("rb") as f:
        magic,n=struct.unpack("<8sI",f.read(12))
        if magic!=b"MSWALK03":
            raise ValueError("Expected the editable lot 13 visit")
        world=json.loads(f.read(n))
        w,h,*_=world["grid"]
        f.seek((len(world["levels"])+len(world["layers"]["fixed"]))*w*h//8,1)
        meshes=[np.fromfile(f,dtype="<f4",count=count*4).reshape(-1,4)[:,:3] for count in world["meshes"]]
    layout=data["walk_layout"]
    owners={i:k for k,indices in world["layers"]["layout"].items() for i in indices}
    levels={k:v["z"] for k,v in layout["building"]["source"].items() if v["type"]=="level"}
    groups,items={},{}
    number=0
    for i,(k,x,y,z,yaw,lift) in enumerate(world["instances"]):
        owner=owners.get(i)
        if not owner:
            pivot=tuple(round(a,3) for a in (x,y,z,yaw))
            if pivot not in groups:
                tag=f"hull.{len(groups)+1:04d}"
                groups[pivot]=tag
                items[tag]=dict(kind="hull",name=names.get(pivot,tag),parts=[],x=x,y=y,z=z,yaw=yaw,
                                sx=1,sy=1,sz=1,visible=True,follow=True)
            items[groups[pivot]]["parts"].append(i)
            continue
        ref=layout["catalogue"][owner]
        if ref["kind"]!="interior" or "Colonne " in ref["name"] or "Nacelle " in ref["name"]:
            continue
        a=np.radians(yaw)
        c,s=np.cos(a),np.sin(a)
        pos=meshes[k]@np.array([[c,s,0],[-s,c,0],[0,0,1]])+[x,y,z]
        panels=[]
        for level,u,v,t,height,start in boxes(pos.reshape(-1,3,3),levels):
            # Party walls are often authored as two touching panels.
            for val in reversed(panels):
                if val["level"]!=level or abs(val["height"]-height)>.01:
                    continue
                A,B=np.array(val["a"]),np.array(val["b"])
                dist=np.linalg.norm(u-A)
                if dist<=(val["thickness"]+t)*.5+.01 and np.linalg.norm(B-A-v+u)<.006 and abs((B-A)@(u-A))<.02:
                    val["a"]=((u+A)*.5).round(5).tolist()
                    val["b"]=((v+B)*.5).round(5).tolist()
                    val["thickness"]=round(float(max(t,val["thickness"],(val["thickness"]+t)*.5+dist)),5)
                    val["faces"].append(start)
                    break
            else:
                number+=1
                val=dict(kind="wall",name=ref["name"].split(" / ")[-1]+" "+str(number),
                         owner=owner,part=i,faces=[start],level=level,a=u.round(5).tolist(),b=v.round(5).tolist(),
                         thickness=round(float(t),5),height=round(float(height),5),visible=True,follow=True,openings=[])
                panels.append(val)
                items[f"panel.{number:04d}"]=val
    print(len(groups),"shell modules,",number,"walls,",sum(1 for v in items.values() if v["name"].startswith("hull.")),"anonymous",flush=True)
    return items


def prepare(src,dest,glb):
    data=json.loads(src.read_text("utf8"))
    layout=data["walk_layout"]
    if data["version"]!=18 or layout["changes"] or layout["building"]["edits"]:
        raise ValueError("Expected the intact lot 13 reference")
    if src.name!=dest.name or any(p.exists() for p in (dest,dest.with_suffix(".walk"),dest.with_suffix(".assets"))):
        raise ValueError("Keep the filename and use a new destination")
    layout["building"]["envelope"]=dict(source=collect(src,data,labels(glb)),edits={})
    data["version"]=19
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    parser.add_argument("--labels",type=Path)
    args=parser.parse_args()
    prepare(args.source,args.destination,args.labels)
