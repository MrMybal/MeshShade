# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-69 m, saved vents, full panels, walking and collisions."""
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


def check_frame_precision(dest,exponent=69):
    """Measure signed displacements after the panel changes its anchor."""
    import json
    from decimal import Decimal, localcontext

    data=json.loads((dest/f"OriginesE{exponent}.json").read_bytes())
    fields=("local_m","local_residual_m","local_tail_m","local_guard_m","local_extra_m","local_remainder_m")
    def centre(g,n):
        return tuple(sum(Decimal.from_float(g[f][i]) for f in ("origin_m",*fields[:n])) for i in range(3))
    def distance(a,b):
        return sum((x-y)**2 for x,y in zip(a,b)).sqrt()*10**exponent

    rows=[]
    with localcontext() as ctx:
        ctx.prec=116
        for stage in data["stages"][:2]:
            groups={}
            for gap in stage["contours"]:
                idx,=gap["cuts"]
                spec=stage["cuts"][idx]
                key=(spec["face"],spec["u"],spec["v"],spec["angle"])
                groups.setdefault(key,[]).append((int(spec["offset_steps"]),gap))
            for key,group in groups.items():
                (first,a),(last,b)=sorted(group)
                assert last-first==4 and a["origin_m"]==b["origin_m"]
                full=distance(centre(a,6),centre(b,6))
                truncated=distance(centre(a,5),centre(b,5))
                assert abs(full-4)<Decimal("1e-12"),full
                rows.append(dict(face=key[0],u=key[1],v=key[2],angle=key[3],origin_m=a["origin_m"],
                                 expected_steps=last-first,measured_steps=str(full),
                                 error_steps=str(abs(full-4)),error_without_remainder_steps=str(abs(truncated-4))))
    assert len(rows)==6 and len({tuple(r["origin_m"]) for r in rows})==2
    result=dict(pairs=rows,max_error_steps=str(max(Decimal(r["error_steps"]) for r in rows)),
                max_error_without_remainder_steps=str(max(Decimal(r["error_without_remainder_steps"]) for r in rows)))
    (dest/f"DistancesE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Six spacings across two frames",result["max_error_steps"],result["max_error_without_remainder_steps"])


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e69 import build
    check_conversion(app,previous,dest,build,69,47)
    check_migrated_vents(app,previous,dest,build,69)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 47 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_precision(args.dest.resolve(),69)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_origins(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_frame_precision(args.dest.resolve())
    check_modules(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_arms(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    check_station(args.app.resolve(),args.project.resolve(),args.dest.resolve(),69)
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
