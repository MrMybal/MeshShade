# SPDX-License-Identifier: GPL-3.0-or-later
"""Attach the original deck and shaft datums to a separate copy of a lot 11 project."""
import argparse
import json
from pathlib import Path
import shutil
import struct


def prepare(src, dest):
    if src.name!=dest.name or src.resolve()==dest.resolve():
        raise ValueError("Use a new folder, keeping the project filename")
    data=json.loads(src.read_text("utf8"))
    if data["version"]!=16 or data["walk_layout"]["changes"]:
        raise ValueError("Expected the reference lot 11 project")
    with src.with_suffix(".walk").open("rb") as stream:
        magic,n=struct.unpack("<8sI",stream.read(12))
        if magic!=b"MSWALK03":
            raise ValueError("Expected editable walk")
        doc=json.loads(stream.read(n))
    w,h,s,x,y=doc["grid"]
    refs={}
    decks={}
    for i,z in enumerate(doc["levels"]):
        key=f"deck.{i+1:02d}"
        refs[key]=dict(type="level",z=z,name=f"Pont {z:+g} m")
        decks[z]=key
    for key,c in data["walk_layout"]["catalogue"].items():
        if c["kind"]!="lift":
            continue
        width={"Proue":5.08,"Tour de contrôle":11.72}.get(c["name"],6.08)
        refs[key]=dict(type="shaft",name=c["name"],x=c["x"],y=c["y"],yaw=c["yaw"],
                       width=width,depth=width,speed=1.,enabled=True,closed=[],
                       levels=[decks[z] for z in c["stops"]])
    data["walk_layout"]["building"]=dict(source=refs,edits={},bounds=[-x,-y,w/s-x,h/s-y])
    data["version"]=17
    dest.parent.mkdir(parents=True,exist_ok=True)
    if dest.exists():
        raise FileExistsError(dest)
    shutil.copyfile(src.with_suffix(".walk"),dest.with_suffix(".walk"))
    shutil.copytree(src.with_suffix(".assets"),dest.with_suffix(".assets"))
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(",",":")),"utf8")
    print(dest,len(decks),len(refs)-len(decks))


if __name__=="__main__":
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument("source",type=Path)
    args.add_argument("destination",type=Path)
    options=args.parse_args()
    prepare(options.source,options.destination)
