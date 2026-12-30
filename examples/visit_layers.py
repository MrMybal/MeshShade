# SPDX-License-Identifier: GPL-3.0-or-later
"""Separate the authored Plan 08 scenery from the editable construction layers."""
import json
import math
import numpy as np
import cv2


def rot(degrees):
    r = math.radians(degrees)
    return np.float32([[math.cos(r),math.sin(r)],[-math.sin(r),math.cos(r)]])


def offset(node):
    x,z,y = node["translation"]
    return np.float32([x,-y,z])


def frame(node):
    _,y,_,w = node["rotation"]
    return rot(2*math.degrees(math.atan2(y,w)))


def subtract(vertices, lo, hi):
    """Clip triangles to the exterior of a box. Keep pieces straddling its boundary."""
    tri = vertices.reshape(-1,3,7)
    a,b = tri[:,:,:3].min(1),tri[:,:,:3].max(1)
    outside = ((a>hi)|(b<lo)).any(1)
    inside = ((a>=lo)&(b<=hi)).all(1)
    keep = [tri[outside].reshape(-1,7)]
    extra = []
    for polygon in tri[~(inside|outside)]:
        for axis,limit,sign in [(j,u,s) for j in range(3) for u,s in ((lo[j],1),(hi[j],-1))]:
            if not len(polygon):
                break
            remain,removed = [],[]
            prev=polygon[-1]
            for pt in polygon:
                a=(prev[axis]-limit)*sign
                b=(pt[axis]-limit)*sign
                if (a<0)!=(b<0):
                    cut=prev+(pt-prev)*(a/(a-b))
                    remain.append(cut)
                    removed.append(cut)
                (remain if b>=0 else removed).append(pt)
                prev=pt
            for j in range(2,len(removed)):
                extra.extend((removed[0],removed[j-1],removed[j]))
            polygon=remain
    if extra:
        keep.append(np.asarray(extra))
    return np.vstack(keep)


def anchors(nav, bindings, items, blobs):
    """Attach destinations to the interior floor under their validated position."""
    selected={}
    for key,indices in bindings.items():
        if not key.startswith("room."):
            continue
        for index in indices:
            part,x,y,z,yaw,_=items[index]
            pts=np.frombuffer(blobs[part],dtype=[("p","<f4",3),("c","u1",4)])["p"].astype(float)
            pts[:,:2]=pts[:,:2]@rot(yaw)
            pts+=[x,y,z]
            tri=pts.reshape(-1,3,3)
            tri=tri[np.ptp(tri[:,:,2],axis=1)<.047]
            if not len(tri):
                continue
            lo,hi=tri.min(axis=(0,1)),tri.max(axis=(0,1))
            for i,place in enumerate(nav["points"]):
                p=np.array(place["at"])
                if np.any((p<lo-.28)|(p>hi+.28)):
                    continue
                floor=tri[(tri[:,:,2].min(1)>p[2]-.18)&(tri[:,:,2].max(1)<p[2]+.272)]
                a=floor[:,:,:2]-p[:2]
                b=np.roll(a,-1,axis=1)
                cross=a[:,:,0]*b[:,:,1]-a[:,:,1]*b[:,:,0]
                inside=((cross>=-1e-5).all(1)|(cross<=1e-5).all(1))&(np.abs(cross.sum(1))>1.e-6)
                if inside.any():
                    score=(float(abs(floor[inside,:,2].mean(1)-p[2]).min()),key)
                    if i not in selected or score<selected[i]:
                        selected[i]=score
    result={}
    for i,(_,owner) in selected.items():
        result.setdefault(owner,[]).append(i)
    print("Attached",len(selected),"destinations")
    return result


