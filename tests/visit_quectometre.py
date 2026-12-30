# SPDX-License-Identifier: GPL-3.0-or-later
"""Quectometre defects, protected vents, F8 history and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square
from visit_yoctometre import check_large_offsets


def check_full_panel(app,project,dest,subquecto=False,step_exponent=0):
    """Fill all 16 cut slots. All centres in each run round to one global point."""
    import json
    from visit_levels import Client, visit_fixture
    from visit_microleaks import cut, ARM
    from visit_seal import inspect

    if step_exponent: suffix,tag,unit=f"E{step_exponent}","steps",10**step_exponent
    elif subquecto: suffix,tag,unit="Subquecto","subqm",10**33
    else: suffix,tag,unit="Quecto","qm",10**30
    stages=[]
    with visit_fixture(app,project,dest) as (sample,_,_,_,_,before), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(sample))
        for sign in (-1,1):
            rows=[dict(cut(0,.12,.58,1/unit,.12,32,i%4==0),
                       **{"offset_"+tag:str(sign*(unit//10**6-2*i))})
                  for i in range(16)]
            if sign<0:
                rows.reverse()
            vents=[row for row in rows if row["protected"]]
            for count in (12,6,0):
                revision=client.invoke("walk.seal")["revision"]
                client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
                client.invoke("scene.save",path=str(sample))
                client.invoke("scene.open",path=str(sample))
                assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
                report=inspect(app,sample,sample.parent/"panel.json")
                gaps=report["fine_gaps"]
                assert report["air_links"]==len(gaps)==count and report["satisfactory"]==(not count)
                assert report["protected_cuts"]==4 and [row for row in rows if row["protected"]]==vents
                assert report["ports"]==9 and not report["obstructed"]
                assert report["exposed_after"]==(17 if count else 0)
                assert all(g["closed_loop"] and abs(g["width_"+tag]-1)<.001 for g in gaps)
                assert len({tuple(g["point"]) for g in gaps})==int(bool(count))
                assert sorted(g["cuts"] for g in gaps)==[[i] for i,row in enumerate(rows) if not row["protected"]]
                stages.append(dict(sign=sign,cuts=rows,contours=gaps,air_links=report["air_links"],
                                   protected_cuts=report["protected_cuts"],exposed_after=report["exposed_after"]))
                # Remove alternate detected slots, then the remaining defects.
                remove=sorted(g["cuts"][0] for g in gaps)
                if count==12:
                    remove=remove[::2]
                rows=[row for i,row in enumerate(rows) if i not in remove]
    result=dict(stages=stages,checks=len(stages),files=before,unchanged=True)
    (dest/("PanneauComplet"+suffix+".json")).write_text(json.dumps(result,ensure_ascii=False,indent=2),"utf8")
    print("Both full panels repaired in two steps, four protected vents retained")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    paths=args.app.resolve(),args.project.resolve(),args.dest.resolve()
    check(*paths,quecto=True)
    check_coincident(*paths,quecto=True)
    check_saved_square(*paths,quecto=True)
    check_large_offsets(*paths,quecto=True)
    check_full_panel(*paths)
