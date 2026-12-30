# SPDX-License-Identifier: GPL-3.0-or-later
"""Enable hull inspection and repair on a separate copy of a topology project."""
from pathlib import Path
import argparse
import json
import shutil


def prepare(src,dest):
    data=json.loads(src.read_text("utf8"))
    env=data["walk_layout"]["building"]["envelope"]
    if data["version"]!=22 or not env.get("topology"):
        raise ValueError("Expected an editable version 22 project")
    if src.name!=dest.name or any(p.exists() for p in (dest,dest.with_suffix(".walk"),dest.with_suffix(".assets"))):
        raise ValueError("Keep the filename and use a new destination")
    data["version"]=23
    env["integrity"]=True
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    args=parser.parse_args()
    prepare(args.source,args.destination)
