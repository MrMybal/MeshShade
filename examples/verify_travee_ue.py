# SPDX-License-Identifier: GPL-3.0-or-later
"""Run via UnrealEditor-Cmd -ExecutePythonScript in a new, empty QA project only."""
import importlib.util
import json
from pathlib import Path
import unreal as u

ROOT=Path(__file__).resolve().parent
PROJECT=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
DEST="/Game/Varenne"
LEVEL=DEST+"/Transit17"
report={"engine":u.SystemLibrary.get_engine_version(),"unit":"cm","level":LEVEL,"ok":False}


def require(ok,detail):
    if not ok:
        raise RuntimeError(str(detail))


def save():
    (PROJECT/"Unreal.json").write_text(json.dumps(report,indent=2),encoding="utf-8")


def coords(v):
    return [round(x,4) for x in (v.x,v.y,v.z)]


def cm(v):
    return [100*v[0],-100*v[1],100*v[2]]


def error(a,b):
    return max(abs(x-y) for x,y in zip(a,b))


def build():
    require(PROJECT.name=="VarenneQA","Use the separate VarenneQA project")
    require(not u.EditorAssetLibrary.does_directory_exist(DEST),"Use empty Content/Varenne")
    loader=importlib.util.spec_from_file_location("assembly_t17",ROOT/"FBX"/"unreal_assembly.py")
    assembly=importlib.util.module_from_spec(loader)
    loader.loader.exec_module(assembly)
    lev=u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors=u.get_editor_subsystem(u.EditorActorSubsystem)
    require(lev.new_level(LEVEL),"Cannot create empty map")
    def spawn(mesh,xyz):
        a=actors.spawn_actor_from_object(mesh,u.Vector(*xyz))
        a.static_mesh_component.set_collision_profile_name("BlockAll")
        return a
    mesh=assembly.build(ROOT/"Etalon",DEST+"/Calibration",separate=True)[0][0]
    box=mesh.get_bounding_box()
    ext=coords(box.max-box.min)
    marker=spawn(mesh,[0,0,0])
    offset=coords(marker.static_mesh_component.get_socket_location("SM_Etalon_Coin"))
    report["scale"]={"cube":ext,"asymmetric_socket":offset}
    require(error(ext,[100]*3)<.01 and error(offset,[35,45,50])<.01,report)
    require(actors.destroy_actor(marker),"Scale marker")
    save()
    # Do not let the editor infer collision for any part, including the repeated rollers.
    sub=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    parts={r["name"]:r for r in json.loads((ROOT/"modules.json").read_bytes())}
    stats=report["modules"]={}
    for mesh,mats,placements in assembly.build(ROOT/"FBX",DEST+"/Kit",separate=True):
        name=mesh.get_name()
        p=parts[name]
        count=sub.get_convex_collision_count(mesh)
        n=len(placements)
        require(count==len(p["ucx"]) and n==(p["array"] or {}).get("count",1),(name,count,n))
        require(len(mats)==len(p["materials"])==len(mesh.get_editor_property("static_materials")),name+" slots")
        for slot,mat in enumerate(mats):
            mesh.set_material(slot,mat)
        require(u.EditorAssetLibrary.save_loaded_asset(mesh,False),name+" materials")
        rec=stats[name]=dict(ucx=count,copies=n,materials=len(mats),sockets=len(p["sockets"]))
        bounds=mesh.get_bounding_box()
        lo,hi=coords(bounds.min),coords(bounds.max)
        for i,pl in enumerate(placements):
            pos=cm(pl["location"])
            a=spawn(mesh,pos)
            a.set_actor_label(name if not i else name+"_%02d"%i)
            comp=a.static_mesh_component
            if p["motion"]:
                comp.set_mobility(u.ComponentMobility.MOVABLE)
            if not count:
                comp.set_collision_profile_name("NoCollision")
            if not i:
                names=set(str(k) for k in comp.get_all_socket_names())
                for socket in p["sockets"]:
                    key=name+"_"+socket["name"]
                    require(key in names,(name,key,names))
                    actual=coords(comp.get_socket_location(key))
                    expected=cm(socket["world"]["position"])
                    require(error(actual,expected)<.02,(name,key,actual,expected))
        expected=[cm(pt) for pt in p["bounds_m"]]
        for j,k in enumerate(("min","max")):
            pred=[(min if j==0 else max)(v[t] for v in expected) for t in range(3)]
            world=[(lo if j==0 else hi)[t]+(min if j==0 else max)(cm(v["location"])[t] for v in placements)
                   for t in range(3)]
            require(error(world,pred)<.02,(name,k,world,pred))
        save()
    require(set(parts)==set(stats),"Missing modules")
    # Local lighting and an eye-level viewpoint for inspecting the saved test level.
    for x,y,z in [(0,900,520),(0,-450,420),(-1450,420,460),(1450,420,460)]:
        light=actors.spawn_actor_from_class(u.PointLight,u.Vector(x,y,z))
        component=light.get_component_by_class(u.PointLightComponent)
        component.set_mobility(u.ComponentMobility.MOVABLE)
        component.set_intensity(56000)
        component.set_attenuation_radius(2000)
    require(lev.save_current_level(),"Map did not save")
    require(lev.load_level("/Engine/Maps/Entry") and lev.load_level(LEVEL),"Map round trip")
    u.get_editor_subsystem(u.UnrealEditorSubsystem).set_level_viewport_camera_info(
        u.Vector(300,1750,190),u.Rotator(yaw=-100,pitch=5))
    verify()


