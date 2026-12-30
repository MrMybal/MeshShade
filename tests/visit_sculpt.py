# SPDX-License-Identifier: GPL-3.0-or-later
"""Native vertex edits, independent instances, cut edges, deck adaptation and walking."""
import argparse
from copy import deepcopy
import json
import math
from pathlib import Path
import shutil
import struct
from visit_levels import Client, MeshShadeError, visit_fixture, edit, operation, click, key, search
from visit_walls import DOOR, CLOSED, wall
from visit_profiles import SPINE, PROFILE

BOW="hull.0428"
POINTS=[[535.5,2,0],[535.5,-2,0],[537.5,0,0],[535.5,0,0],[533.5,0,0],[532,0,0],
        [545.5,2,0],[545.5,0,0],[547.5,0,0],[535.5,2,6],[210,1.5,0]]
FACES=[[539.588,2.207,1.422],[535.588,2.207,1.422],[539.588,-2.207,1.422],
       [535.588,-2.207,1.422],[537.588,0,1.422],[535.588,0,1.422],
       [545.588,2.207,1.422],[545.588,0,1.422],[532.588,0,1.422],
       [532.588,1.24,1.422],[532.588,-1.24,1.422]]


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,walls=FACES,slabs=POINTS))]


def point(i,x=-4,y=0,z=0):
    return dict(vertex=i,delta=[x,y,z])


def bow(*points,**kwargs):
    return dict(id=BOW,sculpt=list(points),**kwargs)


def pair(x=-4,**kwargs):
    return bow(point(1523,x),point(1524,x),**kwargs)


def handles(row):
    return row["sync"]["building"].get("sculpt",{}).get(BOW,{})


def check_catalogue(cli,project,sample,replay):
    # A small offset at the first corner of every material verifies the entire
    # catalogue against the separate binary walk file, including rotated copies.
    env=json.loads(project.read_text("utf8"))["walk_layout"]["building"]["envelope"]
    changes=[]
    parts=set()
    for name,piece in env["source"].items():
        if piece["kind"]!="hull":
            continue
        ref=env["models"][piece["model"]]
        corners=bytes.fromhex(ref["corners"])
        start=0
        picked=set()
        for n in ref["counts"]:
            picked.add(struct.unpack_from("<H",corners,start)[0])
            start+=n*2
        parts.update(map(str,piece["parts"]))
        changes.append(dict(id=name,sculpt=[point(i,.0001) for i in sorted(picked)]))
    with Client(cli) as c:
        c.invoke("scene.open",path=str(project))
        for i in range(0,len(changes),128):
            rev=c.invoke("walk.vertices",id=BOW,limit=1)["revision"]
            c.invoke("walk.wall",changes=changes[i:i+128],expected_revision=rev)
        c.invoke("scene.save",path=str(sample))
    row,=replay("CatalogueCoque",probe(4),use=sample)
    stats=row["sync"]["building"]
    assert set(stats["modules"])==parts and len(parts)==938
    assert set(stats["sculpt"])=={v["id"] for v in changes} and len(changes)==627
    stats["verified_parts"]=len(stats.pop("modules"))
    stats["verified_modules"]=len(stats.pop("sculpt"))


