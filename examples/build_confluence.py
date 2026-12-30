# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a self-contained station and two deliberate fault cases, then read them back."""
from pathlib import Path
import json
import math
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client


def station():
    return json.loads(Path(__file__).with_name("confluence.plan.json").read_text(encoding="utf-8"))


def create(c):
    c.invoke("scene.new", reset_history=True)
    report = c.invoke("plan.apply", expected_revision=c.invoke("plan.inspect")["revision"], plan=station())
    c.invoke("view.set", workspace="architecture", target=[-35,0,-12], yaw=math.pi, pitch=1.05, distance=1550)
    return report


def inventory(c):
    return [dict(id=o["id"], name=o["name"], component=o.get("design", {}).get("component"),
                 prototype=o.get("design", {}).get("prototype"), role=o.get("design", {}).get("role", "obstacle"),
                 position=o["position"], rotation=o.get("rotation", [0,0,0]), dimensions=o["dimensions"],
                 sockets=o.get("sockets", []), triangles=o["triangles"], material=o["material"])
            for o in c.invoke("scene.inspect")["objects"]]


def package(cli, folder):
    folder.mkdir(parents=True, exist_ok=True)
    manifest = dict(schema="meshshade.plan", version=3, project_version=15, unit="m", up="Z",
                    export="STL binary, world XYZ, identity, static meshes only",
                    collisions="Design meshes and added objects, swept boxes and angular envelopes",
                    remaining=["production hull", "shared resource scheduling", "engineering and load capacity"],
                    variants=[])
    with Client(str(cli)) as c:
        nominal = create(c)
        assert nominal["clear"]
        for name in ("Confluence", "Variante-Chantiers", "Obstacle-vol"):
            if name == "Variante-Chantiers":
                for edit in [dict(id="chantiers.porteL", width=6), dict(id="porteL", width=8)]:
                    c.invoke("plan.apply", expected_revision=c.invoke("plan.inspect")["revision"], changes=[edit])
            if name == "Obstacle-vol":
                c.invoke("scene.open", path=str(folder / "Confluence.meshshade"))
                c.invoke("mesh.add", type="box", dimensions=[4,3,18], name="Pylone-180",
                         position=[-205,34,-4.6])
            project = folder / (name + ".meshshade")
            before = inventory(c)
            c.invoke("scene.save", path=str(project), binary=True)
            c.invoke("scene.open", path=str(project))
            assert inventory(c) == before
            check = c.invoke("plan.validate")
            assert check["bindings"] == nominal["bindings"]
            counts = [sum(r["clear"] for r in check[key]) for key in ("routes","flights")]
            assert counts == {"Confluence":[6,6],"Variante-Chantiers":[5,6],"Obstacle-vol":[6,2]}[name]
            assert check["walking"]["clear"]
            stl = project.with_suffix(".stl")
            exported = c.invoke("mesh.export", path=str(stl), up="z")
            data = stl.read_bytes()
            count, = struct.unpack_from("<I", data, 80)
            assert len(data) == 84 + 50*count
            assert count == exported["triangles"] == sum(o["triangles"] for o in before)
            assert len(before) == exported["objects"]
            manifest["variants"].append(dict(project=project.name, mesh=stl.name, objects=before, validation=check))
            print(name, len(before), "objects,", count, "triangles, freight and flight clear", counts)
    (folder / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False)+"\n", encoding="utf-8")


if __name__ == "__main__":
    package(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
