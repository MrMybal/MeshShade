# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the hull checker, repairs, protected openings and live route updates."""
import argparse
from pathlib import Path
import json
from visit_levels import Client, MeshShadeError, visit_fixture, operation, edit, click, key, search
from visit_walls import DOOR, CLOSED, wall
from visit_topology import BOW, PANEL, probe, graph

SHELL="hull.0143"
HOLE=dict(id=SHELL,topology=[dict(op="delete_face",face=0)])
QUAD=dict(id=SHELL,topology=[dict(op="delete_edge",vertices=[13,25])])


def strip(points,faces,first=72,part=186):
    return [dict(op="add_vertex",position=p) for p in points]+[
        dict(op="add_face",part=part,vertices=[first+i for i in tri]) for tri in faces]


FOLD=dict(id=SHELL,topology=strip([[-4,-3,6],[4,-3,6],[0,3,6],[0,-1,7],[-2,-1,7]],
                                  [[0,1,2],[2,1,3],[2,3,4]]),
          sculpt=[dict(vertex=76,delta=[0,0,-2])])
GATE=dict(id=BOW,topology=PANEL+strip([[-6,1.6,-5.45],[-3.9,1.6,-5.45],[-4.8,1.6,-3.5]],
                                      [[0,1,2]],1702,631))


def repair(action,n=0,name=SHELL,**kw):
    return dict(id=name,repair=dict(action=action,issue=n,**kw))


