# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the two Escale projects and a blocked delivery, then re-open and audit each."""
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client


def escale(construction=False):
    plan = json.loads(Path(__file__).with_name("escale.plan.json").read_text(encoding="utf-8"))
    if construction:
        for group, count in (("levels", 2), ("rooms", 2), ("reservations", 1), ("profiles", 2)):
            plan[group] = plan[group][:count]
        for group in ("slabs", "nodes", "links", "walls", "openings", "loads", "routes"):
            plan[group] = []
    return plan


def create(c, construction=False, obstacle=False):
    c.invoke("scene.new", reset_history=True)
    spec = escale(construction)
    c.invoke("plan.apply", expected_revision=c.invoke("plan.inspect")["revision"], plan=spec)
    if obstacle:
        obj = c.invoke("mesh.add", type="box", name="Cable-6mm", dimensions=[.006, 5, .02],
                       position=[330, -36.5, -53.3])
        c.invoke("object.select", id=obj["id"])
    if construction:
        c.invoke("view.set", workspace="architecture", target=[-19, 7.85, -36.112], yaw=-2.05, pitch=1.26, distance=21)
    else:
        c.invoke("view.set", workspace="architecture", target=[-14, 0, -39], yaw=-1.38, pitch=.67, distance=37)


def components(c):
    return [dict(name=o["name"], id=o["id"], role=o.get("design", {}).get("role", "obstacle"),
                 pivot_world=o["position"], sockets=o.get("sockets", []), material=o["material"],
                 dimensions=o["dimensions"], triangles=o["triangles"], collision="static_mesh")
            for o in c.invoke("scene.inspect")["objects"]]


def build(cli, destination):
    destination.mkdir(parents=True, exist_ok=True)
    manifest = dict(schema="meshshade.plan", version=2, project_version=14, unit="m", up="Z",
                    frame="escale", yaw_deg=0, export="STL binary, world XYZ, identity, static design pose",
                    collision="Triangles of the project, swept pallet envelope, moving lift, stair headroom",
                    remaining=["multi-user scheduling", "structural calculations", "other arms", "in-engine validation"],
                    variants=[])
    with Client(str(cli)) as c:
        for name in ("Construction", "Escale", "Escale-obstacle"):
            construction, obstacle = name == "Construction", name.endswith("obstacle")
            create(c, construction, obstacle)
            project = destination / (name + ".meshshade")
            before = components(c)
            c.invoke("scene.save", path=str(project), binary=False)
            c.invoke("scene.open", path=str(project))
            assert components(c) == before
            checks = c.invoke("plan.validate")
            assert checks["clear"] is not obstacle
            if obstacle:
                assert checks["routes"][0]["clear"] and checks["routes"][1]["first"]["obstacle"] == "Cable-6mm"
            stl = project.with_suffix(".stl")
            exported = c.invoke("mesh.export", path=str(stl), up="z")
            data = stl.read_bytes()
            count, = struct.unpack_from("<I", data, 80)
            assert len(data) == 84 + 50 * count and exported["objects"] == len(before)
            assert exported["triangles"] == count == sum(o["triangles"] for o in before)
            section = c.invoke("plan.section", axis="y", coordinate=7.85)
            section_path = destination / (name + "-coupe.json")
            section_path.write_text(json.dumps(section, ensure_ascii=False, indent=2), encoding="utf-8")
            manifest["variants"].append(dict(project=project.name, mesh=stl.name, section=section_path.name,
                                             objects=before, triangles=count, validation=checks))
            print(name, len(before), "objects,", count, "triangles,", checks["state"])
    (destination / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
