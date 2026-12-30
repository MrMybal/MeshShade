# SPDX-License-Identifier: GPL-3.0-or-later
"""One schema and one verification workflow across unrelated scales and programmes."""
import copy
import math
from pathlib import Path
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
from build_layouts import CASES, Client, checked_save, create, export, read_plan
from meshshade_sdk import MeshShadeError


def refused(c,tool,**args):
    before=c.invoke("plan.inspect")
    try:
        c.invoke(tool,**args)
    except MeshShadeError:
        assert c.invoke("plan.inspect")==before
        return
    raise AssertionError((tool,args))


def faults(r):
    return [path["id"] for path in r["walks"]+r["routes"] if not path["clear"]]


def exercise(c,root,name,upper,z,count,stair,slab,dy):
    call=c.invoke
    r=create(c,name)
    assert r["clear"] and len(r["walks"])==2 and len(r["cuts"])==1
    assert "arms" not in r and "flights" not in r
    ids=r["bindings"]
    rev=r["revision"]
    cut=r["cuts"][0]
    assert cut["slab"]==slab and cut["reservation"]==stair
    x0,y0,x1,y1=cut["bounds"]
    lo,hi=cut["z"]
    # The same slab must have a void over the stairs and a full landing beyond them.
    def vertical(x):
        return call("plan.sweep_box",start=[x,(y0+y1)/2,hi+.06],end=[x,(y0+y1)/2,lo-.06],size=[.04]*3)
    assert vertical((x0+x1)/2)["clear"]
    assert vertical(x1+.17)["hit"]["id"]==ids[slab]
    cutlines=call("plan.section",component=slab,axis="y",coordinate=(y0+y1)/2)["segments"]
    assert cutlines and all(not x0+.001<(s["a"][0]+s["b"][0])/2<x1-.001 for s in cutlines)
    for path in r["walks"]:
        assert call("plan.validate",route=path["id"])["walks"]==[path]
        stages=path["stages"]
        assert all(math.dist(a["end"],b["start"])<1e-6 for a,b in zip(stages,stages[1:]))
        def sample(t):
            return call("plan.sample",route=path["id"],progress=t)["position"]
        assert math.dist(sample(0),stages[0]["start"])<1e-6
        assert math.dist(sample(1),stages[-1]["end"])<1e-6
        for i,s in enumerate(stages):
            if s["kind"]!="stair":
                assert s["max_gap"]<=.001
                continue
            assert s["steps"]==count and math.isclose(s["arrival"][2],z)
            span=s["end_m"]-stages[i-1]["end_m"]
            for k in range(count):
                t=(.10+(k+.5)*s["tread"])/(x1-x0+.20)
                pos=sample((stages[i-1]["end_m"]+t*span)/path["length_m"])
                assert math.isclose(pos[2],s["start"][2]+s["rise"]*(k+1),abs_tol=1e-6)
    case=CASES[name]
    changed=[dict(id=upper,elevation=z+dy),dict(id=stair,steps=count+2)]
    fault=call("plan.preview",changes=[case["change"]],expected_revision=rev,request_id=1)
    good=call("plan.preview",changes=changed,expected_revision=rev,request_id=2)
    assert faults(fault)==[case["blocked"]] and good["clear"]
    assert call("plan.validate")==r
    assert good["bindings"]==ids and math.isclose(good["cuts"][0]["z"][1],z+dy)
    assert math.isclose(good["stairs"][0]["rise"]*(count+2),z+dy-r["walks"][-1]["stages"][0]["start"][2])
    refused(c,"plan.apply",changes=changed+[dict(case["change"],width=150)],expected_revision=rev)
    next_report=call("plan.apply",changes=changed,expected_revision=rev)
    assert next_report["bindings"]==ids and next_report["clear"]
    refused(c,"plan.apply",changes=[case["change"]],expected_revision=rev)
    assert call("history.undo")["changed"]
    assert call("plan.validate")["cuts"]==r["cuts"]
    assert call("history.redo")["changed"]
    reread=checked_save(c,root,name)
    assert reread["bindings"]==ids and reread["clear"] and reread["cuts"]==next_report["cuts"]
    assert export(c,root,name)["placements"]>len(ids)
    print(name,len(ids),"components, stair landing, section, previews, undo, redo, save and GLB OK")


def negative(c):
    call=c.invoke
    r=create(c,"Atelier")
    # Independent defects on a second storey, in the floor, and in an invisible object.
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="Entree",width=.92)])
    assert faults(test)==["Visite","Fabrication"]
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="Parvis",bounds=[0,-2.4,18,-.25])])
    assert test["walks"][0]["first"]["code"]=="walk.floor"
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="Visite",width=1.48),
              dict(id="Volee",bounds=[4,4.55,10.4,5.85])])
    assert test["walks"][0]["first"]["code"]=="stair.width"
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="Traverse01",x=7.1)])
    assert test["stairs"][0]["code"]=="stair.headroom"
    i=call("mesh.add",type="box",dimensions=[.02,.16,.22],position=[14.42,5.2,4.86])["id"]
    call("object.visibility",id=i,visible=False)
    test=call("plan.validate")
    assert faults(test)==["Visite"] and test["walks"][0]["first"]["object"]==i
    r=create(c,"Soute")
    assert call("plan.sample",route="Ravitaillement",progress=1)["position"]==[0,14.8,-2.4]
    assert math.isclose(r["routes"][0]["passage"]["left_gap"],.74)
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="Sas",open=False)])
    assert faults(test)==["Ravitaillement"] and test["routes"][0]["first"]["code"]=="opening.closed"
    test=call("plan.preview",expected_revision=r["revision"],changes=[dict(id="CoursivePorte",width=.82)])
    assert faults(test)==["Inspection"]
    print("Gaps, hidden obstacles, narrowed stairs, headroom and closed hatch detected")


def independent(c):
    # No freight keys, legacy IDs, station template or fixed altitude. Walk downstairs too.
    p=read_plan("Atelier")
    p["walks"][0]["points"].reverse()
    p["levels"][0]["elevation"]+=11.25
    p["levels"][1]["elevation"]+=11.25
    p["frames"][0]["id"]="other"
    for level in p["levels"]:
        level["frame"]="other"
    c.invoke("scene.new",reset_history=True)
    rev=c.invoke("plan.inspect")["revision"]
    wrong=copy.deepcopy(p)
    wrong["walks"][0]["points"]=[wrong["walks"][0]["points"][0],wrong["walks"][0]["points"][-1]]
    refused(c,"plan.apply",expected_revision=rev,plan=wrong)
    r=c.invoke("plan.apply",expected_revision=rev,plan=p)
    assert r["clear"] and math.isclose(c.invoke("plan.sample",route="Visite",progress=1)["position"][2],11.25)
    print("Descending path and translated storeys OK")


if __name__=="__main__":
    with Client(str(Path(sys.argv[1]).resolve())) as c,tempfile.TemporaryDirectory() as d:
        exercise(c,Path(d),"Atelier","Etage",3.6,20,"Volee","Plancher",.36)
        exercise(c,Path(d),"Soute","Coursive",.6,15,"Echelle","Galerie",.30)
        negative(c)
        independent(c)
