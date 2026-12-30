# SPDX-License-Identifier: GPL-3.0-or-later
"""Picometre cuts, air probes, selective repairs, F8 and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve(),pico=True)