def inspect(cli,project):
    with Client(cli) as c:
        c.invoke("scene.open",path=str(project))
        def get(name=SHELL,**kw):
            return c.invoke("walk.integrity",id=name,**kw)
        def run(*ops,rev=None):
            return c.invoke("walk.wall",changes=list(ops),expected_revision=get()["revision"] if rev is None else rev)
        invalid=0
        def reject(*ops,**kw):
            nonlocal invalid
            before=get()
            try:
                run(*ops,**kw)
            except MeshShadeError as exc:
                if kw: assert exc.code=="SceneChanged"
                assert get()==before
                invalid+=1
                return
            raise AssertionError(ops)
        baseline=get()
        assert baseline["summary"]["watertight"] and not baseline["issues"]
        reject(HOLE,repair("seal",99999,name=BOW))
        run(HOLE)
        a=get()
        assert [x["kind"] for x in a["issues"]]==["missing","loop"]
        assert get(start=1,limit=1)["issues"]==a["issues"][1:]
        reject(repair("seal"),rev=baseline["revision"])
        reject(repair("relax"))
        reject(repair("discard",face=51))
        reject(repair("seal",22))
        run(repair("protect"))
        assert all(r["protected"] for r in get()["issues"])
        reject(repair("seal"))
        reject(repair("seal",1))
        reject(dict(id=SHELL,topology=[dict(op="add_face",vertices=a["issues"][0]["points"],part=186)]))
        run(dict(id=SHELL,topology=[dict(op="split_edge",vertices=[13,25])]))
        assert get()["summary"]["protected_edges"]==4
        c.invoke("history.undo")
        run(repair("release"))
        run(repair("seal"))
        assert get()["summary"]==baseline["summary"]
        reset=dict(id=SHELL,reset=True)
        run(reset)
        run(dict(id=SHELL,topology=[dict(op="delete_edge",vertices=[13,35])]))
        reject(repair("seal"))  # Not planar
        run(reset)
        # A protected inner rim can be covered even if none of its vertices
        # are shared with the face being restored.
        outer=strip([[-4,-3,6],[4,-3,6],[0,3,6],[0,-4,7],
                     [-1,-1,6.0005],[1,-1,6.0005],[0,1,6.0005]],
                    [[0,1,2],[1,0,3],[4,5,6]])
        run(dict(id=SHELL,topology=outer+[dict(op="delete_face",face=120)]))
        inner=next(x for x in get()["issues"] if x["kind"]=="loop" and 76 in x["points"])
        run(repair("protect",inner["issue"]))
        reject(repair("seal"))
        run(repair("release",inner["issue"]))
        run(repair("seal"))
        assert not get()["summary"]["missing"]
        run(reset)
        run(QUAD)
        assert get()["summary"]["boundary_edges"]==4
        run(repair("seal"))
        assert get()["summary"]["watertight"]
        run(reset)
        run(FOLD)
        row=get()["issues"][0]
        assert row["kind"]=="crossing" and row["faces"]==[120,122] and not row["separate"]
        reject(repair("discard",face=121))
        run(repair("relax"))
        assert not get()["summary"]["intersecting_pairs"]
        run(reset)
        flat=strip([[-4,-3,6],[4,-3,6],[0,3,6],[-3,-2,6],[5,-2,6],[1,4,6]],[[0,1,2],[3,4,5]])
        run(dict(id=SHELL,topology=flat))
        assert get()["issues"][0]["kind"]=="overlap" and get()["summary"]["between_components"]==1
        reject(repair("relax"))
        run(repair("discard",face=120))
        assert not get()["summary"]["overlaps"]
        run(reset)
        flipped=dict(op="add_face",part=186,vertices=[13,25,35])
        run(dict(id=SHELL,topology=HOLE["topology"]+[flipped]))
        assert get()["summary"]["winding"]==3
        run(repair("reverse",face=120))
        assert get()["summary"]["watertight"]
        run(dict(id=BOW,topology=[dict(op="delete_face",face=2362)],openings=[DOOR]))
        assert get(BOW)["issues"][0]["kind"]=="missing"
        run(repair("seal",name=BOW))
        item=c.invoke("walk.envelope",id=BOW)["items"][BOW]
        assert item["openings"]==[DOOR] and get(BOW)["summary"]["apertures"]==1
        assert item["topology"][-1]==dict(op="add_face",vertices=[1523,1524,1112],part=631)
        run(dict(id=BOW,topology=[dict(op="delete_face",face=2822)]))
        run(repair("seal",name=BOW))
        assert not get(BOW)["summary"]["missing"]
        outline=c.invoke("walk.structure")["items"]["deck.14"]["contours"]
        for n in (4,5): outline[0][n][0]+=10
        return outline,invalid


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        outline,ninvalid=inspect(app.parent/"bin/meshshade-cli.exe",project)
        select=key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
        select+=[dict(frame=26,text="0143")]+click(29,1140,214)+click(36,1160,634)
        focus=click(43,1322,138)+probe(50)
        gap=wall(1,HOLE)+select+focus
        mark=gap+click(52,1320,458)+probe(59)
        save=[dict(frame=61,ctrl=True,key="save"),dict(frame=63,ctrl=False,key="save",down=False)]
        hole,protected=replay("BordProtege",mark+save,115,sample)
        assert hole["integrity"]["missing"]==1 and hole["integrity"]["boundary_edges"]==3
        assert protected["integrity"]["protected_edges"]==3
        assert not protected["sync"]["cells"] and protected["samples"]==hole["samples"]
        reopen=select+focus+click(52,1320,458)+probe(59)+click(61,1130,458)+probe(68)
        reopen+=operation(70,"history.undo")+probe(74)+operation(76,"history.redo")+probe(80)
        marked,free,sealed,undo,redo=replay("FaceRestauree",reopen,use=sample)
        assert marked["integrity"]==protected["integrity"]
        assert free["integrity"]==undo["integrity"]==hole["integrity"]
        assert sealed["integrity"]==redo["integrity"] and sealed["integrity"]["watertight"]
        steps=wall(1,QUAD)+select+focus+click(52,1130,458)+probe(59)
        rim,cap=replay("BoucleFermee",steps)
        assert rim["integrity"]["boundary_edges"]==4 and cap["integrity"]["watertight"]
        folded=wall(1,FOLD)+select+focus
        pair,=replay("Intersection",folded)
        assert pair["integrity"]["self_intersections"]==pair["integrity"]["visible_pairs"]==1
        again,relaxed=replay("SculptureCorrigee",folded+click(52,1150,458)+probe(59))
        assert pair["integrity"]==again["integrity"]
        assert relaxed["integrity"]["self_intersections"]==relaxed["integrity"]["visible_pairs"]==0

        # A conflicting panel obstructs the selected destination. Remove exactly one face.
        discard=repair("discard",name=BOW,face=2822)
        steps=search("belvedere")+probe(14)+wall(16,GATE)+probe(20)+wall(22,discard)+probe(26)
        steps+=operation(28,"history.undo")+probe(32)+operation(34,"history.redo")+probe(38)
        origin,stop,go,back,again=replay("TrajetCorrige",steps)
        assert stop["blocked"] and not stop["samples"][0] and stop["walls"][0]
        assert go["samples"][0] and not go["walls"][0] and not go["blocked"]
        assert go["sync"]["rerouted"] and go["left"]==origin["left"]
        assert graph(stop)["faces"]==2825 and graph(go)["faces"]==2824
        for field in ("walls","samples","slabs","left","blocked"):
            assert stop[field]==back[field] and go[field]==again[field]

        # A new triangle is restored through a parametric cutout. The cut remains live
        # through two more geometry changes including a ten metre shift of the deck.
        door=dict(id=BOW,topology=PANEL,openings=[DOOR])
        remove=dict(id=BOW,topology=[dict(op="delete_face",face=2822)])
        put=repair("seal",name=BOW)
        steps=search("belvedere")+wall(15,door)+probe(19)+wall(21,remove)+probe(25)+wall(27,put)+probe(31)
        steps+=edit(33,dict(id="deck.14",contours=outline))+probe(37)
        steps+=wall(39,dict(id=BOW,openings=[CLOSED]))+probe(43)
        opened,removed,restored,moved,closed=replay("BaiePreservee",steps)
        assert graph(removed)["faces"]+1==graph(restored)["faces"]
        assert opened["walls"][:3]==restored["walls"][:3]==[False,True,True]
        assert opened["samples"]==restored["samples"] and restored["left"]==opened["left"]
        assert moved["walls"][3:6]==opened["walls"][:3] and moved["samples"][2]
        assert all(closed["walls"][3:6]) and not closed["samples"][2]
        network("PassageRestaure",[door,remove,put],[21,16,231,330],"walk.wall")
        network("IntersectionRetiree",[GATE,discard],[21,16,231,330],"walk.wall")
        variant=project.parents[1]/"Recette"/"corrections.json"
        if variant.exists():
            changes=json.loads(variant.read_text("utf8"))["changes"]
            a,b=replay("VarianteComparee",search("belvedere")+probe(14)+wall(16,*changes)+probe(20))
            loaded,=replay("VarianteRouverte",search("belvedere")+probe(14),
                           use=project.parents[1]/"Variante"/project.name)
            for k in ("walls","samples","slabs","left","blocked"):
                assert a[k]==b[k]==loaded[k]
            assert b["sync"]["building"]==loaded["sync"]["building"]
            assert b["sync"]["cells"]==0

    info=dict(scenarios=len(records),checks=sum(map(len,records.values())),
              comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
              invalid_edits=ninvalid,stale_rejected=True,project_unchanged=True,networks=networks,results=records)
    (dest/"etancheite.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
