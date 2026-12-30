# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-39 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project


def check_upgrade(app,previous,dest):
    """Preserve signed offsets and protected openings on a copy of format 37."""
    import json
    import math
    import sys
    from visit_levels import Client, visit_fixture
    from visit_microleaks import cut, ARM
    from visit_seal import inspect
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e39 import build

    limit=10**30
    shifts=[str(limit),str(limit-3),str(-limit),str(-limit+3),-3,0]
    rows=[dict(cut(0,.12,.58,1e-36,.12,32,i%2==0),offset_steps=delta)
          for i,delta in enumerate(shifts)]
    with visit_fixture(app,previous,dest) as (sample,_,_,_,_,before), Client(app.parent/"bin/meshshade-cli.exe") as client:
        loaded=client.invoke("scene.open",path=str(sample))
        client.invoke("walk.wall",expected_revision=loaded["revision"],changes=[dict(id=ARM,lining_cuts=rows)])
        client.invoke("scene.save",path=str(sample))
        original=inspect(app,sample,sample.parent/"initial.json")
        upgraded=sample.parent/"upgraded"/sample.name
        build(sample,upgraded)
        client.invoke("scene.open",path=str(upgraded))
        state=client.invoke("walk.seal")
        expected=[dict(row,offset_steps=str(int(row["offset_steps"])*1000)) for row in rows]
        assert state["minimum_cut_m"]==1e-39 and state["cuts"]=={ARM:expected}
        converted=inspect(app,upgraded,sample.parent/"converted.json")
        assert original["protected_cuts"]==converted["protected_cuts"]==3
        assert original["air_links"]==converted["air_links"]==3
        errors=[]
        def ordered(report):
            return sorted(report["fine_gaps"],key=lambda g:g["cuts"])
        for left,right in zip(ordered(original),ordered(converted),strict=True):
            assert left["cuts"]==right["cuts"] and left["origin_m"]==right["origin_m"]
            assert abs(left["width_steps"]-1)<.001 and abs(right["width_steps"]-1000)<.001
            fields=("local_m","local_residual_m","local_tail_m")
            error=math.hypot(*(math.fsum(left[k][i]-right[k][i] for k in fields) for i in range(3)))*1e39
            assert error<.01,error
            errors.append(error)
        assert len(errors)==3
        vents=expected[::2]
        client.invoke("walk.wall",expected_revision=state["revision"],changes=[dict(id=ARM,lining_cuts=vents)])
        client.invoke("scene.save",path=str(upgraded))
        client.invoke("scene.open",path=str(upgraded))
        assert client.invoke("walk.seal")["cuts"]=={ARM:vents}
        repaired=inspect(app,upgraded,sample.parent/"repaired.json")
        assert repaired["satisfactory"] and repaired["protected_cuts"]==3
        assert not repaired["obstructed"] and repaired["ports"]==9 and not repaired["exposed_after"]
    report=dict(files=before,unchanged=True,offsets_before=shifts,offsets_after=[r["offset_steps"] for r in expected],
                centre_errors_steps=errors,protected_after=vents,air_links_after=repaired["air_links"])
    (dest/"MigrationE39.json").write_text(json.dumps(report,indent=2),"utf8")
    print("Format 37 to 38: signed positions preserved and all three vents retained")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 37 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),39)
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
