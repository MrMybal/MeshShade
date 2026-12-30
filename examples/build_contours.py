# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a contour-enabled copy from the original lot 12 floor triangles and packed project."""
from pathlib import Path
import argparse
import json
import shutil
import struct
import numpy as np
import cv2


def triangles(src,doc):
    with src.with_suffix(".walk").open("rb") as f:
        magic,n=struct.unpack("<8sI",f.read(12))
        if magic!=b"MSWALK03":
            raise ValueError("Expected the editable visit")
        world=json.loads(f.read(n))
        w,h,*_=world["grid"]
        f.seek((len(world["levels"])+len(world["layers"]["fixed"]))*w*h//8,1)
        meshes=[np.fromfile(f,dtype="<f4",count=count*4).reshape(-1,4)[:,:3] for count in world["meshes"]]
    exclude={j for key,ids in world["layers"]["layout"].items() if
             doc["walk_layout"]["catalogue"][key]["kind"]!="interior" for j in ids}
    for i,(k,x,y,z,angle,lift) in enumerate(world["instances"]):
        if i in exclude or lift>=0:
            continue
        a=np.radians(angle)
        c,s=np.cos(a),np.sin(a)
        pos=meshes[k]@np.float32([[c,s,0],[-s,c,0],[0,0,1]])+[x,y,z]
        yield pos.reshape(-1,3,3)
    # Include the 3D project's linked structural slabs, which were removed from the scenery.
    raw=(src.parent/doc["arrays"]["file"]).read_bytes()
    for obj in doc["objects"]:
        if not world["layers"]["components"].get(obj["name"]):
            continue
        start=obj["mesh"]["packed"]
        n,count,_,_,channels=struct.unpack_from("<4QI",raw,start)
        stride=24+sum(size for i,size in enumerate((8,0,4,16,8,8,8)) if channels&(1<<i))
        points=np.frombuffer(raw,"<f4",3*n,start+36).reshape(-1,3)
        idx=np.frombuffer(raw,"<u4",count,start+36+n*stride)
        yield (points[idx]+obj["position"]).reshape(-1,3,3)


def collect(src,data):
    model=data["walk_layout"]["building"]
    tri=np.concatenate(list(triangles(src,data)))
    lo,hi=tri[:,:,2].min(1),tri[:,:,2].max(1)
    scale=8
    for key,item in model["source"].items():
        if item["type"]!="level":
            continue
        z=item["z"]
        xy=tri[(lo>z-.18)&(hi<z+.272)&(hi-lo<.047),:,:2]
        a,b=(xy[:,1]-xy[:,0]).T
        c,d=(xy[:,2]-xy[:,0]).T
        xy=xy[np.abs(a*d-b*c)>.004]
        lower=np.floor(xy.min((0,1)))-1
        size=np.int32((np.ceil(xy.max((0,1)))+1-lower)*scale)
        mask=np.zeros(size[::-1],np.uint8)
        for pts in np.int32(np.rint((xy-lower)*scale)):
            cv2.fillConvexPoly(mask,pts,1)
        # Shaft penetrations are derived independently at run time, not baked into a ring.
        for car in model["source"].values():
            if key not in car.get("levels",[]):
                continue
            pts=cv2.boxPoints(((car["x"],car["y"]),(car["width"]+.4,car["depth"]+.4),car["yaw"]))
            cv2.fillConvexPoly(mask,np.int32(np.rint((pts-lower)*scale)),1)
        # Remove seams at module joints and spurious hairline strips from decals.
        kernel=np.ones((5,5),np.uint8)
        mask=cv2.morphologyEx(mask,cv2.MORPH_CLOSE,kernel)
        mask=cv2.morphologyEx(mask,cv2.MORPH_OPEN,kernel)
        found,_=cv2.findContours(mask,cv2.RETR_LIST,cv2.CHAIN_APPROX_SIMPLE)
        rings=[]
        for ring in sorted(found,key=cv2.contourArea,reverse=True):
            if cv2.contourArea(ring)<scale*scale*2:
                break
            points=cv2.approxPolyDP(ring,1.9,True)[:,0,:]/scale+lower
            if len(points)>=3:
                rings.append(points.tolist())
        if not rings:
            raise ValueError(key)
        item["contours"]=rings
        print(key,z,len(rings),sum(map(len,rings)),max(map(len,rings)),np.min(rings[0],0),np.max(rings[0],0),flush=True)


def prepare(src,dest):
    data=json.loads(src.read_text("utf8"))
    layout=data["walk_layout"]
    if data["version"]!=17 or layout["changes"] or layout["building"]["edits"]:
        raise ValueError("Expected an unedited lot 12 reference")
    if src.name!=dest.name or dest.exists() or dest.with_suffix(".walk").exists() or dest.with_suffix(".assets").exists():
        raise ValueError("Keep the filename and use a new destination")
    collect(src,data)
    data["version"]=18
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    args=parser.parse_args()
    prepare(args.source,args.destination)
