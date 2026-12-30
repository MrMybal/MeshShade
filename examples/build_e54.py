# SPDX-License-Identifier: GPL-3.0-or-later
"""Enable 1e-54 m lining cuts on a separate copy of an editable lot 37 visit."""
import argparse
import json
from pathlib import Path
import shutil


def build(project, dest):
    data=json.loads(project.read_text("utf8"))
    if data["version"]!=42 or dest.suffix.lower()!=".meshshade" or any(
            dest.with_suffix(s).exists() for s in (".meshshade",".walk",".assets")):
        raise ValueError("Expected a lot 37 project and unused destination")
    env=data["walk_layout"]["building"]["envelope"]
    if env["seal"].get("cut_step_m")!=1e-51 or not env["seal"].get("subquectometres"):
        raise ValueError("Expected a lining with a step of 1e-51 m")
    # Keep physical positions, including protected vents and source cuts.
    # A signed integer or a canonical decimal string never passes through float.
    for layer in ("source","edits"):
        for panel in env[layer].values():
            for row in panel.get("lining_cuts",[]):
                if "offset_steps" in row:
                    raw=row["offset_steps"]
                    if type(raw) not in (int,str) or len(str(raw))>47:
                        raise ValueError("Invalid offset_steps")
                    count=int(raw)
                    if str(count)!=str(raw) or abs(count)>10**45:
                        raise ValueError("Invalid offset_steps")
                    row["offset_steps"]=str(count*1000)
    env["seal"]["cut_step_m"]=1e-54
    data["version"]=43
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