def inspect_project(cli,project):
    with Client(cli) as c:
        c.invoke("scene.open",path=str(project))
        hull=c.invoke("walk.envelope",kind="hull")["items"]
        assert len(hull)==627 and all(not v["sculpt"] for v in hull.values())
        assert len({v["model"] for v in hull.values()})==225
        assert sum(c.invoke("walk.vertices",id=k,limit=1)["count"] for k in hull)==504838
        assert hull[BOW]["model"]==hull["hull.0429"]["model"]
        def get(name=BOW):
            return c.invoke("walk.vertices",id=name,start=1524,limit=1)
        original=get()
        sibling=get("hull.0429")["vertices"]
        v=original["vertices"][0]
        assert sibling[0]["source"]==v["source"] and sibling[0]["parts"]!=v["parts"]
        assert original["count"]==1698 and original["triangles"]==2822
        assert v["parts"]==[631] and v["corners"]==3 and v["neighbors"]==[1112,1113,1523,1525]
        base=original["revision"]
        forward=deepcopy(c.invoke("walk.structure")["items"]["deck.14"]["contours"])
        for i in [4,5]:
            forward[0][i][0]+=10
        invalid=[bow(point(-1)),bow(point(1698)),bow(point(1.5)),bow(point(1524,-10)),
                 bow(point(1524),point(1524)),bow(point(1524,0,61)),bow(dict(vertex=1524,delta=[0,0])),
                 bow(dict(vertex=1524,delta=[0,"x",0])),dict(id=BOW,model=hull[BOW]["model"]),
                 dict(id="panel.1545",sculpt=[point(0)])]
        for bad in invalid:
            try:
                c.invoke("walk.wall",changes=[dict(id="hull.0429",visible=False),bad],expected_revision=base)
            except MeshShadeError:
                assert get()==original
                assert c.invoke("walk.envelope",id="hull.0429")["items"]["hull.0429"]==hull["hull.0429"]
            else:
                raise AssertionError(bad)
        c.invoke("walk.wall",changes=[bow(point(1524,-4,.1,.2))],expected_revision=base)
        moved=get()
        assert moved["changed"]==1 and get("hull.0429")["vertices"]==sibling
        q=moved["vertices"][0]
        assert q["source"]==v["position"] and q["delta"]==[-4,.1,.2]
        assert q["position"]==[a+b for a,b in zip(q["source"],q["delta"])]
        try:
            c.invoke("walk.wall",changes=[bow()],expected_revision=base)
        except MeshShadeError as e:
            assert e.code=="SceneChanged" and get()==moved
        else:
            raise AssertionError("Stale revision accepted")
        for patch,n in [(bow(point(1523)),2),(bow(point(1524,0)),1),(bow(),0)]:
            c.invoke("walk.wall",changes=[patch],expected_revision=get()["revision"])
            assert get()["changed"]==n
        assert c.invoke("walk.envelope",id=BOW)["items"][BOW]==hull[BOW]
    return forward,len(invalid)


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        forward,ninvalid=inspect_project(app.parent/"bin/meshshade-cli.exe",project)
        check_catalogue(app.parent/"bin/meshshade-cli.exe",project,sample,replay)
        shift=dict(id="deck.14",contours=forward)
        bent=pair(spine=SPINE,profile=PROFILE,openings=[DOOR])
        network("SommetSeul",[bow(point(1524))],[21,16,231,330],"walk.wall")
        network("VitrageCourbe",[bent],[21,16,231,330],"walk.wall")

        # Each edit retains the vertex not mentioned. Sample actual geometry as well as occupancy.
        steps=search("belvedere")+probe(14)+wall(16,bow(point(1524)))+probe(19)
        steps+=wall(21,bow(point(1523)))+probe(24)+wall(26,dict(id=BOW,openings=[DOOR]))+probe(29)
        steps+=edit(31,shift)+probe(34)+wall(36,dict(id=BOW,openings=[CLOSED]))+probe(39)
        orig,one,two,cut,advanced,sealed=replay("SommetsEtContour",steps)
        assert not handles(orig) and list(handles(one))==["1524"] and len(handles(two))==2
        assert list(one["sync"]["building"]["modules"])==["631"]
        assert handles(one)["1524"]==handles(two)["1524"] and handles(one)["1524"]["corners"]==3
        assert 0<one["sync"]["cells"]<500 and one["samples"][:2]==[False,True]
        assert orig["samples"][:2]==[True,True] and two["samples"][:2]==[False,False]
        assert not orig["walls"][1] and one["walls"][1] and one["walls"][4] and not one["walls"][3]
        assert two["walls"][3] and two["walls"][5] and not cut["walls"][5] and cut["samples"][3]
        assert not advanced["walls"][1] and advanced["walls"][6] and not advanced["walls"][7]
        assert sealed["walls"][7] and not sealed["samples"][7] and advanced["samples"][7]
        for k,q in handles(cut).items():
            moved=handles(advanced)[k]
            assert moved["local"]==q["local"] and abs(moved["handle"][0]-q["handle"][0]-10)<.0001

        # The same sculpt remains active while the central bay opens and closes.
        route=search("belvedere")+wall(15,pair(-7))+probe(18)
        route+=wall(20,dict(id=BOW,openings=[DOOR]))+probe(23)
        route+=wall(25,dict(id=BOW,openings=[CLOSED]))+probe(28)
        route+=operation(30,"history.undo")+probe(33)+wall(35,bow())+probe(38)
        stop,open_,closed,back,clear=replay("PassageBelvedere",route)
        assert stop["blocked"] and closed["blocked"] and stop["walls"][8] and closed["walls"][8]
        assert not open_["blocked"] and open_["sync"]["rerouted"] and open_["left"]==orig["left"]
        assert not open_["walls"][8] and all(open_["walls"][9:11])
        assert handles(stop)==handles(open_)==handles(closed)==handles(back)
        assert open_["walls"]==back["walls"] and open_["samples"]==back["samples"]
        assert not handles(clear) and clear["sync"]["building"]["profiles"][BOW]["openings"][0]["open"]

        # Two more instances share this mesh, with rotations of 120 and 240 degrees.
        port=dict(id="hull.0429",sculpt=[point(1524,-1,.1,.2)])
        starboard=dict(id="hull.0430",sculpt=[point(1524,-2,-.2,.3)])
        arms=wall(3,bow(point(1524)),port,starboard)+probe(7)
        arms+=wall(9,dict(id=port["id"],sculpt=[]))+probe(13)+operation(15,"history.undo")+probe(19)
        all_arms,reset,restored=replay("TroisProues",arms)
        controls=all_arms["sync"]["building"]["sculpt"]
        refs=json.loads(project.read_text("utf8"))["walk_layout"]["building"]["envelope"]["source"]
        for change in (bow(point(1524)),port,starboard):
            name=change["id"]
            ref=refs[name]
            angle=math.radians(ref["yaw"])
            q=controls[name]["1524"]
            x,y,z=[a+b for a,b in zip(q["source"],change["sculpt"][0]["delta"])]
            dest_pt=[ref["x"]+x*math.cos(angle)-y*math.sin(angle),
                     ref["y"]+x*math.sin(angle)+y*math.cos(angle),ref["z"]+z]
            assert math.dist(dest_pt,q["handle"])<.0001
        assert reset["sync"]["building"]["sculpt"]=={k:q for k,q in controls.items() if k!=port["id"]}
        assert restored["sync"]["building"]["sculpt"]==controls
        assert all_arms["samples"]==reset["samples"]==restored["samples"]==one["samples"]

        # Native selection by ID, 3D drag with axis constraint, single history entry.
        pick=key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
        pick+=[dict(frame=26,text="0428")]+click(29,1140,214)+click(36,1160,558)
        pick+=click(43,1114,218)+[dict(frame=49,text="1524")]+key(52,"enter")
        drag=pick+click(56,1331,140)+click(62,1177,303)+click(68,1240,177)+probe(74)
        drag+=[dict(frame=76,mouse=[513,467]),dict(frame=78,left=True),dict(frame=81,mouse=[445,413]),
               dict(frame=84,left=False)]+probe(88)+click(90,1128,545)+probe(96)+click(98,1320,545)+probe(105)
        selected,moved,undone,redone=replay("Sculpture",drag)
        assert selected["sculpt_open"] and selected["sculpt_vertex"]==1524 and selected["wall_selected"]==BOW
        assert moved["walls"][1] and abs(handles(moved)["1524"]["handle"][0]-535.588)<.02
        assert not handles(undone) and undone["samples"]==orig["samples"]
        assert handles(redone)==handles(moved) and moved["samples"]==redone["samples"]
        control=pick+click(57,1308,336)+probe(64)+click(66,1267,500)+probe(73)
        control+=click(75,1366,408)+probe(82)+click(84,1188,620)+probe(91)
        minus,neighbor,plus,preview=replay("ApercuSculpte",control)
        assert neighbor["sculpt_vertex"]==1523 and len(handles(plus))==2
        q=handles(minus)["1524"]
        assert abs(q["local"][0]-q["source"][0]+.1)<1.e-6
        q=handles(plus)["1523"]
        assert abs(q["local"][2]-q["source"][2]-.1)<1.e-6
        assert preview["profile_open"] and handles(preview)==handles(plus)

        # Both deformations persist after raising the next storey and reopening the file.
        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=search("belvedere")+wall(15,bent)+probe(18)+edit(20,shift)+probe(23)
        save+=edit(25,dict(id="deck.15",z=8))+probe(28)
        save+=[dict(frame=31,ctrl=True,key="save"),dict(frame=33,ctrl=False,key="save",down=False)]
        shaped,shifted,written=replay("SculptureSauvee",save,100,sample)
        assert abs(handles(shaped)["1524"]["handle"][0]-533.564)<.001
        assert abs(handles(shifted)["1524"]["handle"][0]-543.564)<.001
        assert abs(handles(written)["1524"]["handle"][2]-1.87139)<.001
        assert handles(written)["1524"]["local"]==handles(one)["1524"]["local"]
        doc=json.loads(sample.read_text("utf8"))
        env=doc["walk_layout"]["building"]["envelope"]
        assert doc["version"]==json.loads(project.read_text("utf8"))["version"] and env["edits"][BOW]["sculpt"]==bent["sculpt"]
        assert not env["source"][BOW]["sculpt"] and env["edits"][BOW]["openings"]==[DOOR]
        loaded,=replay("SculptureRouverte",search("belvedere")+probe(16),use=sample)
        for k in ["samples","walls","slabs","left","destination"]:
            assert loaded[k]==written[k]
        assert loaded["sync"]["building"]==written["sync"]["building"]

    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=ninvalid,stale_rejected=True,project_unchanged=True,points=POINTS,faces=FACES,
              modules=627,vertices=504838,models=225,networks=networks,results=records)
    (dest/"sculpture.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