def verify():
    actors=u.get_editor_subsystem(u.EditorActorSubsystem)
    items={a.get_actor_label():a for a in actors.get_all_level_actors() if isinstance(a,u.StaticMeshActor)}
    report["actors"]=len(items)
    require(len(items)==sum(m["copies"] for m in report["modules"].values()),items.keys())
    door=items["SM_T17_Rideau"]
    world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    def trace(a,b,half=None,ignore=None,capsule=False):
        args=[u.TraceTypeQuery.ECC_VISIBILITY,False,ignore or [],u.DrawDebugTrace.NONE]
        lib=u.SystemLibrary
        if capsule:
            hit=lib.capsule_trace_single(world,a,b,42,96,*args)
        elif half:
            hit=lib.box_trace_single(world,a,b,half,u.Rotator(),*args)
        else:
            hit=lib.line_trace_single(world,a,b,*args)
        if hit:
            r=hit.to_dict()
            return dict(name=r["hit_actor"].get_actor_label(),impact=coords(r["impact_point"]),
                        distance=round(r["distance"],4))
    def probe(key,a,b,expected,**kwargs):
        hit=trace(a,b,**kwargs)
        report.setdefault("tests",{})[key]=hit or "clear"
        save()
        require((hit and hit["name"])==expected,(key,hit,expected))
        return hit
    def passage(key,x=0,z=180.05,half=(337,160,161.95),expected=None,capsule=False):
        return probe(key,[x,1782,z],[x,-600,z],expected,half=half,capsule=capsule)
    start=[0,0,200]
    left=probe("left",start,[-700,0,200],"SM_T17_Ouest")["impact"][0]
    right=probe("right",start,[700,0,200],"SM_T17_Est")["impact"][0]
    head=probe("lintel",start,[0,0,700],"SM_T17_Linteau")["impact"][2]
    base=probe("sill",[450,0,130],[450,0,-100],"SM_T17_Sol17")["impact"][2]
    table=probe("table",start,[0,0,-100],"SM_T17_Table")["impact"][2]
    report["opening"]={"width":right-left,"height":head-base,"roller":table-base}
    require(error([left,right,head,base,table],[-500,500,540,0,10])<.05,report["opening"])
    probe("rectangle",[0,100,275.5],[0,-100,275.5],None,half=[499.9,.5,264.4])
    passage("envelope")
    passage("pallet",z=18.1,half=[328,146,8])
    passage("container",z=154,half=[303,122,128])
    passage("capsule",x=450,z=97,capsule=True)
    passage("left_limit",x=-164,expected="SM_T17_Ouest")
    passage("right_limit",x=164,expected="SM_T17_Est")
    probe("stroke",[0,-40,817],[0,-40,276],None,half=[498,8,264],ignore=[door])
    initial=door.get_actor_location()
    try:
        for delta,key in [(270.5,"half"),(541,"closed")]:
            door.set_actor_location(initial-u.Vector(0,0,delta),False,True)
            passage(key,expected="SM_T17_Rideau")
        passage("closed_capsule",x=450,z=97,expected="SM_T17_Rideau",capsule=True)
    finally:
        door.set_actor_location(initial,False,True)
    passage("reopened")
    report["ok"]=True
    save()
    u.log("T17 VERIFIED")


if __name__=="__main__":
    build()