class Layers:
    def __init__(self, doc, project, interiors=False):
        plan = json.loads(project.read_text("utf8"))["plan"]
        spec = plan["definition"]
        if spec["version"] != 3 or len(spec["arms"])!=3:
            raise ValueError("Expected a three-arm station")
        self.bindings=plan["bindings"]
        self.nodes={}
        for node in doc["nodes"]:
            self.nodes.setdefault(node["mesh"],[]).append(node)
        self.solid=[]
        self.dynamic={}
        for key in self.bindings:
            if key in ("core.thresholds","core.portals","core.beacons","core.fascia"):
                self.dynamic[key] = [-26] if key=="core.thresholds" else []
                continue
            if key in ("feed","feed.edges","feed.rollers","lift"):
                self.dynamic[key]=[]
                continue
            arm,_,part=key.partition(".")
            if arm not in [a["id"] for a in spec["arms"]]:
                continue
            base=part.split(".")[0]
            if base in ("Tri-T","Tri-L","Hangar-T","Hangar-L"):
                self.dynamic[key]=[(-57 if base.endswith("L") else -54)] if "." not in part or part.endswith(".floor") else []
            elif base in ("Galerie","P3","P4","P5","P6","murT","murL","transfer","south","tableT","tableL",
                          "shift","gallery","lineT","lineL","outbound","ramp","crossT","crossL","receiveT","receiveL"):
                self.dynamic[key]=[]
        if len(self.dynamic)!=191:
            raise ValueError(f"Unexpected binding set ({len(self.dynamic)})")
        self.fixed_levels=[-54,-57,-26]
        self.interiors=interiors

    def separate(self, index, mesh, v):
        name=mesh["name"]
        nodes=self.nodes[index]
        first=nodes[0]
        if name.startswith("Desserte ") and name.split(" / ")[-1] in ("Quai 1","Quai 2","Capot","Enveloppe"):
            return v[:0]
        if name.endswith("/ Fret / Convoyeur"):
            return v[:0]
        # All copies of a shared part use the same local box. Private arm interiors
        # are baked in world axes, so rotate them back into the construction frame.
        basis=frame(first)
        shift=offset(first)
        angle=0
        boxes=[]
        if name.startswith("Coque / Bras_") and name.endswith("_Salle"):
            heavy="lourd" in name
            x0,x1,y,z,t=(351,463,-28.68,-57,-11) if heavy else (221,309,-18.68,-54,-16)
            boxes=[([x0-.45,y-2.2,z-.5],[x1+.45,y+1.6,z+12.02]),
                   ([x0-.45,y-.1,z-.45],[x1+.45,84 if heavy else 78,t+.48])]
        elif name.startswith("Int ") and " / Fret / " in name and name.split(" / ")[-1] in ("Transit","Fret lourd"):
            angle=120*(int(name.split()[1])-1)
            heavy=name.endswith("lourd")
            x0,x1,y,z=(350,466,-28.68,-57) if heavy else (212,310,-18.68,-54)
            boxes=[([x0-.1,-48.1,z-.5],[x1+.1,y+.1,z+.005]),
                   ([x0-.1,y-2.1,z-.01],[x1+.1,y+.25,z+5.9])]
        elif name.startswith("Desserte ") and name.split(" / ")[-1] in ("Convoyeur","Translation"):
            angle=120*(int(name.split()[1])-1)
            boxes=[([5,-40.85,-54.39],[212.1,4.35,-53.8])]
        elif name.startswith("Pont ") and name.endswith(" / Rue / desserte"):
            angle=120*(int(name.split()[1])-1)
            # Keep the maintenance walkway, replace the fixed decorative portals.
            boxes=[([x-6,y-2.6,z-.01],[x+6,y-1.6,z+6]) for x,y,z in
                   ((265,-18.68,-54),(407,-28.68,-57))]
        elif name.startswith("Coque / Portique_"):
            angle=60
            boxes=[([95,-57,-26.02],[152,57,20.45])]
        if boxes:
            m=basis@rot(-angle)
            t=shift.copy()
            t[:2]=shift[:2]@rot(-angle)
            rows=np.column_stack((v["p"],v["c"])).astype(np.float64)
            rows[:,:2]=rows[:,:2]@m
            rows[:,:3]+=t
            if name.startswith("Pont "):
                # Only upright fittings. Do not cut holes in the walkway itself.
                tri=rows.reshape(-1,3,7)
                keep=np.ones(len(tri),bool)
                for lo,hi in boxes:
                    inside=((tri[:,:,:3]>=lo)&(tri[:,:,:3]<=hi)).all(axis=(1,2))
                    keep &= ~inside
                rows=tri[keep].reshape(-1,7)
                boxes=[]
            for lo,hi in boxes:
                rows=subtract(rows,np.array(lo),np.array(hi))
            rows[:,:3]-=t
            rows[:,:2]=rows[:,:2]@m.T
            v=np.empty(len(rows),dtype=v.dtype)
            v["p"]=rows[:,:3]
            v["c"]=np.rint(rows[:,3:]).astype(np.uint8)
        if self.interiors and mesh["extras"]["family"]!="coque":
            return v
        if len(v) and not name.startswith("Cabine mobile / "):
            for node in nodes:
                pos=v["p"].copy()
                pos[:,:2]=pos[:,:2]@frame(node)
                pos+=offset(node)
                low,high=pos[:,2].min(),pos[:,2].max()
                if self.interiors or any(low<z+1.98 and high>z+.285 for z in self.fixed_levels):
                    self.solid.append(pos.reshape(-1,3,3))
        return v

    def prepare(self, header, masks):
        # The editable floor areas no longer contain the baked-in old aperture or slab.
        # Store the permanent obstructions separately so a new floor cannot cover a railing.
        w,h,r,ox,oy=header["grid"]
        def pixel(xy):
            return np.rint((xy+np.array([ox,oy]))*r).astype(np.int32)
        triangles=np.concatenate(self.solid)
        bottom,top=triangles[:,:,2].min(1),triangles[:,:,2].max(1)
        fixed=[]
        if self.interiors:
            self.fixed_levels=header["levels"]
        for z in self.fixed_levels:
            i=header["levels"].index(z)
            mask=np.unpackbits(np.frombuffer(masks[i],np.uint8),bitorder="little").reshape(h,w)
            cuts={-54:[(212,-48,310,-18.48),(221,-18.7,309,77.52)],
                  -57:[(350,-48,466,-28.48),(351,-28.7,463,83.52)],
                  -26:[(90,-57,152,57)]}
            for a in range(0,360,120):
                for x,y,u,v in cuts.get(z,[]):
                    points=np.float32([[x,y],[u,y],[u,v],[x,v]])@rot(a+(60 if z==-26 else 0))
                    cv2.fillConvexPoly(mask,pixel(points),0)
            if self.interiors:
                # Only the hull is permanent. Each deck, partition and furniture
                # instance contributes its own support/obstruction in the app.
                mask.fill(0)
                for face in pixel(triangles[(bottom>z-.18)&(top<z+.272)&(top-bottom<.047),:,:2]):
                    cv2.fillConvexPoly(mask,face,1)
            lo,hi=z+.285,z+1.98
            tri=triangles[(bottom<hi)&(top>lo)]
            ends=np.roll(tri,-1,axis=1)
            dz=ends[:,:,2]-tri[:,:,2]
            coords=[tri[:,:,:2]]
            valid=[(tri[:,:,2]>=lo)&(tri[:,:,2]<=hi)]
            for cut in (lo,hi):
                f=(cut-tri[:,:,2])/np.where(dz!=0,dz,1)
                coords.append(tri[:,:,:2]+(ends[:,:,:2]-tri[:,:,:2])*f[:,:,None])
                valid.append((dz!=0)&(f>=0)&(f<=1))
            barriers=np.zeros_like(mask)
            for pts,ok in zip(pixel(np.hstack(coords)),np.hstack(valid)):
                if ok.any():
                    cv2.fillConvexPoly(barriers,cv2.convexHull(pts[ok]),1)
            barriers=cv2.dilate(barriers,np.ones((3,3),np.uint8))
            if self.interiors:
                # Even a tile never touched by a placement must start with the
                # same static mask as one vacated by a later edit.
                mask &= ~barriers
            fixed.append(np.packbits(barriers,bitorder="little").tobytes())
            masks[i]=np.packbits(mask,bitorder="little").tobytes()
        # The nine fixed collar panels at the start of these batches have their
        # own detailed counterparts with pedestrian openings in the Plan 08 shell.
        header["layers"]=dict(components=self.dynamic,required=sorted(self.bindings),fixed=self.fixed_levels,
                              triangles={"core.portals":[9*12,6*12],"core.beacons":[9*12,15*12],
                                         "core.fascia":[0,6*12]})
        return fixed
