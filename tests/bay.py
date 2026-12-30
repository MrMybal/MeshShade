# SPDX-License-Identifier: GPL-3.0-or-later
"""Native threshold regression. The full FBX round trip runs in build_travee.py with Blender."""
from pathlib import Path
import math
import os
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
from build_travee import (Client, check, close, compare_station, demonstration, make,
                          modules, objects, pass_load, reference, sweep)
from meshshade_sdk import MeshShadeError


def test_sweep(c):
    call=c.invoke
    i=call("mesh.add",type="box",dimensions=[.02,1,1],position=[2,0,1])["id"]
    call("mesh.array",id=i,count=2,step=[0,5,0])
    call("object.visibility",id=i,visible=False)
    rev=call("plan.inspect")["revision"]
    a,b,h=[-10,5,1],[10,5,1],[.4,.4,.4]
    r=sweep(c,a,b,h)
    assert r["hit"]["id"]==i and close(r["centre"],[1.79,5,1])
    assert abs(r["fraction"]-11.79/20)<1e-6 and r["revision"]==rev
    assert sweep(c,a,b,h,ignore=i)["clear"]
    assert sweep(c,[2,0,1],[2,0,1],[.01]*3)["fraction"]==0
    assert sweep(c,[1.6,0,1],[1.6,0,1],h)["clear"]
    for size,options in [([1,0,1],{}),([1,2,-1],{}),(h,{"ignore":i+1})]:
        try:
            sweep(c,a,b,size,**options)
        except MeshShadeError:
            pass
        else:
            raise AssertionError("Invalid probe accepted")
    assert call("plan.inspect")["revision"]==rev
    call("object.transform",id=i,rotation=[0,0,90],scale=[1,2,1])
    assert close(sweep(c,a,b,h)["centre"],[.8,5,1])


def test_kit(cli,folder):
    with Client(str(cli)) as c:
        test_sweep(c)
        ref=reference()
        original=compare_station(c,ref,arm_only=bool(os.environ.get("MESHSHADE_TEST_NO_RADIAL")))
        records,report=make(c,folder,modules(),ref)
        assert len(records)==len(report["substitutions"])==15
        assert sum(len(p["ucx"]) for p in records)==27
        assert len(set(m["name"] for m in records))==15
        assert report["Conception"]==report["Collisions"]==report["Travee-17"]
        for key in ("width_m","height_m","left_m","right_m","freight_m"):
            assert close(report["Travee-17"][key],original[key])
        assert report["Travee-17"]["lateral_margin_m"]==1.63
        assert report["Travee-17"]["upper_margin_m"]==1.98
        obs=objects(c)
        def pair(a,s,b,t):
            def sock(k,n):
                return next(v["world"] for v in obs["SM_T17_"+k]["sockets"] if v["name"]==n)
            x,y=sock(a,s),sock(b,t)
            assert close(x["position"],y["position"]) and close(x["normal"],[-v for v in y["normal"]])
        for k,letter,n in [("Ouest","G",16),("Est","D",18)]:
            pair(k,"Linteau","Linteau","Assise"+letter)
            pair(k,"Voisin","T"+str(n),"Seuil")
            pair(k,"Semelle","Sol17","Ancre"+str(n-16))
        table=obs["SM_T17_Table"]
        for socket,y in zip(table["sockets"],[-17.82,0,6]):
            assert math.isclose(socket["world"]["position"][1],y,abs_tol=1e-5)
        cycle=demonstration(c,folder)
        assert cycle["gate"]==222 and not pass_load(c,ref)["clear"]
        c.invoke("scene.open",path=str(folder/"Travee-17.meshshade"))
        assert check(c,ref)==report["Travee-17"]
        # A tiny hidden obstruction between the ends must invalidate the production clearance.
        i=c.invoke("mesh.add",type="box",dimensions=[.02,.02,.02],position=[-1,2.1,1.3])["id"]
        c.invoke("object.visibility",id=i,visible=False)
        assert pass_load(c,ref)["hit"]["id"]==i
        print("T17 profiles, 15 replacements, sockets, animation and hidden contacts verified")


if __name__=="__main__":
    cli=Path(sys.argv[1]).resolve()
    if len(sys.argv)==3:
        with Client(str(cli)) as client:
            client.invoke("scene.open",path=str(Path(sys.argv[2]).resolve()))
            print(check(client,reference()))
    else:
        with tempfile.TemporaryDirectory() as d:
            test_kit(cli,Path(d))
