# SPDX-License-Identifier: GPL-3.0-or-later
"""Build both facilities from plain v2 plans using the same MeshShade operations."""
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from meshshade_sdk import Client


CASES = {
    "Atelier": dict(view=([9,5,2.5],-1.18,.79,34),
                    change=dict(id="Bibliotheque",width=1.),blocked="Visite"),
    "Soute": dict(view=([0,6.8,-1],1.84,1.08,44),
                  change=dict(id="Sas",width=3.25),blocked="Ravitaillement")
}


def require(ok,detail):
    if not ok:
        raise ValueError(detail)


def read_plan(name):
    return json.loads(Path(__file__).with_name(name.lower()+".plan.json").read_bytes())


def write(file,data):
    file.write_text(json.dumps(data,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")


def create(client,name):
    client.invoke("scene.new",reset_history=True)
    spec=read_plan(name)
    report=client.invoke("plan.apply",plan=spec,expected_revision=client.invoke("plan.inspect")["revision"])
    target,yaw,pitch,distance=CASES[name]["view"]
    client.invoke("view.set",workspace="architecture",target=target,yaw=yaw,pitch=pitch,distance=distance)
    return report


def checked_save(c,folder,label):
    path=folder/(label+".meshshade")
    before=c.invoke("plan.inspect")
    objects=c.invoke("scene.inspect")["objects"]
    c.invoke("scene.save",path=str(path),binary=True)
    c.invoke("scene.open",path=str(path))
    after=c.invoke("plan.inspect")
    require(all(before[k]==after[k] for k in ("plan","bindings","cuts")),label)
    require(objects==c.invoke("scene.inspect")["objects"],"Round-trip mismatch "+label)
    return c.invoke("plan.validate")


def export(c,folder,label):
    path=folder/(label+".glb")
    result=c.invoke("mesh.export",path=str(path),up="y")
    data=path.read_bytes()
    signature,version,count,size,kind=struct.unpack_from("<4sIIII",data)
    require((signature,version,count,kind)==(b"glTF",2,len(data),0x4e4f534a),label)
    doc=json.loads(data[20:20+size])
    objects=c.invoke("scene.inspect")["objects"]
    placed=[node for node in doc["nodes"] if "mesh" in node]
    require(len(placed)==sum(o["array_count"] for o in objects),label+" preview geometry")
    triangles=sum(doc["accessors"][p["indices"]]["count"]//3 for node in placed
                  for p in doc["meshes"][node["mesh"]]["primitives"])
    require(triangles==sum(o["triangles"]*o["array_count"] for o in objects) and not result["warnings"],result)
    return dict(file=path.name,triangles=triangles,placements=len(placed),meshes=len(doc["meshes"]))


def package(executable,folder):
    folder.mkdir(exist_ok=True,parents=True)
    manifest=dict(schema="meshshade.layouts.1",unit="m",up="Z",plan_version=2,
                  glb_axes=["X","Z","-Y"],cases={})
    with Client(str(executable)) as c:
        for name,case in CASES.items():
            r=create(c,name)
            require(r["clear"],r)
            nominal=checked_save(c,folder,name)
            require(nominal["clear"] and nominal["bindings"]==r["bindings"],name)
            glb=export(c,folder,name)
            paths=nominal["walks"]+nominal["routes"]
            samples={p["id"]:[c.invoke("plan.sample",route=p["id"],progress=j/20)
                               for j in range(21)] for p in paths}
            sections=[]
            for stair in nominal["stairs"]:
                cut=c.invoke("plan.section",axis="y",coordinate=stair["arrival"][1])
                require(any(line["component"]==stair["id"] for line in cut["segments"]),stair)
                sections.append(cut)
            write(folder/(name+"-coupes.json"),sections)
            edited=c.invoke("plan.apply",expected_revision=c.invoke("plan.inspect")["revision"],
                            changes=[case["change"]])
            require(not edited["clear"],name)
            negative=checked_save(c,folder,name+"-Conflit")
            errors=[p["id"] for p in negative["walks"]+negative["routes"] if not p["clear"]]
            require(errors==[case["blocked"]] and negative["bindings"]==nominal["bindings"],errors)
            manifest["cases"][name]=dict(project=name+".meshshade",glb=glb,
                levels=read_plan(name)["levels"],nominal=nominal,samples=samples,
                fault_project=name+"-Conflit.meshshade",change=case["change"],fault=negative)
            print(name,len(r["bindings"]),"parts",len(paths),"paths",glb,errors,flush=True)
    write(folder/"manifest.json",manifest)


if __name__=="__main__":
    package(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve())
