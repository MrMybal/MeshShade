# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-57 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project
from visit_e48 import check_jambs
from visit_e51 import check_passage_ui
from visit_e54 import check_adjustments, check_rotations
from visit_e45 import check_precision, check_conversion


def check_upgrade(app,previous,dest):
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e57 import build
    check_conversion(app,previous,dest,build,57,43)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 43 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),57)
    check_precision(args.dest.resolve(),57)
    check_jambs(args.app.resolve(),args.project.resolve(),args.dest.resolve(),57)
    check_passage_ui(args.app.resolve(),args.project.resolve(),args.dest.resolve(),57)
    check_adjustments(args.app.resolve(),args.project.resolve(),args.dest.resolve(),57)
    check_rotations(args.app.resolve(),args.project.resolve(),args.dest.resolve(),57)
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
