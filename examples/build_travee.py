# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a V7 scale prototype, exercise it, export local FBX/UCX + GLB, and read it back."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_sdk import Client
from travee_modules import modules, Module


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    path.write_text(json.dumps(data,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")


def reference():
    station = read(Path(__file__).with_name("confluence.plan.json"))
    drawing = read(Path(__file__).with_name("transit.plan.json"))
    spec = {v["id"]:v for entries in station["template"].values() if isinstance(entries,list)
            for v in entries if isinstance(v,dict) and "id" in v}
    wall,gate = spec["murT"],spec["porteT"]
    origin = [spec["gateT"]["x"],spec["gateT"]["y"],spec["transit"]["elevation"]]
    load = spec["p20"]
    # Each fabricated part is dimensioned for this revision. Reject a stale fabrication kit.
    require(station["version"]==3 and station["template"]["unit"]=="m" and
            station["template"]["up"]=="Z" and origin==[265,-18.68,-54] and
            any(a["id"]=="escale" and a["yaw_deg"]==0 and not a["overrides"] for a in station["arms"]),origin)
    require(gate["host"]==wall["id"] and wall["start_xy"][0]+gate["center_from_start"]==origin[0]
            and wall["start_xy"][1]==wall["end_xy"][1]==origin[1] and wall["thickness"]==.4
            and wall["height"]==12 and gate["sill"]==0 and gate["open"],gate)
    a,b = drawing["routes"][0]["points"]
    for node,xyz in zip(("tableT","dropT"),(a,b)):
        require(xyz==[spec[node]["x"],spec[node]["y"],origin[2]] and xyz[0]==origin[0],xyz)
    require([a[1],b[1]]==[-36.5,-12.68] and spec["crossT"]["width"]==spec["receiveT"]["width"]==7.9
            and spec["dropT"]["extension"]==2.2 and load["roller"]==.10,load)
    opening = drawing["openings"][0]
    require(drawing["walls"][0]["start_xy"]==[257,origin[1]] and drawing["walls"][0]["end_xy"]==[273,origin[1]]
            and opening["width"]==gate["width"]==10 and opening["height"]==gate["height"]==5.4 and
            all(load[k]==v for k,v in drawing["loads"][0].items()),opening)
    return dict(plan_version=3,revision="Varenne Confluence V7",arm="escale",bay="w17",gate="escale.porteT",
                world_origin_m=origin,route_y_m=[round(v[1]-origin[1],5) for v in (a,b)],
                width_m=gate["width"],height_m=gate["height"],load=load)


def place(c,p):
    if not p.positions:
        return None
    obj = c.invoke("mesh.create",**p.mesh())
    i = obj["id"]
    for socket in p.sockets:
        c.socket(i,**socket)
    if p.repeat:
        c.invoke("mesh.array",id=i,**p.repeat)
    return i


def objects(c):
    return {o["name"]:o for o in c.invoke("scene.inspect")["objects"]}


def sweep(c,a,b,size,**options):
    return c.invoke("plan.sweep_box",start=a,end=b,size=size,**options)


def pass_load(c,ref,x=0):
    load = ref["load"]
    z0,z1 = load["clearance_z"]
    a,b = [[x,y,(z0+z1)/2] for y in ref["route_y_m"]]
    return sweep(c,a,b,[*map(lambda h:2*h,load["clearance_half_xy"]),z1-z0])


def check(c,ref):
    obs = objects(c)
    load = ref["load"]
    def distance(to):
        r=sweep(c,[0,0,2],to,[.0001]*3)
        require(not r["clear"],r)
        return round(r["distance_m"]+.00005,5)
    left,right,head = distance([-7,0,2]),distance([7,0,2]),2+distance([0,0,7])
    require(abs(left-ref["width_m"]/2)<.0001 and abs(right-left)<.0001 and
            abs(head-ref["height_m"])<.0001,(left,right,head))
    nominal = pass_load(c,ref)
    require(nominal["clear"],nominal)
    # A millimetre of separation distinguishes prescribed roller contact from a blockage.
    low=load["roller"]+.001
    def track(x,z0,h,xy):
        a,b = [[x,y,z0+h/2] for y in ref["route_y_m"]]
        r=sweep(c,a,b,[*xy,h])
        require(r["clear"],r)
        return round(r["distance_m"],5)
    pallet=track(0,low,load["deck"],load["size_xy"])
    cargo=track(0,load["roller"]+load["deck"],load["cargo"][2],load["cargo"][:2])
    walk=track(4.5,.012,1.92,[.84,.84])
    # Test the entire usable rectangle in depth too, including the trim and the raised leaf.
    aperture=sweep(c,[0,-1,2.755],[0,1,2.755],[9.998,.01,5.288])
    require(aperture["clear"],aperture)
    blocked=[]
    for sign,side in [(-1,"Ouest"),(1,"Est")]:
        r=pass_load(c,ref,1.64*sign)
        require(not r["clear"] and r["hit"]["name"]=="SM_T17_"+side,r)
        blocked.append(r["hit"]["name"])
    door=obs["SM_T17_Rideau"]
    a=door["position"]
    b=[a[0],a[1],a[2]-5.41]
    stroke=sweep(c,[a[0],a[1],a[2]+2.64],[b[0],b[1],b[2]+2.64],[9.96,.16,5.28],ignore=door["id"])
    require(stroke["clear"],stroke)
    try:
        c.invoke("object.transform",id=door["id"],position=b)
        stop=pass_load(c,ref)
        require(not stop["clear"] and stop["hit"]["id"]==door["id"],stop)
    finally:
        c.invoke("object.transform",id=door["id"],position=a)
    require(pass_load(c,ref)["clear"],"Leaf did not reopen")
    return dict(width_m=left+right,height_m=round(head,5),left_m=left,right_m=right,
                lateral_margin_m=round(min(left,right)-load["clearance_half_xy"][0],5),
                upper_margin_m=round(head-load["clearance_z"][1],5),freight_m=round(nominal["distance_m"],5),
                pallet_m=pallet,container_m=cargo,walk_box_m=walk,stroke_m=round(stroke["distance_m"],5),
                closed_hit=stop["hit"]["name"],offset_hits=blocked)


def view(c, target=(0,0,3.98), yaw=-1.38, pitch=.106, distance=22):
    c.invoke("view.set",workspace="architecture",target=target,yaw=yaw,pitch=pitch,distance=distance)


def save(c,root,name):
    path=str(root/(name+".meshshade"))
    before=objects(c)
    c.invoke("scene.save",path=path,binary=True)
    c.invoke("scene.open",path=path)
    after=objects(c)
    for k,obj in before.items():
        require(all(obj.get(f)==after[k].get(f) for f in
                    ("id","position","triangles","sockets","material","extra_materials","array_count")),k)


def make(c,root,parts,ref):
    ids={}
    report={}
    for collision,label in [(True,"Collisions"),(False,"Conception")]:
        c.invoke("scene.new",reset_history=True)
        for p in parts:
            ids[p.name]=place(c,p.proxy(collision))
        view(c,yaw=-1.98,distance=26)
        save(c,root,label)
        report[label]=check(c,ref)
        if not collision:
            design=ids.copy()
        else:
            hulls=ids.copy()
    # Actual substitutions in a complete bay, retaining neighbours and every other obstruction.
    report["substitutions"]=[]
    for p in parts:
        if ids[p.name]:
            c.invoke("object.remove",id=ids[p.name])
        ids[p.name]=place(c,p)
        r=pass_load(c,ref)
        require(r["clear"],(p.name,r))
        report["substitutions"].append(dict(module=p.name,clear=True))
    c.invoke("object.select",id=ids["SM_T17_Rideau"])
    view(c)
    save(c,root,"Travee-17")
    report["Travee-17"]=check(c,ref)
    obs=objects(c)
    records=[]
    for p in parts:
        o=obs[p.name]
        records.append(dict(name=p.name,id=ids[p.name],design_id=design[p.name],collision_id=hulls[p.name],
                            source=p.source,variant="Escale.Transit",pivot_m=p.pivot,motion=p.motion,
                            array=p.repeat,sockets=o.get("sockets",[]),ucx=p.boxes,materials=p.materials,
                            triangles=o["triangles"],bounds_m=[o["measure"]["min"],o["measure"]["max"]]))
    return records,report


def export_fbx(c,root,records):
    return c.export_unreal_assembly(root,ucx={o["id"]:o["ucx"] for o in records},
                                    names={o["id"]:o["name"] for o in records})


def reference_cube(c,root):
    c.invoke("scene.new",reset_history=True)
    i=c.invoke("mesh.add",type="box",name="Etalon",dimensions=[1,1,1])["id"]
    c.socket(i,"Coin","Repere",[.35,-.45,.5],[1,0,0])
    c.export_unreal_assembly(root/"Etalon",ucx={i:[dict(centre=[0,0,0],size=[1,1,1])]},
                             names={i:"SM_Etalon"})


def import_fbx(c,root,records):
    c.invoke("scene.new",reset_history=True)
    data=read(root/"FBX"/"assembly.json")
    groups={g["source"]:g for g in data["groups"]}
    ids={}
    for rec in records:
        name=rec["name"]
        path=root/"FBX"/(name+".fbx")
        r=c.invoke("scene.import_file",path=str(path),animation=False)
        ex=r["exchange"]
        require(r["imported"]==1 and ex["ucx"]==len(rec["ucx"]) and not ex["warnings"],(name,r))
        require(ex["modules"][0]["ucx"]==rec["ucx"],name)
        group=groups[rec["id"]]
        xyz=group["placements"][0]["location"]
        i=r["selected"]
        c.invoke("object.transform",id=i,position=xyz)
        if rec["array"]:
            c.invoke("mesh.array",id=i,**rec["array"])
        ids[name]=i
    obs=objects(c)
    for rec in records:
        name=rec["name"]
        o=obs[name]
        require(o["triangles"]==rec["triangles"] and o["id"]==ids[name],name)
        for key,bounds in zip(["min","max"],rec["bounds_m"]):
            require(max(abs(a-b) for a,b in zip(o["measure"][key],bounds))<.0001,(name,key,o["measure"]))
        mats=[o["material"],*o.get("extra_materials",[])]
        require([m["name"] for m in mats]==rec["materials"],(name,mats))
        for m,slot in zip(mats,groups[rec["id"]]["materials"]):
            for key in ["roughness","metallic","color"]:
                require(close(m[key],slot[key]),(name,m,slot))
        sock={s["name"]:s for s in o.get("sockets",[])}
        require(len(sock)==len(rec["sockets"]),name)
        for s in rec["sockets"]:
            r=sock[s["name"]]
            require(s["type"]==r["type"] and all(close(s["world"][k],r["world"][k])
                    for k in ("position","normal","up")),(name,s,r))
    return ids


def close(a,b):
    if isinstance(a,list):
        return len(a)==len(b) and all(close(x,y) for x,y in zip(a,b))
    return abs(a-b)<.0001


def compare_station(c,ref,arm_only=False):
    # Independent reference, measured on the editable lot 4 document in station coordinates.
    plan=read(Path(__file__).with_name("confluence.plan.json"))
    prefix="" if arm_only else "escale."
    if arm_only:
        plan=plan["template"]
    c.invoke("scene.new",reset_history=True)
    data=c.invoke("plan.apply",plan=plan,expected_revision=c.invoke("plan.inspect")["revision"])
    route=next(r for r in data["routes"] if r["id"]==prefix+"routeT")
    a,b=route["stages"][-2:]
    x,y,z=ref["world_origin_m"]
    require(a["end"]==b["start"]==[x,y,z] and a["clear"] and b["clear"],route)
    def distance(to):
        r=sweep(c,[x,y,z+2],to,[.0001]*3)
        require(not r["clear"] and r["hit"]["name"]==prefix+"murT.frame",r)
        return round(r["distance_m"]+.00005,5)
    left,right=distance([x-7,y,z+2]),distance([x+7,y,z+2])
    height=2+distance([x,y,z+7])
    load=ref["load"]
    low,high=load["clearance_z"]
    start,end=([x,p[1],z+(low+high)/2] for p in (a["start"],b["end"]))
    run=sweep(c,start,end,[2*h for h in load["clearance_half_xy"]]+[high-low])
    require(run["clear"],run)
    return dict(width_m=left+right,height_m=round(height,5),left_m=left,right_m=right,
                freight_m=round(run["distance_m"],5),legs=[a,b])


def cycle(c,root):
    # Slow inspection cycle at 30 fps. The support geometry itself stays fixed.
    o=objects(c)
    c.invoke("animation.configure",first=1,last=361,fps=30)
    def key(name,frame,xyz,mode="linear"):
        c.invoke("animation.key_set",id=o["SM_T17_"+name]["id"],frame=frame,position=xyz,interpolation=mode)
    for frame,z in [(1,.12),(46,5.53),(316,5.53),(361,.12)]:
        key("Rideau",frame,[0,.4,z],"smooth")
    for name,height in [("Palette",.1),("Conteneur",.26)]:
        for frame,y in [(1,-17.82),(54,-17.82),(222,0),(310,6),(361,6)]:
            key(name,frame,[0,y,height],"smooth" if frame==222 else "linear")
    c.invoke("view.set",workspace="animation",target=[0,-3,2.4],yaw=-.99,pitch=.21,
             distance=25,animation_frame=222)
    save(c,root,"Cycle")
    for frame,z in [(1,.12),(222,5.53),(361,.12)]:
        poses=c.invoke("animation.frame",frame=frame)["objects"]
        positions={p["id"]:p["position"] for p in poses}
        require(close(positions[o["SM_T17_Rideau"]["id"]][2],z),frame)
        if frame==222:
            require(close(positions[o["SM_T17_Palette"]["id"]],[0,0,.1]),frame)
    return dict(fps=30,frames=361,gate=222)

def demonstration(c,root):
    # Separate inspection document. No cargo or calibration geometry enters the assembly.
    p=Module("Palette",(0,-.8,.1),"p20")
    p.box((0,-.8,.18),(6.56,2.92,.16),"Acier",.055,2)
    for x in (-2.85,-1.2,1.2,2.85):
        p.box((x,-2.27,.18),(.35,.03,.096),"Safran",.018)
    place(c,p)
    p=Module("Conteneur",(0,-.8,.26),"p20")
    p.box((0,-.8,1.54),(6.06,2.39,2.56),"Air",.075)
    for x in (-2.95,2.95):
        p.box((x,-.8,1.54),(.16,2.418,2.56),"Basalte",.043)
        for z in (.38,2.70):
            p.box((x,-2.012,z),(.15,.016,.205),"Safran",.023)
    for i in range(24):
        p.box((-2.76+i*.24,-2.006,1.54),(.117,.028,2.22),"Acier",.041)
    for z in (.37,2.71):
        p.box((0,-2.005,z),(5.74,.03,.13),"Nickel")
    place(c,p)
    view(c,[0,0,3.05],-1.22,-.075,20)
    save(c,root,"Palette")
    playback=cycle(c,root)
    c.invoke("scene.open",path=str(root/"Travee-17.meshshade"))
    door=objects(c)["SM_T17_Rideau"]
    c.invoke("object.transform",id=door["id"],position=[0,.4,.12])
    view(c,[0,0,3.65],-1.65,.14,21)
    save(c,root,"Fermee")
    return playback


def package(cli,root):
    root.mkdir(parents=True,exist_ok=False)
    ref=reference()
    with Client(str(cli)) as c:
        records,report=make(c,root,modules(),ref)
        write(root/"modules.json",records)
        glb=root/"Travee-17.glb"
        gltf=c.invoke("mesh.export",path=str(glb),up="y")
        require(gltf["nodes"]==46 and not gltf["warnings"],gltf)
        first=export_fbx(c,root/"FBX",records)
        require(not first["warnings"],first["warnings"])
        c.invoke("scene.open",path=str(root/"Travee-17.meshshade"))
        with tempfile.TemporaryDirectory(dir=root) as folder:
            second=Path(folder)/"repeat"
            require(first==export_fbx(c,second,records),"FBX identity differs")
            for p in records:
                name=p["name"]+".meshshade.json"
                require(read(root/"FBX"/name)["modules"]==read(second/name)["modules"],name)
        reference_cube(c,root)
        restored=import_fbx(c,root,records)
        view(c,[0,0,4.35],-1.84,.12,24)
        save(c,root,"Reimport-FBX")
        report["FBX"]=check(c,ref)
        c.invoke("scene.new",reset_history=True)
        r=c.invoke("scene.import_file",path=str(glb),animation=False)
        require(r["imported"]==gltf["nodes"],r)
        report["GLB"]=check(c,ref)
        for k in ["Collisions","Travee-17","FBX","GLB"]:
            require(report[k]==report["Conception"],report[k])
        c.invoke("scene.open",path=str(root/"Travee-17.meshshade"))
        report["cycle"]=demonstration(c,root)
        report["station"]=compare_station(c,ref)
        for key in ("width_m","height_m","left_m","right_m","freight_m"):
            require(close(report["station"][key],report["FBX"][key]),key)
    import shutil
    shutil.copyfile(Path(__file__).with_name("verify_travee_ue.py"),root/"verify_travee_ue.py")
    write(root/"manifest.json",dict(schema="meshshade.bay.1",unit="m",up="Z",reference=ref,
         source="Travee-17.meshshade",modules="modules.json",assembly="FBX/assembly.json",
         transforms=dict(station="world_origin_m + XYZ",GLB="X,Z,-Y (m)",FBX="local Z up, m",
                         UE="100*(X,-Y,Z) cm, import once, no rescale"),
         repeated_export=True,fbx_import_ids=restored,triangles=gltf["triangles"],
         design="Conception.meshshade",collision="Collisions.meshshade",reports=report,
         profiles=dict(walk_box_m=[.84,.84,1.92],capsule_cm=[42,96],pallet_probe_lift_m=.001),
         remaining=["Dynamic motors and interlocks","Load capacity","Integration outside the three bays"]))
    print("T17",len(records),"modules",sum(len(p["ucx"]) for p in records),"UCX",report["FBX"])


if __name__=="__main__":
    package(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve())
