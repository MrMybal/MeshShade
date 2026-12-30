# SPDX-License-Identifier: GPL-3.0-or-later
"""Enable quectometre lining cuts on a separate copy of an editable lot 29 visit."""
import argparse
import json
from pathlib import Path
import shutil


def build(project, dest):
    data=json.loads(project.read_text("utf8"))
    if data["version"]!=34 or dest.suffix.lower()!=".meshshade" or any(
            dest.with_suffix(s).exists() for s in (".meshshade",".walk",".assets")):
        raise ValueError("Expected a lot 29 project and unused destination")
    env=data["walk_layout"]["building"]["envelope"]
    if not env["seal"].get("rontometres"):
        raise ValueError("This project has no rontometre lining")
    env["seal"]["quectometres"]=True
    data["version"]=35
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
