# SPDX-License-Identifier: GPL-3.0-or-later
"""Adapt the segmented Plan 08 GLB and its validated walk masks to a MeshShade visit."""
import argparse
import base64
import json
import math
from pathlib import Path
import struct
import zlib

import numpy as np


# Glyph columns, bottom bit at the top. Signs remain geometry in the depth buffer.
LETTERS = dict(zip(" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ·", """
0000000000 3e5149453e 00427f4000 6251494946 2241494936 1814127f10
2745454539 3e49494932 0171090503 3649494936 264949493e
7e0909097e 7f49494936 3e41414122 7f4141221c 7f49494941 7f09090901
3e4149497a 7f0808087f 00417f4100 204040403f 7f08142241 7f40404040
7f020c027f 7f0408107f 3e4141413e 7f09090906 3e4151215e 7f09192946
2649494932 01017f0101 3f4040403f 1f2040201f 7f2018207f 6314081463
0304780403 6151494543 0008080000
""".split(), strict=True))


def quad(out, a, b, c, d, rgb):
    for p in (a, b, c, a, c, d):
        out.extend(struct.pack("<3f4B", *p, *rgb, 3))


def sign(label, w, h):
    out = bytearray()
    def rect(x, z, width, height, rgb, depth=-.008):
        quad(out, (x, depth, z), (x+width, depth, z), (x+width, depth, z+height),
             (x, depth, z+height), rgb)
    rect(-w/2, -h/2, w, h, (17, 36, 44), 0)
    rect(-w*.49, -h*.41, w*.014, h*.82, (255, 164, 49))
    size = min(h/11, w*.87/(6*len(label)))
    for i, char in enumerate(label):
        base = {"É":"E", "È":"E", "Ê":"E", "Ô":"O"}.get(char, char)
        cols = bytes.fromhex(LETTERS[base])
        for j, bits in enumerate(cols):
            x = size*(6*i+j+.5-3*len(label))
            ink = (255, 242, 211)
            for k in range(7):
                if bits & (1 << k):
                    rect(x, size*(2.5-k), size*1.01, size*1.01, ink)
            if (char in "ÔÊ" and j in (1, 2, 3)) or (char == "É" and j in (2, 3)) or (char == "È" and j in (1, 2)):
                high = j == (3 if char == "É" else 1 if char == "È" else 2)
                rect(x, size*(4.45 if high else 3.8), size, size*.7, ink)
    return out


def platform(r):
    out = bytearray()
    for dz, inset, color in ((.012, 0, (46, 63, 72)), (.023, .16, (255, 174, 54)), (.034, .25, (61, 82, 91))):
        s = r-inset
        quad(out, (-s,-s,dz), (s,-s,dz), (s,s,dz), (-s,s,dz), color)
    for i in range(-4, 5):
        x = i*.38
        quad(out, (x,-1.45,.04), (x+.04,-1.45,.04), (x+.04,1.45,.04), (x,1.45,.04), (25,42,49))
    return out


