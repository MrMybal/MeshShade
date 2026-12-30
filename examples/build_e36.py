# SPDX-License-Identifier: GPL-3.0-or-later
"""Enable 1e-36 m lining cuts on a separate copy of an editable lot 31 visit."""
import argparse
import json
from pathlib import Path
import shutil


def build(project, dest):
    data=json.loads(project.read_text("utf8"))
    if data["version"]!=36 or dest.suffix.lower()!=".meshshade" or any(
            dest.with_suffix(s).exists() for s in (".meshshade",".walk",".assets")):
        raise ValueError("Expected a lot 31 project and unused destination")
    env=data["walk_layout"]["building"]["envelope"]
    if not env["seal"].get("subquectometres"):
        raise ValueError("This project has no subquectometre lining")
    env["seal"]["cut_step_m"]=1e-36
    data["version"]=37
    data["revision"]+=1
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(project.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(project.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    build(args.project,args.dest)
