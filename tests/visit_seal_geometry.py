# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent reference check. Close nine rims in memory and clip the lining
against the Plan 08 clearances, with no voxel sampling or temporary caps in play."""
from collections import defaultdict
from pathlib import Path
import argparse
import json
from math import cos, radians, sin
import numpy as np


def intersects(tri,lo,hi):
    polygon=list(tri)
    for k in range(3):
        for plane,sign in ((lo[k],1),(hi[k],-1)):
            out=[]
            for a,b in zip(polygon,polygon[1:]+polygon[:1]):
                r,s=sign*(a[k]-plane),sign*(b[k]-plane)
                if r>=0:
                    out.append(a)
                if r*s<0:
                    out.append(a+(b-a)*r/(r-s))
            polygon=out
    return bool(polygon)


def check(project):
    env=json.loads(project.read_text("utf8"))["walk_layout"]["building"]["envelope"]
    data=env["seal"]
    assert not env["edits"] and all(env["source"][f[0]]["lining"]=="sealed" for f in data["faces"])
    pts=np.array(data["points"],dtype=np.float32).astype(float)
    assert len(set(map(tuple,pts)))==len(pts)
    graph=defaultdict(set)
    edges={}
    for owner,*f in data["faces"]:
        for a,b in zip(f,f[1:]+f[:1]):
            assert a!=b and (a,b) not in edges
            edges[a,b]=owner
            graph[a].add(b)
            graph[b].add(a)
    seen=set()
    todo=[0]
    while todo:
        a=todo.pop()
        if a not in seen:
            seen.add(a)
            todo.extend(graph[a]-seen)
    assert len(seen)==len(pts)
    borders={tuple(sorted((a,b))) for a,b in edges if (b,a) not in edges}
    assert sorted(len(loop) for _,loop in data["ports"])==[6]*3+[8]*6
    assert borders=={tuple(sorted((a,b))) for _,loop in data["ports"] for a,b in zip(loop,loop[1:]+loop[:1])}
    joints=sum(a<b and (b,a) in edges and k!=edges[b,a] for (a,b),k in edges.items())
    chi=len(pts)-(len(edges)+len(borders))//2+len(data["faces"])+len(data["ports"])
    assert chi==2
    report=dict(vertices=len(pts),triangles=len(data["faces"]),joint_edges=joints,
                intentional_edges=len(borders),components=1,capped_euler=chi,clearances=[])
    tri=pts[np.array([f[1:] for f in data["faces"]])]
    for arm in range(3):
        for name,z,x1,x2,y,w,angle in [
                ("gallery",-40,0,170,0,5.7,0),("bridge",26,5,114,0,3.8,0),
                ("hall",-26,92,107,10,2.1,0),("portico",-26,96,151,0,49,60),
                ("transit",-54,222,308,-18.68,1,0),("freight",-57,352,462,-28.68,1,0),
                ("transit air",None,0,0,0,0,0),("freight air",None,0,0,0,0,0),
                ("portico air",None,0,0,0,0,60)]:
            a=radians(angle+120*arm)
            local=tri@np.array([[cos(a),-sin(a),0],[sin(a),cos(a),0],[0,0,1]])
            lo,hi=([x1,y-w,z+.285],[x2,y+w,z+1.98]) if z is not None else {
                "transit air":([221,70,-52],[309,98,-16]),
                "freight air":([351,76,-55],[463,104,-11]),
                "portico air":([126,-46,-24],[166,46,16])}[name]
            possible=((local.max(1)>=lo)&(local.min(1)<=hi)).all(axis=1)
            hits=sum(intersects(row,lo,hi) for row in local[possible])
            assert not hits,(name,arm,hits)
            report["clearances"].append(dict(name=name,arm=arm+1,lo=lo,hi=hi,intersections=hits))
    return report


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("project",type=Path)
    cli.add_argument("report",type=Path)
    args=cli.parse_args()
    result=check(args.project)
    args.report.write_text(json.dumps(result,indent=2),"utf8")
    print(result["joint_edges"],len(result["clearances"]))
