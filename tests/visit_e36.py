# SPDX-License-Identifier: GPL-3.0-or-later
"""Cuts of 1e-36 m, preserved vents, editable lining and pedestrian sync."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square
from visit_yoctometre import check_large_offsets
from visit_quectometre import check_full_panel
from visit_subquectometre import check_saved_vents


def check_threshold(app,project,dest,exponent=36):
    """Test both sides of the minimum and small squares at both offset limits."""
    import json
    import math
    from visit_levels import Client, MeshShadeError, visit_fixture
    from visit_microleaks import cut, ARM
    from visit_seal import inspect

    step=1/10**exponent
    results=[]
    with visit_fixture(app,project,dest) as (sample,_,_,_,_,before), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(sample))
        def put(rows):
            revision=client.invoke("walk.seal")["revision"]
            client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
        def square(n,reserved):
            return dict(cut(0,.12,.58,step,step,32,reserved),offset_steps=str(n))
        state=client.invoke("walk.seal")
        assert state["minimum_cut_m"]==step
        for key in ("width","height"):
            try:
                put([square(0,False),dict(square(2,True),**{key:math.nextafter(step,0.)})])
            except MeshShadeError:
                assert client.invoke("walk.seal")==state
            else:
                raise AssertionError("Accepted a cut below the project minimum")
        rows=[square(sign*(10**(exponent-6)-2*i),i==1) for sign in (-1,1) for i in range(3)]
        kept=[rows[1],rows[4]]
        for expected in (4,2,0):
            put(rows)
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,sample.parent/"squares.json")
            gaps=report["fine_gaps"]
            print("Squares",expected,len(gaps),report["air_links"],flush=True)
            assert report["air_links"]==len(gaps)==expected
            assert report["protected_cuts"]==2 and [r for r in rows if r["protected"]]==kept
            assert report["satisfactory"]==(not expected) and not report["obstructed"]
            assert report["exposed_after"]==(17 if expected else 0)
            assert sorted(g["cuts"] for g in gaps)==[[i] for i,r in enumerate(rows) if not r["protected"]]
            for g in gaps:
                assert g["closed_loop"] and all(abs(g[k]-1)<.001 for k in ("width_steps","length_steps","area_steps2"))
            results.append(dict(cuts=rows,contours=gaps,air_links=report["air_links"],
                                exposed_after=report["exposed_after"],protected_cuts=report["protected_cuts"]))
            if expected==4:
                rows=[rows[i] for i in (0,1,4,5)]
            else:
                rows=kept
    result=dict(files=before,unchanged=True,minimum_cut_m=step,rejected_below_m=math.nextafter(step,0.),stages=results)
    (dest/f"SeuilE{exponent}.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")


def check_project(app,project,dest,exponent):
    for test in (check,check_coincident,check_saved_square,check_large_offsets,check_full_panel,check_saved_vents):
        test(app,project,dest,step_exponent=exponent)
    check_threshold(app,project,dest,exponent)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),36)
