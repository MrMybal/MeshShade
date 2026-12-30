# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare hull obstacles on the original passage axes and widths in all three arms."""
import argparse
from pathlib import Path
import sys
import json
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
from build_sanitation import read_walk,rot
import numpy as np


def compare(source,target):
    def grid(path):
        world,_,fixed,meshes=read_walk(path)
        del meshes
        w,h,r,ox,oy=world['grid']
        def occupied(z,probe):
            a=fixed[world['layers']['fixed'].index(z)]
            u,v=np.rint((probe+np.array([ox,oy]))*r).astype(int).T
            offset=v*w+u
            return (np.frombuffer(a,'u1')[offset//8]>>(offset%8))&1
        return occupied
    old,new=map(grid,(source,target))
    result=[]
    for role,z,x1,x2,y,width,offset in [
            ('gallery',-40,0,170,0,5.7,0),
            ('upper bridge',26,5,114,0,3.8,0),
            ('hall',-26,92,107,10,2.1,0),
            ('portico',-26,96,151,0,49,60),
            ('transit',-54,222,308,-18.68,1,0),
            ('freight',-57,352,462,-28.68,1,0)]:
        for arm in range(3):
            x=np.arange(x1,x2+.01,.25)
            y1=np.arange(y-width,y+width,.25)
            pts=np.stack(np.meshgrid(x,y1),axis=-1).reshape(-1,2)@rot(offset+120*arm)
            u=old(z,pts)
            v=new(z,pts)
            line=np.column_stack((x,x*0+y))@rot(offset+120*arm)
            oldline=old(z,line)
            newline=new(z,line)
            result.append(dict(zone=role,arm=arm+1,z=z,x=[x1,x2],y=y,width=width*2,samples=len(u),before=int(u.sum()),after=int(v.sum()),added=int(((v==1)&(u==0)).sum()),axis_before=int(oldline.sum()),axis_after=int(newline.sum())))
    assert all(v["after"]==v["before"]==0 for v in result)
    return result


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("target",type=Path)
    args=parser.parse_args()
    print(json.dumps(compare(args.source,args.target),indent=2))
