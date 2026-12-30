# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the native topology editor against real faces, deck support and navigation."""
import argparse
from copy import deepcopy
import json
from pathlib import Path
import shutil
from visit_levels import Client, MeshShadeError, visit_fixture, edit, operation, click, key, search
from visit_walls import DOOR, CLOSED, wall
from visit_profiles import SPINE, PROFILE
from visit_sculpt import BOW, point, handles

POINTS=[[532.5,0,0],[532.5,1.8,0],[542.5,0,0],[542.5,1.8,0],[535.5,0,0],[539.5,0,0],[539.5,1.6,0],[537.6,0,0],[530,0,0],[535,2,6]]
FACES=[[532.5,0,1.65],[532.5,1.8,1.65],[532.5,0,3.8],[542.5,0,1.65],[542.5,1.8,1.65],[542.5,0,3.8],[539.588,0,1.422],[537.588,0,1.422],[539.588,-1.4,1.422],[539.588,1.4,1.422]]+[
    [538.76,.671,2.8],[538.66,.671,2.8],[539.588,0,1.43],[532.5,-1.8,1.65]]
CORNERS=[dict(op="add_vertex",position=[-4.195,y,z]) for y in (-2.4,2.4) for z in (-5.49,-1.98)]
LINK=dict(op="add_edge",vertices=[1698,1701])
GLASS=[dict(op="add_face",vertices=abc,part=631) for abc in ([1698,1700,1701],[1698,1701,1699])]
PANEL=CORNERS+[LINK]+GLASS
CUT=dict(op="delete_edge",vertices=LINK["vertices"])
TRIANGLE=dict(op="add_face",vertices=[1523,1524,1112],part=631)
SPLIT=dict(op="split_edge",vertices=[1523,1524])


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,walls=FACES,slabs=POINTS))]


def patch(*actions,**kw):
    return dict(id=BOW,topology=list(actions),**kw)


def graph(row):
    return row["sync"]["building"].get("topology",{}).get(BOW,{})


