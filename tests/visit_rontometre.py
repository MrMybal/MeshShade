# SPDX-License-Identifier: GPL-3.0-or-later
"""Rontometre defects, protected vents, F8 history and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square
from visit_yoctometre import check_large_offsets


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    paths=args.app.resolve(),args.project.resolve(),args.dest.resolve()
    check(*paths,ronto=True)
    check_coincident(*paths,ronto=True)
    check_saved_square(*paths,ronto=True)
    check_large_offsets(*paths,ronto=True)
