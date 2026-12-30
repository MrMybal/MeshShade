# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a separate, editable assembly from a Plan 08 visit and its construction records."""
from pathlib import Path
from collections import defaultdict, Counter
import argparse
import hashlib
import gzip
import json
import shutil
import struct
import numpy as np
from visit_layers import Layers, rot

PACKED=np.dtype([("p","<f4",3),("c","u1",4)])


def decode(shape):
    x=np.frombuffer(bytes.fromhex(shape['points']),'<f4').reshape(-1,3).astype(float)
    q=np.frombuffer(bytes.fromhex(shape['corners']),'<u2').reshape(-1,3).astype(int)
    return x,q


def edges(face):
    a,b,c=face
    return ((a,b),(b,c),(c,a))


def normals(x,q):
    a,b,c=x[np.asarray(q)].transpose(1,0,2)
    return np.cross(b-a,c-a)


def fix_plate(q):
    # The two fans closing a curved quadrilateral were triangulated on
    # opposite diagonals. Match the back diagonal to the front one.
    a,b,c=q[-2]
    d=q[-1,2]
    assert tuple(q[-1,:2])==(a,c)
    q[-2:]=[[a,b,d],[b,c,d]]


def perimeter(rows):
    links=defaultdict(list)
    for i,face in enumerate(rows):
        for a,b in edges(face):
            links[min(a,b),max(a,b)].append((i,a,b))
    return links



def stitch(x,faces,ids):
    """Align T-junctions created when the clipper cuts two sides independently."""
    rows=faces.tolist()
    owners=list(ids)
    for _ in range(128):
        order=defaultdict(list)
        for group in perimeter(rows).values():
            if len(group)!=1:continue
            i,a,b=group[0]
            order[a].append((i,b))
            order[b].append((i,a))
        changed=False
        for a,pairs in order.items():
            if len(pairs)!=2:continue
            (i,b),(j,c)=pairs
            p=x[b]-x[a]
            v=x[c]-x[a]
            if p@v<=0:continue
            if p@p<v@v:
                p,v=v,p
                i,j,b,c=j,i,c,b
            if np.linalg.norm(np.cross(p,v))>.000012*np.linalg.norm(p):continue
            if np.linalg.norm(x[b]-x[c])<.000012:
                rows=[[b if t==c else t for t in f] for f in rows]
            else:
                u,w=next((u,w) for u,w in edges(rows[i]) if {u,w}=={a,b})
                z=next(t for t in rows[i] if t not in (u,w))
                assert z!=c
                rows[i]=[u,c,z]
                rows.append([c,w,z])
                owners.append(owners[i])
            changed=True
            break
        if not changed:
            return np.asarray(rows),owners
    raise ValueError("Non-convergent boundary")



def portal_prism(x,q,groups,log):
    # The portal's box subtraction ends exactly at x=152 m. In the 60 degree
    # local frame float rounding left a second 0.3 mm wall and tiny flaps.
    # Trace the two L sections from the design cut, then extrude across Y.
    log['portal_sections']=[]
    for tag in (0,5,6):
        group=groups[tag]
        pts=x[q[group]].reshape(-1,3)
        low=pts.min(0)
        high=pts.max(0)
        assert abs(low[0]-14.0666)<.001 and abs(high[0]-76)<.001
        left=round(low[0],4)
        right=round(high[0])
        entry=19.
        a,b=low[2],high[2]
        if tag==0:
            section=[(left,a),(right,a),(right,-23.52),(entry,-23.52),(entry,b),(left,b)]
            cap=[[0,1,2],[0,2,3],[0,3,4],[0,4,5]]
        else:
            section=[(left,a),(entry,a),(entry,22.95),(right,22.95),(right,b),(left,b)]
            cap=[[0,1,2],[0,2,5],[2,3,4],[2,4,5]]
        verts=[[u,y,z] for y in (round(low[1]),round(high[1])) for u,z in section]
        sides=[]
        for i in range(6):
            j=(i+1)%6
            # The original subtraction removed the return across the flight
            # opening. Retain the actual side profile, never a slab across it.
            if i in ((2,3) if tag==0 else (1,2)):continue
            sides.extend([[i,i+6,j+6],[i,j+6,j]])
        tris=cap+[[c+6,b+6,a+6] for a,b,c in cap]+sides
        q[group[:len(tris)]]=np.array(tris)+len(x)
        x=np.vstack((x,verts))
        q[group[len(tris):]]=0
        log['portal_sections'].append(dict(part=tag,source=group,section=section))
    return x


