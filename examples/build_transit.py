# SPDX-License-Identifier: GPL-3.0-or-later
"""Build standalone Architecture projects from the Confluence V7 transit bay."""
from pathlib import Path
import json
import math
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client


def crossing(yaw=0):
    plan = json.loads(Path(__file__).with_name("transit.plan.json").read_text(encoding="utf-8"))
    frame = plan["frames"][0]
    frame["yaw_deg"] = yaw
    frame["id"] = {0: "escale", 120: "chantiers", 240: "résidence"}[yaw]
    plan["levels"][0]["frame"] = plan["routes"][0]["frame"] = frame["id"]
    return plan


def build(cli, destination):
    destination.mkdir(parents=True, exist_ok=True)
    manifest = dict(schema="meshshade.plan", version=1, project_version=13, unit="m", up="Z",
                    export="STL, world coordinates, metres, Z up, wall only",
                    remaining=["other obstacles", "door equipment", "full route", "engine collision"], variants=[])
    with Client(str(cli)) as c:
        for yaw in (0, 120):
            c.invoke("scene.new", reset_history=True)
            result = c.invoke("plan.apply", expected_revision=c.invoke("plan.inspect")["revision"], plan=crossing(yaw))
            x, y, z = result["threshold_world"]
            c.invoke("view.set", workspace="architecture", target=[x, y, z + 3],
                     yaw=math.radians(yaw - 90), pitch=0, distance=22)
            for width in (10, 6):
                if width == 6:
                    result = c.invoke("plan.apply", expected_revision=result["revision"],
                                      changes=[dict(id=result["opening"], width=6)])
                path = destination / f"Transit-{yaw}-{width}m.meshshade"
                c.invoke("scene.save", path=str(path), binary=False)
                stl = path.with_suffix(".stl")
                exported = c.invoke("mesh.export", path=str(stl), up="z")
                wall, = c.invoke("scene.inspect")["objects"]
                assert exported["objects"] == 1 and exported["triangles"] == wall["triangles"]
                manifest["variants"].append(dict(
                    project=path.name, mesh=stl.name, yaw_deg=yaw, width=width,
                    name=wall["name"], pivot_world=wall["position"], object=wall["id"],
                    wall_uuid=wall["design"]["ifc_uuid"], opening_uuid=wall["design"]["openings"][0]["ifc_uuid"],
                    material=wall["material"], sockets=[], collisions=[], triangles=wall["triangles"], passage=result))
                print(path)
    (destination / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