def inspect(cli,project):
    with Client(cli) as c:
        c.invoke("scene.open",path=str(project))
        def get(name=BOW):
            return c.invoke("walk.topology",id=name,start=2362,limit=1)
        def run(*ops,**kw):
            return c.invoke("walk.wall",changes=[patch(*ops,**kw)],expected_revision=get()["revision"])
        original=get()
        assert [original[k] for k in ("vertices","edges","faces","wires")]==[1698,4050,2822,0]
        assert original["triangles"]==[dict(face=2362,vertices=[1523,1524,1112],part=631)]
        sibling=get("hull.0429")
        outline=deepcopy(c.invoke("walk.structure")["items"]["deck.14"]["contours"])
        for i in [4,5]:
            outline[0][i][0]+=10
        bad=[patch(TRIANGLE),patch(dict(TRIANGLE,vertices=[1112,1524,1523])),
             patch(dict(TRIANGLE,part=634)),patch(dict(TRIANGLE,vertices=[1,1,2])),
             patch(dict(op="split_face",face=2822)),patch(dict(op="delete_vertex",vertex=1698)),
             patch(dict(op="add_edge",vertices=[1523,1524])),patch(dict(op="delete_edge",vertices=[0,1697])),
             patch(dict(op="add_vertex",position=[0,1])),patch(CORNERS[0],CORNERS[0]),
             patch(CORNERS[0],CORNERS[2],dict(op="add_edge",vertices=[1698,1699]),
                   sculpt=[point(1699,0,-4.8,0)]),
             patch(dict(op="delete_face",face=2362),dict(op="delete_face",face=2362)),
             patch(dict(op="delete_vertex",vertex=1523),sculpt=[point(1523)]),
             dict(id="panel.1545",topology=[SPLIT]),patch(dict(op="add_edge",vertices=[1,1])),
             patch(CORNERS[0],dict(TRIANGLE,vertices=[1523,1112,1698])),
             patch(*[dict(op="add_vertex",position=[x,0,0]) for x in (11,12,13)],
                   dict(TRIANGLE,vertices=[1698,1699,1700]))]
        for wrong in bad:
            try:
                c.invoke("walk.wall",changes=[dict(id="hull.0429",visible=False),wrong],
                         expected_revision=original["revision"])
            except MeshShadeError:
                assert get()==original
                assert c.invoke("walk.envelope",id="hull.0429")["items"]["hull.0429"]["visible"]
            else:
                raise AssertionError(wrong)
        run(sculpt=[point(1523,-2),point(1524,-4)])
        run(SPLIT)
        q=c.invoke("walk.vertices",id=BOW,start=1698)["vertices"][0]
        assert q["delta"]==[-3,0,0] and q["parts"]==[631] and q["neighbors"]==[1112,1523,1524]
        assert get()["faces"]==2823 and get()["triangles"][0]["face"]==2363
        assert get("hull.0429")["triangles"]==sibling["triangles"] and get("hull.0429")["vertices"]==1698
        try:
            c.invoke("walk.wall",changes=[patch()],expected_revision=original["revision"])
        except MeshShadeError as e:
            assert e.code=="SceneChanged"
        else:
            raise AssertionError("Stale revision accepted")
        run(dict(op="delete_vertex",vertex=1698))
        assert not c.invoke("walk.vertices",id=BOW,start=1698)["vertices"]
        run(TRIANGLE)
        assert get()["faces"]==2822 and get()["next_face"]==2825
        run()
        assert get()["triangles"]==original["triangles"] and get()["next_face"]==2822
        assert c.invoke("walk.vertices",id=BOW,limit=1)["changed"]==2
        # Both triangles on an internal edge must use one new point.
        run(dict(op="split_edge",vertices=[1523,1112]),sculpt=[])
        assert get()["faces"]==2824
        assert c.invoke("walk.vertices",id=BOW,start=1698)["vertices"][0]["corners"]==4
        run()
        assert "topology" not in c.invoke("walk.envelope",id=BOW)["items"][BOW]
    return outline,len(bad)


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        forward,ninvalid=inspect(app.parent/"bin/meshshade-cli.exe",project)
        shift=dict(id="deck.14",contours=forward)
        network("VitrageAjoute",[patch(*PANEL,openings=[DOOR])],[21,16,231,330],"walk.wall")
        network("FacesSubdivisees",[patch(SPLIT,sculpt=[point(1698,-2)])],[21,16,231,330],"walk.wall")
        # No obstacle from loose vertices or a wire. The two inserted triangles span the destination.
        steps=search("belvedere")+probe(14)+wall(16,patch(*CORNERS))+probe(19)
        steps+=wall(21,patch(LINK))+probe(24)+wall(26,patch(*GLASS))+probe(29)
        steps+=wall(31,dict(id=BOW,openings=[DOOR]))+probe(34)+edit(36,shift)+probe(39)
        steps+=wall(41,dict(id=BOW,openings=[CLOSED]))+probe(44)+wall(46,patch(CUT))+probe(49)
        steps+=operation(51,"history.undo")+probe(54)+operation(56,"history.redo")+probe(59)
        orig,loose,wire,full,opened,advanced,closed,gap,back,again=replay("BaieTopologie",steps)
        assert graph(loose)["vertices"]==1702 and graph(wire)["wires"]==1
        assert loose["samples"]==wire["samples"]==orig["samples"] and not wire["sync"]["rerouted"]
        assert not any(orig["walls"][:3]) and all(full["walls"][:3]) and full["blocked"]
        assert graph(full)["triangles"]=={"631":70} and graph(full)["wires"]==0
        assert opened["sync"]["rerouted"] and not opened["blocked"] and opened["left"]==orig["left"]
        assert opened["walls"][:3]==[False,True,True] and opened["samples"][:2]==[True,False]
        assert advanced["walls"][3:6]==opened["walls"][:3] and not any(advanced["walls"][:3])
        assert all(closed["walls"][3:6]) and not closed["samples"][2] and advanced["samples"][2]
        assert graph(gap)["wires"]==4 and graph(gap)["faces"]==2822
        assert not any(gap["walls"][3:6]) and gap["samples"][2:4]==[True,True]
        for field in ("walls","samples","slabs","left"):
            assert closed[field]==back[field] and gap[field]==again[field]
        # Replace a triangle of the original walk mesh and measure the new geometry.
        split=probe(2)+wall(4,patch(SPLIT))+probe(8)
        split+=wall(10,dict(id=BOW,sculpt=[point(1698,-2)]))+probe(14)
        split+=wall(16,patch(dict(op="delete_vertex",vertex=1698)))+probe(20)
        split+=wall(22,patch(TRIANGLE))+probe(25)+wall(27,patch())+probe(30)
        initial,halves,moved,removed,repaired,restored=replay("CoupeArete",split)
        assert graph(halves)["faces"]==2823 and initial["samples"]==halves["samples"]
        assert handles(moved)["1698"]["corners"]==2 and moved["walls"][7] and not moved["samples"][7]
        assert not handles(removed) and graph(removed)["faces"]==2821 and not removed["walls"][10]
        assert graph(repaired)["faces"]==2822 and not graph(restored) and repaired["walls"][10]
        assert repaired["samples"]==restored["samples"]==initial["samples"]

        # Remove every triangle from one material, without hiding its neighbouring parts.
        empty=wall(3,patch(*(dict(op="delete_face",face=i) for i in range(2346,2414))))+probe(6)
        empty+=operation(8,"history.undo")+probe(11)+operation(13,"history.redo")+probe(16)
        gone,undo,redo=replay("VitrageRetire",empty)
        assert graph(gone)["triangles"]=={"631":0} and graph(gone)==graph(redo)
        assert gone["walls"]==redo["walls"] and not gone["walls"][10] and undo["walls"]==orig["walls"]

        # Replay the native editor at its default 1440 x 880 size.
        pick=key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
        pick+=[dict(frame=26,text="0428")]+click(29,1140,214)+click(36,1160,598)
        chosen=pick+click(43,1114,315)+[dict(frame=49,text="2362")]+key(52,"enter")+click(56,1310,139)+probe(62)
        ui=chosen+click(64,1322,416)+probe(70)+click(72,1322,382)+probe(78)+click(80,1133,417)+probe(87)
        selected,dropped,filled,split3=replay("Topologie",ui)
        assert selected["topology_mode"]==3 and selected["topology_vertices"]==[1523,1524,1112]
        assert selected["topology_face"]==2362 and selected["walls"][10] and not dropped["walls"][10]
        assert graph(dropped)["wires"]==1 and filled["topology_face"]==2822 and filled["walls"][10]
        assert graph(split3)["triangles"]=={"631":70} and graph(split3)["faces"]==2824
        assert split3["sculpt_vertex"]==1698 and split3["samples"]==selected["samples"]
        edge=chosen+click(64,1222,218)+click(70,1249,173)+click(76,605,456)+probe(82)
        edge+=click(84,1311,441)+probe(90)+click(92,1115,405)+probe(98)+click(100,1115,442)+probe(106)
        edge+=click(108,1158,478)+probe(114)+click(116,1120,520)+probe(123)
        _,ab,hole,link,divided,deleted,undone=replay("AreteLibre",edge)
        assert ab["topology_mode"]==2 and ab["topology_vertices"][:2]==[1541,1542]
        assert graph(hole)["faces"]==2820 and graph(hole)["edges"]==4049
        assert graph(link)["wires"]==1 and graph(divided)["wires"]==2
        assert graph(deleted)["wires"]==0 and graph(deleted)["vertices"]==1698
        assert graph(undone)==graph(divided)
        fresh=pick+click(43,1080,217)+click(49,1094,381)+[dict(frame=55,text="12")]+key(58,"enter")
        fresh+=click(63,1322,417)+probe(70)+click(72,1165,476)+probe(78)
        created,erased=replay("SommetLibre",fresh)
        assert graph(created)["vertices"]==1699 and created["sculpt_vertex"]==1698
        assert graph(erased)["vertices"]==1698 and erased["samples"]==created["samples"]==orig["samples"]

        # The added point is immediately sculptable. Commit it with an aperture,
        # two profile curves, a deck extension and a new floor height.
        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=ui+click(89,1115,554)+click(95,1310,336)+probe(101)+key(104,"walls")
        save+=wall(109,dict(id=BOW,spine=SPINE,profile=PROFILE,openings=[DOOR]))+probe(113)
        save+=edit(116,shift)+probe(120)+edit(122,dict(id="deck.15",z=8))+probe(126)
        save+=[dict(frame=129,ctrl=True,key="save"),dict(frame=131,ctrl=False,key="save",down=False)]
        *_,sculpted,bent,shifted,written=replay("TopologieSauvee",save,201,sample)
        q=handles(sculpted)["1698"]
        assert q["corners"]==3 and abs(q["local"][0]-q["source"][0]+.1)<1.e-6
        assert sculpted["walls"][11] and not sculpted["walls"][10]
        assert abs(handles(shifted)["1698"]["handle"][0]-handles(bent)["1698"]["handle"][0]-10)<.0001
        assert handles(written)["1698"]["handle"][2]>q["handle"][2]+.5
        assert not bent["walls"][6] and graph(bent)["faces"]==2824
        doc=json.loads(sample.read_text("utf8"))
        env=doc["walk_layout"]["building"]["envelope"]
        assert doc["version"]==json.loads(project.read_text("utf8"))["version"] and env["topology"] and "topology" not in env["source"][BOW]
        stored=env["edits"][BOW]
        assert stored["sculpt"]==[point(1698,-.1)] and stored["openings"]==[DOOR]
        assert [v["op"] for v in stored["topology"]]==["delete_face","add_face","split_face"]
        loaded,=replay("TopologieRouverte",probe(4),use=sample)
        for k in ["walls","samples","slabs","left","destination"]:
            assert loaded[k]==written[k]
        assert loaded["sync"]["building"]==written["sync"]["building"]

    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=ninvalid,stale_rejected=True,project_unchanged=True,points=POINTS,faces=FACES,
              networks=networks,results=records)
    (dest/"topologie.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
