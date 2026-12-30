# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-78 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion
from visit_e60 import check_origins, check_modules
from visit_e63 import check_arms, check_station
from visit_e66 import check_migrated_vents
from visit_e69 import check_frame_precision
from visit_e72 import check_four_sides


def check_signed_preview(app,project,dest):
    """Inspect the full signed offset and repair at each end of the range."""
    import json
    from visit_levels import visit_fixture, click
    from visit_microleaks import probe, wall, panel, ARM, cut
    from visit_seal import status

    bound=10**72
    step=1e-78
    samples=[]
    with visit_fixture(app,project,dest) as (_,replay,_,records,_,before):
        for sign,label in ((-1,"Negatif"),(1,"Positif")):
            offset=sign*bound
            vent=dict(cut(0,.12,.58,step,.12,32,True),offset_steps=str(offset-2*sign))
            gap=dict(cut(0,.12,.58,step,.12,32),offset_steps=str(offset))
            events=wall(1,dict(id=ARM,lining_cuts=[gap,vent]))+panel()
            events+=[dict(frame=43,mouse=[1220,194])]+probe(49)
            shown,=replay("Decalage"+label+"E78",events)
            current=status(shown)
            defect,=current["fine_gaps"]
            assert defect["cuts"]==[0] and abs(defect["width_steps"]-1)<1e-12
            assert current["protected_cuts"]==1
            same,fixed=replay("Reparation"+label+"E78",events+click(52,1110,311)+probe(60))
            assert status(same)==current and not status(fixed)["fine_gaps"]
            assert status(fixed)["protected_cuts"]==1 and not fixed["blocked"]
            assert not fixed["sync"]["cells"] and not fixed["sync"]["rerouted"]
            assert fixed["samples"]==shown["samples"] and fixed["walls"]==shown["walls"]
            samples.append(dict(offset_steps=str(offset),vent=vent))
    result=dict(records=records,files=before,unchanged=True,samples=samples,
                checks=sum(len(seq) for seq in records.values()))
    (dest/"DecalagesF8E78.json").write_text(json.dumps(result,indent=2),"utf8")


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e78 import build
    check_conversion(app,previous,dest,build,78,50)
    check_migrated_vents(app,previous,dest,build,78)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 50 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_precision(args.dest.resolve(),78)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_frame_precision(args.dest.resolve(),78)
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_arms(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_station(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_four_sides(args.app.resolve(),args.project.resolve(),args.dest.resolve(),78)
    check_signed_preview(args.app.resolve(),args.project.resolve(),args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