def rebuild(model,info,log):
    x,q=decode(model)
    slots=np.repeat(np.arange(len(model['counts'])),np.asarray(model['counts'])//3)
    tags=np.frombuffer(bytes.fromhex(info["indices"]),'<u2').astype(int)
    groups=defaultdict(list)
    for i,tag in enumerate(tags.tolist()):groups[tag].append(i)
    assert len(tags)==len(q)
    if info['name']=='Portique_Plancher':
        x=portal_prism(x,q,groups,log)
    # Collapse sub-millimetre trim edges only inside a single cut shell.
    log['collapsed_edges']=[]
    for tag,group in groups.items():
        if info["parts"][tag][0]!='shell':continue
        region=q[group]
        for a,b in perimeter(region.tolist()):
            if a!=b and np.linalg.norm(x[a]-x[b])<.001:
                region[region==b]=a
                log['collapsed_edges'].append([tag,a,b])
        q[group]=region
    n=normals(x,q)
    area=np.linalg.norm(n,axis=1)
    diameter=np.maximum.reduce([np.linalg.norm(x[q[:,i]]-x[q[:,i-1]],axis=1) for i in range(3)])
    # Float32 remnants of two successive rectangular cuts. A sliver narrower
    # than 0.05 mm is below the reliable precision at station scale.
    remove=set(np.where((area<1.e-10)|(area<diameter*.00005))[0].tolist())
    scrap={i for r in log.get('portal_sections',[]) for i in r['source'][16:]}
    log['degenerate']=sorted(remove-scrap)
    # Opposed internal caps, including copies fanned on different diagonals.
    # Stacked sections of the core have opposite covers at the same
    # elevation. Their tessellation can differ after the passage cuts.
    # Retain one common bearing surface for pedestrian support.
    if info["name"]=="Centre_Fond_du_noyau":
        for z in (-2.8,5.2,14.2,17.2):
            plane=np.max(np.abs(x[q,2]-z),axis=1)<.00001
            assert np.any(plane) and abs(n[plane,2].sum())<.05
            remove.update(np.flatnonzero(plane & (n[:,2]<0)).tolist())
    caps={}
    for tag,group in groups.items():
        kind=info['parts'][tag][0]
        if kind!='cut' or remove.intersection(group):continue
        key=tuple(np.unique(q[group]))
        if key in caps:
            other=caps[key]
            if n[group].sum(0)@n[other].sum(0)<0:
                remove.update(group)
        else:caps[key]=group
    seen={}
    for i,face in enumerate(q.tolist()):
        if i in remove:continue
        key=tuple(sorted(face))
        if key in seen and n[i]@n[seen[key]]<0:remove.add(i)
        else:seen[key]=i
    log['internal_caps']=sorted(remove-scrap-set(log['degenerate']))
    log['rectified']=[]
    solids=[]
    sheets=[]
    for tag,group in groups.items():
        kind,line=info['parts'][tag]
        ids=[i for i in group if i not in remove]
        if not ids:continue
        faces=q[ids]
        if kind=='tile' and len(ids)==20:
            # Compare the signed distance between the diagonals along the
            # extrusion direction. A reversal means the two lids cross.
            a,b,c=faces[-2]
            d=faces[-1,2]
            base=x[faces[:8,0][::2]]
            outer=x[faces[9:16:2,2]]
            normal=(outer-base).mean(0)
            k=normal/np.linalg.norm(normal)
            _,p1,_,p3=base
            mat=np.stack((p1-p3,outer[0]-outer[2],k),axis=1)
            u,v,gap=np.linalg.solve(mat,outer[0]-p3)
            if 0<u<1 and 0<v<1 and gap<=0:
                fix_plate(faces)
                q[ids]=faces
                log['rectified'].append(dict(part=tag,reason='crossed_shell',faces=ids[-2:]))
        if kind=='panel' and len(ids)==2 and n[ids[0]]@n[ids[1]]<0:
            # A section whose two spans were emitted in opposite order.
            a,b,c=faces[0]
            assert tuple(faces[1,:2])==(a,c)
            d=faces[1,2]
            faces[0]=[a,b,d]
            faces[1]=[a,d,c]
            q[ids]=faces
            log['rectified'].append(dict(part=tag,reason='folded_panel',faces=ids))
        border=perimeter(faces.tolist())
        if all(len(side)==2 for side in border.values()):
            assert all(i!=j for (i,j) in border)
            assert all(a[1]==b[2] for a,b in border.values())
            vol=np.sum(normals(x,faces)*(x[faces[:,0]]-x[faces[0,0]]))/6
            assert abs(vol)>1.e-10,(info['name'],tag)
            if vol<0:q[ids]=faces[:,::-1]
            solids.append(ids)
        else:
            sheets.extend(ids)
    # Clipping may leave a vertex against the middle of its neighbour's
    # edge. Split that edge inside the same construction body before tracing
    # the rim. Only collinear points from its own trim can be used.
    source_ids=np.arange(len(q))
    for tag in sorted({tags[i] for i in sheets}):
        if info['parts'][tag][0] not in ('shell','cut'):continue
        region=[i for i in groups[tag] if i not in remove]
        for _ in range(128):
            links=perimeter(q[region].tolist())
            rim=[s[0] for s in links.values() if len(s)==1]
            corners=sorted({a for _,a,b in rim}|{b for _,a,b in rim})
            for t,a,b in rim:
                axis=x[b]-x[a]
                d=x[corners]-x[a]
                u=d@axis/(axis@axis)
                on=(u>1.e-6)&(u<1-1.e-6)&(np.linalg.norm(d-u[:,None]*axis,axis=1)<.000012)
                if not on.any():continue
                k=corners[np.flatnonzero(on)[0]]
                index=region[t]
                c=next(i for i in q[index] if i not in (a,b))
                if c==k:continue
                q[index]=[a,k,c]
                region.append(len(q))
                sheets.append(len(q))
                q=np.vstack((q,[k,b,c]))
                tags=np.append(tags,tag)
                source_ids=np.append(source_ids,source_ids[index])
                slots=np.append(slots,slots[index])
                break
            else:break
        else:raise ValueError('Too many edge splits')
    # Separate independent manufactured bodies even at coincident corners.
    # Join contiguous, nearly coplanar sheets before adding a backing. Do not
    # bridge a void, a junction of three sheets or a crease.
    n=normals(x,q)
    n/=np.maximum(np.linalg.norm(n,axis=1)[:,None],1.e-20)
    links=perimeter(q[sheets].tolist())
    adj=defaultdict(list)
    for sides in links.values():
        if len(sides)!=2:continue
        (i,a,b),(j,c,d)=sides
        i,j=sheets[i],sheets[j]
        if tags[i]==tags[j] and a==d:
            adj[i].append(j)
            adj[j].append(i)
        elif slots[i]==slots[j] and info['parts'][tags[i]][0]!='shell' and info['parts'][tags[j]][0]!='shell' and abs(n[i]@n[j])>.985 and (a==d)==(n[i]@n[j]>0):
            adj[i].append(j)
            adj[j].append(i)
    patches=[]
    used=set()
    for i in sheets:
        if i in used:continue
        pending=[i]
        used.add(i)
        for j in pending:
            for k in adj[j]:
                if k not in used and (tags[i]==tags[k] or abs(n[i]@n[k])>.92):
                    pending.append(k)
                    used.add(k)
        patches.append(pending)

    # Thin floor markings stop short of the radial inlays 2 mm below.
    thickness=.0005 if info['name']=='Centre_Volume_commun_Pont' else .002
    log["backing_m"]=thickness
    points=x.tolist()
    owner={}
    extras=[]
    keep=np.ones(len(q),bool)
    keep[list(remove)]=False
    body=np.full(len(q),-1)
    manifest=[]
    for serial,ids in enumerate(solids+patches):
        skin=serial>=len(solids)
        vertices=np.unique(q[ids]).tolist()
        local={}
        for i in vertices:
            if i not in owner:
                local[i]=i
                owner[i]=serial
            else:
                local[i]=len(points)
                points.append(points[i])
        faces=q[ids].copy()
        if skin:
            direction=n[ids[0]]
            flip=n[ids]@direction<0
            folded=info['parts'][tags[ids[0]]][0]=='shell'
            if not folded:faces[flip]=faces[flip,::-1]
            faces,parents=stitch(x,faces,ids)
            normal=normals(x,faces).sum(0)
            miters=defaultdict(list)
            if folded:
                for t,parent in zip(faces.tolist(),parents):
                    for i in t:miters[i].append(n[parent])
            else:normal/=np.linalg.norm(normal)
            # Back the actual skin. All rims get a narrow return, including
            # door jambs, instead of capping the aperture across its span.
            back={}
            for i in vertices:
                back[i]=len(points)
                if folded and i in miters:
                    normals_i=np.asarray(miters[i])
                    normal=np.linalg.lstsq(normals_i,np.ones(len(normals_i)),rcond=.01)[0]
                    normal/=max(1.,np.linalg.norm(normal)/2.)
                points.append((x[i]-thickness*normal).tolist())
            for i,(a,b,c) in zip(parents,faces.tolist()):
                extras.append((i,[back[c],back[b],back[a]],serial))
            for sides in perimeter(faces.tolist()).values():
                if len(sides)==2:
                    assert sides[0][1]==sides[1][2],(info['name'],serial,sides)
                    continue
                assert len(sides)==1,(info['name'],serial,sides)
                j,a,b=sides[0]
                extras.append((parents[j],[local[b],local[a],back[a]],serial))
                extras.append((parents[j],[local[b],back[a],back[b]],serial))
        mapped=[[local[a],local[b],local[c]] for a,b,c in faces.tolist()]
        q[ids]=mapped[:len(ids)]
        if skin:
            extras.extend((i,t,serial) for i,t in zip(parents[len(ids):],mapped[len(ids):]))
        body[ids]=serial
        manifest.append(dict(mode='sheet' if skin else 'solid',sources=sorted(set(tags[ids].tolist()))))
    faces=q[keep].tolist()
    origins=np.flatnonzero(keep).tolist()
    parts=body[keep].tolist()
    for index,f,s in extras:
        faces.append(f)
        origins.append(index)
        parts.append(s)
    origins=np.array(origins)
    order=slots[origins].argsort(kind='stable')
    origins=origins[order]
    origins=source_ids[origins]
    parts=np.array(parts)[order]
    faces=np.array(faces)[order]
    points=np.float32(points)
    live=np.unique(faces)
    xyz=points[live]
    assert len(live)<65536 and len(q)<65536 and max(parts)<65536
    idx=np.searchsorted(live,faces)
    assert (parts>=0).all()
    counts=3*np.bincount(slots[origins],minlength=len(model['counts']))
    assert counts.min()>0
    log.update(before=len(model["corners"])//12,after=len(faces),solids=len(solids),sheets=len(patches),bodies=manifest,
               source_faces=origins.astype('<u2').tobytes().hex(),body=parts.astype('<u2').tobytes().hex())
    result=dict(points=xyz.astype('<f4').tobytes().hex(),corners=idx.astype('<u2').tobytes().hex(),
                counts=counts.tolist(),bodies=log['body'])
    return result,origins

def validate(shape):
    x,q=decode(shape)
    bodies=np.frombuffer(bytes.fromhex(shape['bodies']),'<u2')
    faces=Counter(tuple(sorted(face)) for face in q.tolist())
    assert max(faces.values())==1
    links=perimeter(q.tolist())
    assert all(len(s)==2 and s[0][1]==s[1][2] and bodies[s[0][0]]==bodies[s[1][0]] for s in links.values())
    first=np.unique(bodies,return_index=True)[1]
    origin=x[q[first,0]][bodies]
    vol=np.bincount(bodies,weights=(normals(x,q)*(x[q[:,0]]-origin)).sum(axis=1)/6)
    assert vol.min()>0
    return vol


def read_walk(src):
    with src.open("rb") as f:
        magic,n=struct.unpack('<8sI',f.read(12))
        if magic!=b'MSWALK03': raise ValueError('Expected a layered visit')
        world=json.loads(f.read(n))
        w,h,*_=world["grid"]
        masks=[f.read(w*h//8) for _ in world['levels']]
        fixed=[f.read(w*h//8) for _ in world['layers']['fixed']]
        meshes=[np.fromfile(f,dtype=PACKED,count=n) for n in world["meshes"]]
        assert not f.read(1)
    return world,masks,fixed,meshes


def update_walk(src,dest,env,models,logs,report):
    world,masks,fixed,meshes=read_walk(src)
    layers=Layers.__new__(Layers)
    layers.solid=[]
    layers.interiors=True
    layers.dynamic=world['layers']['components']
    layers.bindings=world['layers']['required']
    assigned={}
    for v in env['source'].values():
        if v['kind']!='hull':continue
        model=v['model']
        xy,faces=decode(models[model])
        corners=xy[faces.ravel()]
        indices=np.frombuffer(bytes.fromhex(logs[model]['source_faces']),'<u2').astype(int)
        old,ref=decode(env['models'][model])
        start=prior=0
        for slot,part in enumerate(v['parts']):
            index,x,y,z,yaw,_=world['instances'][part]
            stop=start+models[model]['counts'][slot]
            end=prior+env['models'][model]['counts'][slot]
            if index not in assigned:
                assert np.array_equal(old[ref.ravel()[prior:end]],meshes[index]['p'])
                m=np.empty(stop-start,PACKED)
                m['p']=corners[start:stop]
                ids=indices[start//3:stop//3]-prior//3
                assert ids.min()>=0 and ids.max()<len(meshes[index])//3
                col=meshes[index]['c'].reshape(-1,3,4)
                assert np.all(col[:,0]==col[:,1]) and np.all(col[:,1]==col[:,2])
                m['c']=np.repeat(col[ids,0],3,axis=0)
                meshes[index]=m
                world['meshes'][index]=len(m)
                assigned[index]=(model,slot)
            assert assigned[index]==(model,slot)
            pts=meshes[index]['p'].copy()
            pts[:,:2]=pts[:,:2]@rot(yaw)
            pts+=[x,y,z]
            layers.solid.append(pts.reshape(-1,3,3))
            start,prior=stop,end
    prev=list(masks)
    header=dict(world)
    barriers=layers.prepare(header,masks)
    def delta(a,b):
        return int(np.unpackbits(np.frombuffer(a,'u1')^np.frombuffer(b,'u1')).sum())
    report['masks']=[dict(z=z,support=delta(masks[i],prev[i]),barrier=delta(barriers[i],fixed[i]))
                     for i,z in enumerate(world['levels'])]
    report['triangles']=sum(len(p) for p in layers.solid)
    data=json.dumps(world,ensure_ascii=False,separators=(',',':'),allow_nan=False).encode()
    with dest.open('wb') as f:
        f.write(struct.pack("<8sI",b"MSWALK03",len(data)))
        f.write(data)
        for block in masks+barriers+meshes:f.write(block)

def prepare(src,recipe,dest):
    if not __debug__:
        raise RuntimeError("Run with geometry assertions enabled")
    with gzip.open(recipe,'rt',encoding='utf8') as stream:
        plan=json.load(stream)
    if src.name!=dest.name or any(p.exists() for p in (dest,dest.with_suffix(".walk"),dest.with_suffix(".assets"))):
        raise ValueError("Keep the filename and choose a new destination")
    if (hashlib.sha256(src.read_bytes()).hexdigest()!=plan['source_sha256'] or
            hashlib.sha256(src.with_suffix(".walk").read_bytes()).hexdigest()!=plan['walk_sha256']):
        raise ValueError("Use the unchanged lot 18 master and its paired visit. Do not discard custom edits.")
    doc=json.loads(src.read_text('utf8'))
    env=doc['walk_layout']['building']['envelope']
    assert doc['version']==23 and not env['edits'] and set(env['models'])==set(plan['trace'])
    report=dict(models=len(env['models']),bodies=0,minimum_volume_m3=1.e99)
    logs={}
    models={}
    for key,info in plan['trace'].items():
        log=logs[key]={}
        shape,_=rebuild(env['models'][key],info,log)
        volumes=validate(shape)
        report['minimum_volume_m3']=min(report['minimum_volume_m3'],float(volumes.min()))
        report['bodies']+=len(volumes)
        shape['contacts']=plan['contacts'][key]
        models[key]=shape
    dest.parent.mkdir(parents=True,exist_ok=True)
    update_walk(src.with_suffix(".walk"),dest.with_suffix(".walk"),env,models,logs,report)
    report['placed_bodies']=sum(len(logs[item['model']]['bodies']) for item in env['source'].values() if item['kind']=='hull')
    doc['version']=24
    env['models']=models
    env['connections']=plan['connections']
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(doc,ensure_ascii=False,separators=(',',':'),allow_nan=False),'utf8')
    return report


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('recipe',type=Path)
    parser.add_argument('destination',type=Path)
    args=parser.parse_args()
    print(json.dumps(prepare(args.source,args.recipe,args.destination),indent=2))