def build(folder, target, project=None, interiors=False):
    nav = json.loads((folder/"Travail/nav.json").read_text("utf8"))
    if not nav["valid"]:
        raise ValueError("Invalid source navigation")
    glb = (folder/"Confluence_08.glb").read_bytes()
    magic, version, total, length, kind = struct.unpack_from("<4sIII4s", glb)
    if (magic, version, total, kind) != (b"glTF", 2, len(glb), b"JSON"):
        raise ValueError("Expected a Plan 08 GLB")
    doc = json.loads(glb[20:20+length])
    layers = None
    if project:
        from visit_layers import Layers, anchors, rot
        layers = Layers(doc, project, interiors)
    if interiors and not project:
        raise ValueError("An editable layout needs a project")
    def read(index, fmt, n):
        acc = doc["accessors"][index]
        view = doc["bufferViews"][acc["bufferView"]]
        if view.get("byteStride") or acc.get("byteOffset") or view["byteLength"] != acc["count"]*np.dtype(fmt).itemsize*n:
            raise ValueError("Expected packed Plan 08 attributes")
        return np.frombuffer(glb, fmt, count=n*acc["count"], offset=28+length+view.get("byteOffset", 0)).reshape(-1, n)

    blobs, items, parts = [], [], []
    def register(data):
        blobs.append(data)
        return len(blobs)-1
    for index, mesh in enumerate(doc["meshes"]):
        group = []
        for p in mesh["primitives"]:
            pos = read(p["attributes"]["POSITION"], "<f4", 3)
            col = read(p["attributes"]["COLOR_0"], "u1", 4)
            mode = p["material"]
            if "indices" in p or mode not in (0, 1, 2) or not np.isfinite(pos).all():
                raise ValueError("Expected non-indexed triangles with vertex colors")
            v = np.empty(len(pos), dtype=[("p","<f4",3),("c","u1",4)])
            v["p"] = pos[:, (0, 2, 1)] * [1, -1, 1]
            v["c"] = col
            v["c"][:, 3] = 4 if not mode and mesh["extras"]["family"] == "kit" else mode
            if not mode and mesh["name"].startswith("Cabine mobile / "):
                v["c"][:, 3] = 6  # Give cabin walls priority over coincident shaft panels.
            if interiors and mesh["name"].startswith("Cabine mobile / "):
                car=int(mesh["name"].split("/")[1])-1
                v["p"][:,:2]=v["p"][:,:2]@rot(-nav["lifts"][car]["angle"])
            if layers:
                v = layers.separate(index, mesh, v)
            if len(v):
                group.append(register(v.tobytes()))
        parts.append(group)
    catalogue, bindings = {}, {}
    def component(key, name, kind, xyz, yaw, start, **fields):
        if not interiors or len(items)==start:
            return
        if key in catalogue:
            raise ValueError(f"Duplicate placement {key}")
        catalogue[key]=dict(name=name,kind=kind,x=xyz[0],y=xyz[1],z=xyz[2],yaw=yaw,**fields)
        bindings[key]=list(range(start,len(items)))
    for index,node in enumerate(doc["nodes"]):
        mesh = doc["meshes"][node["mesh"]]
        x, z, ny = node["translation"]
        rx, ry, rz, rw = node["rotation"]
        if rx or rz or "scale" in node or "matrix" in node:
            raise ValueError("Unexpected node transform")
        car = int(mesh["name"].split("/")[1])-1 if mesh["name"].startswith("Cabine mobile / ") else -1
        first=len(items)
        yaw=math.degrees(2*math.atan2(ry, rw))
        if interiors and car>=0:
            yaw=nav["lifts"][car]["angle"]
        for part in parts[node["mesh"]]:
            items.append([part, x, -ny, z, yaw, car])
        family=mesh["extras"]["family"]
        if family=="kit":
            key=node["name"].replace(" / ",".").replace(" ",".").lower()
            component(key,node["name"].split(" / ")[-1].capitalize(),"furniture",[x,-ny,z],yaw,first)
        elif family=="interieur" and car<0:
            component(f"room.{node['mesh']}",mesh["name"],"interior",[x,-ny,z],yaw,first)
    panels = {}
    for index,(name, x, y, z, yaw, w, h, arm) in enumerate(nav["signs"]):
        if layers and name in ("TRANSIT","FRET LOURD") and w==6.64:
            continue  # These signs were attached to the replaced decorative frames.
        key = (name, w, h)
        if key not in panels:
            panels[key] = register(sign(*key))
        items.append([panels[key], x, y, z, yaw, -1])
        component(f"sign.{index}",name,"sign",[x,y,z],yaw,len(items)-1)
    for i, lift in enumerate(nav["lifts"]):
        z = 0 if 0 in lift["stops"] else min(lift["stops"])
        size = {"Proue":2.54, "Tour de contrôle":5.86}.get(lift["name"], 3.04)
        items.append([register(platform(size)), *lift["xy"], z, lift["angle"], i])
        key=f"lift.{i+1:02d}"
        component(key,lift["name"],"lift",[*lift["xy"],z],lift["angle"],len(items)-1,
                  stops=lift["stops"],zone=["Escale","Chantiers","Résidence","Centre"][lift["arm"]])
        if interiors:
            bindings[key]=[j for j,item in enumerate(items) if item[5]==i]

    levels = sorted(nav["masks"], key=float)
    masks = [zlib.decompress(base64.b64decode(nav["masks"][z])) for z in levels]
    w, h, *_ = nav["grid"]
    if any(len(m)*8 != w*h for m in masks):
        raise ValueError("Invalid level mask size")
    zones = ["Escale", "Chantiers", "Résidence", "Centre"]
    for entry in nav["points"] + nav["lifts"]:
        entry["zone"] = zones[entry.pop("arm")]
    for point in nav["points"]:
        point["area"] = point["kind"] in {"Rue", "Hall"}
    origin = next(p for p in nav["points"] if p["name"] == "Rue des comptoirs" and p["zone"] == zones[0])
    header = dict(name="Confluence", source="Plan 3D 08", sky="orbital", grid=nav["grid"], levels=list(map(float, levels)),
                  lifts=nav["lifts"], points=nav["points"], start=[210, 1.5, 0, origin["region"], -.27],
                  meshes=[len(b)//16 for b in blobs], instances=items)
    fixed = layers.prepare(header, masks) if layers else []
    if interiors:
        state=json.loads(project.read_text("utf8"))
        if state["version"] not in (15,16):
            raise ValueError("Expected a station project")
        previous=state.get("walk_layout",{})
        if previous and previous["catalogue"]!=catalogue:
            raise ValueError("Layout changes require explicit migration")
        state["version"]=16
        state["walk_layout"]=dict(catalogue=catalogue,changes=previous.get("changes",{}))
        header["layers"]["layout"]=bindings
        header["layers"]["anchors"]=anchors(nav,bindings,items,blobs)
        print("Editable layout", {k:sum(c["kind"]==k for c in catalogue.values()) for k in ("interior","furniture","lift","sign")})
    data = json.dumps(header, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode()
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("wb") as stream:
        stream.write(struct.pack("<8sI", b"MSWALK03" if interiors else b"MSWALK02" if layers else b"MSWALK01", len(data)))
        stream.write(data)
        for block in masks + fixed + blobs:
            stream.write(block)
    if interiors:
        project.write_text(json.dumps(state,ensure_ascii=False,separators=(",",":"),allow_nan=False),"utf8")
    print(target, target.stat().st_size, "bytes,", len(items), "instances,", len(blobs), "mesh parts")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("plan", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--project", type=Path, help="Bind editable station parts to the current document")
    parser.add_argument("--interiors",action="store_true",help="Create an editable layout in the supplied project copy")
    args = parser.parse_args()
    build(args.plan, args.output, args.project,args.interiors)
