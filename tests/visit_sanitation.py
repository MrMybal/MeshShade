# SPDX-License-Identifier: GPL-3.0-or-later
"""Native acceptance test on the rebuilt assembly, including protected seams and edited passages."""
from pathlib import Path
import argparse
import json
from collections import Counter
from visit_levels import Client, MeshShadeError, visit_fixture, operation, edit, click, key, search
from visit_walls import DOOR, CLOSED, wall
from visit_topology import BOW, probe, graph
from visit_integrity import SHELL, HOLE, FOLD, QUAD, strip, repair


def select(code):
    return (key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
            +[dict(frame=26,text=code)]+click(29,1140,214)+click(36,1160,634)+click(43,1322,138)+probe(50))


def validate(cli,project,dest):
    with Client(cli) as c:
        scene=c.invoke("scene.open",path=str(project))
        report=c.invoke("walk.integrity")
        totals=Counter()
        assert len(report["modules"])==627
        for module,row in report["modules"].items():
            totals.update(row)
            assert row["assembly_closed"] and row["closed_oriented"] and not row["defects"],(module,row)
            assert row["assembly_pairs"]==row["intersecting_pairs"] and not row["self_intersections"]
        (dest/"inventaire.json").write_text(json.dumps(report,indent=2),"utf8")
        def read():return c.invoke("walk.integrity",id=BOW,limit=1)
        def run(*ops):return c.invoke("walk.wall",expected_revision=read()["revision"],changes=list(ops))
        ref=read()
        pair=ref["issues"][0]
        assert pair["assembly"] and len(set(pair["bodies"]))==2
        try:run(repair("discard",name=BOW,face=pair["faces"][0]))
        except MeshShadeError:assert read()==ref
        else:raise AssertionError("Protected assembly was removed")
        mesh=c.invoke("walk.topology",id=BOW,limit=1)
        first,count=mesh["next_vertex"],mesh["next_face"]
        assert mesh["faces"]==count
        # A disjoint added panel that collides with another cannot inherit a source joint.
        gate=strip([[-4.195,y,z] for y in (-2.4,2.4) for z in (-5.49,-1.98)],
                   [[0,2,3],[0,3,1]],first,631)
        cross=strip([[-6,1.6,-5.45],[-3.9,1.6,-5.45],[-4.8,1.6,-3.5]],[[0,1,2]],first+4,631)
        bad=dict(id=BOW,topology=gate+cross)
        run(bad)
        found=read()
        assert found["issues"][0]["faces"]==[count,count+2] and not found["issues"][0]["assembly"]
        assert found["summary"]["unclassified_pairs"]==1
        assert found["summary"]["assembly_pairs"]==ref["summary"]["assembly_pairs"]
        discard=repair("discard",name=BOW,face=count)
        run(discard)
        assert not read()["summary"]["unclassified_pairs"]
        outline=c.invoke("walk.structure")["items"]["deck.14"]["contours"]
        for n in (4,5):outline[0][n][0]+=10
        return dict(totals=totals,source_pair=pair,added_pair=found["issues"][0]),gate,bad,discard,outline,count


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        info,gate,bad,discard,outline,count=validate(app.parent/"bin/meshshade-cli.exe",project,dest)
        assembled,=replay("Assemblage",select("0428"))
        assert assembled["integrity"]["assembly_closed"] and not assembled["integrity"]["visible_review"]
        mark=wall(1,HOLE)+select("0143")+click(52,1320,458)+probe(59)
        save=[dict(frame=61,ctrl=True,key="save"),dict(frame=63,ctrl=False,key="save",down=False)]
        gap,protected=replay("BordConserve",mark+save,125,sample)
        assert gap["integrity"]["boundary_edges"]==3 and protected["integrity"]["protected_edges"]==3
        actions=select("0143")+click(52,1320,458)+probe(59)+click(61,1130,458)+probe(68)
        keep,free,closed=replay("BordRestaure",actions,use=sample)
        assert keep["integrity"]==protected["integrity"] and free["integrity"]==gap["integrity"]
        assert closed["integrity"]["assembly_closed"]
        for title,op,field,before_count in [("PliCorrige",FOLD,"self_intersections",1),
                                             ("ContourCorrige",QUAD,"boundary_edges",4)]:
            first,last=replay(title,wall(1,op)+select("0143")+click(52,1150,458)+probe(59))
            assert first["integrity"][field]==before_count and last["integrity"][field]==0
        steps=search("belvedere")+probe(14)+wall(16,bad)+probe(20)+wall(22,discard)+probe(26)
        steps+=operation(28,"history.undo")+probe(32)+operation(34,"history.redo")+probe(38)
        origin,stop,go,back,again=replay("Belvedere",steps)
        assert stop["blocked"] and not stop["samples"][0] and stop["walls"][0]
        assert go["samples"][0] and not go["walls"][0] and not go["blocked"]
        assert go["sync"]["rerouted"] and go["left"]==origin["left"]
        for field in ("walls","samples","slabs","left","blocked"):
            assert stop[field]==back[field] and go[field]==again[field]
        door=dict(id=BOW,topology=gate,openings=[DOOR])
        remove=dict(id=BOW,topology=[dict(op="delete_face",face=count)])
        put=repair("seal",name=BOW)
        steps=search("belvedere")+wall(15,door)+probe(19)+wall(21,remove)+probe(25)+wall(27,put)+probe(31)
        steps+=edit(33,dict(id="deck.14",contours=outline))+probe(37)
        steps+=wall(39,dict(id=BOW,openings=[CLOSED]))+probe(43)
        opened,removed,restored,moved,closed=replay("Passage",steps)
        assert graph(removed)["faces"]+1==graph(restored)["faces"]
        assert opened["walls"][:3]==restored["walls"][:3]==[False,True,True]
        assert opened["samples"]==restored["samples"] and restored["left"]==opened["left"]
        assert moved["walls"][3:6]==opened["walls"][:3] and moved["samples"][2]
        assert all(closed["walls"][3:6]) and not closed["samples"][2]
        network("Baie",[door,remove,put],[21,16,231,330],"walk.wall")
        network("Intersection",[bad,discard],[21,16,231,330],"walk.wall")
    info.update(scenarios=len(records),checks=sum(map(len,records.values())),
        comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
        networks=networks,results=records,project_unchanged=True)
    (dest/"assainissement.json").write_text(json.dumps(info,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info["scenarios"],info["checks"],info["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
