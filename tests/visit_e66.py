# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-66 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion
from visit_e60 import check_origins, check_modules
from visit_e63 import check_arms, check_station


def check_migrated_vents(app,previous,dest,build,exponent=66):
    """Repair one-step overcuts on both sides of vents saved at the previous scale."""
    import json
    from visit_levels import Client, visit_fixture
    from visit_microleaks import ARM, cut
    from visit_seal import inspect

    old_step=1/10**(exponent-3)
    source=[dict(cut(0,.12,.58,old_step,.12,32,True),offset_steps=str(sign*(10**(exponent-9)-1)))
            for sign in (-1,1)]
    vents=[dict(v,offset_steps=str(1000*int(v["offset_steps"]))) for v in source]
    stages=[]
    with (visit_fixture(app,previous,dest) as (sample,_,_,_,_,before),
          Client(app.parent/"bin/meshshade-cli.exe") as client):
        scene=client.invoke("scene.open",path=str(sample))
        client.invoke("walk.wall",expected_revision=scene["revision"],changes=[dict(id=ARM,lining_cuts=source)])
        client.invoke("scene.save",path=str(sample))
        old=sample.read_bytes()
        new=sample.parent/"upgraded"/sample.name
        build(sample,new)
        client.invoke("scene.open",path=str(new))
        assert client.invoke("walk.seal")["cuts"]=={ARM:vents}
        borders=[dict(v,protected=False,offset_steps=str(int(v["offset_steps"])+delta))
                 for v in vents for delta in (-1,1)]
        for defects in (borders,borders[1:3],[]):
            rows=vents+defects
            client.invoke("walk.wall",expected_revision=client.invoke("walk.seal")["revision"],
                          changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(new))
            client.invoke("scene.open",path=str(new))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,new,new.parent/"check.json")
            gaps=report["fine_gaps"]
            print("Migrated vents",len(defects),len(gaps),report["air_links"],flush=True)
            assert report["minimum_cut_m"]==1/10**exponent and report["protected_cuts"]==2
            assert report["satisfactory"]==(not defects) and report["ports"]==9 and not report["obstructed"]
            assert report["exposed_after"]==(17 if defects else 0)
            assert len(gaps)==report["air_links"]==len(defects)
            assert sorted(g["cuts"] for g in gaps)==[[i] for i in range(2,len(rows))]
            for g in gaps:
                assert g["closed_loop"] and abs(g["width_steps"]-1)<.001 and abs(g["length_mm"]-120)<.001
            stages.append(dict(cuts=rows,contours=gaps,air_links=report["air_links"],
                               protected=report["protected_cuts"],free_ports=report["ports"],
                               exposed=report["exposed_after"],satisfactory=report["satisfactory"]))
        assert sample.read_bytes()==old
    result=dict(files=before,unchanged=True,source=source,stages=stages)
    (dest/f"EventsMigresE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e66 import build
    check_conversion(app,previous,dest,build,66,46)
    check_migrated_vents(app,previous,dest,build)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 46 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_precision(args.dest.resolve(),66)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_arms(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    check_station(args.app.resolve(),args.project.resolve(),args.dest.resolve(),66)
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
