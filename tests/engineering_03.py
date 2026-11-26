# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression tests for constrained sketch and BIM authoring workflows."""

import math
from pathlib import Path
import re
import sys
import tempfile
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def plate(width=1.6, height=1.0, radius=0.18):
    constraints = []
    for kind, indices, target in (
        ("fixed", [0], [0, 0]), ("horizontal", [0, 1], None),
        ("vertical", [1, 2], None), ("horizontal", [2, 3], None), ("vertical", [3, 0], None),
        ("distance", [0, 1], width), ("distance", [1, 2], height), ("midpoint", [0, 2, 4], None),
        ("horizontal", [4, 5], None), ("radius", [4, 5], radius),
    ):
        entry = {"type": kind, "points": indices}
        if target is not None:
            entry["value"] = target
        constraints.append(entry)
    return {
        "points": [[0.04, -.05], [width-.18, .07], [width-.06, height+.09],
                   [-.09, height-.06], [width*.48, height*.46], [width*.55 + radius, height*.57]],
        "outline": [0, 1, 2, 3], "holes": [{"center": 4, "rim": 5}], "constraints": constraints,
    }


def rejects(client, op, code, **params):
    try:
        client.invoke(op, **params)
    except MeshShadeError as error:
        assert error.code == code, (error.code, str(error))
    else:
        raise AssertionError(f"{op} unexpectedly succeeded")


def cad(client, output):
    sketch = plate()
    solved = client.invoke("cad.sketch_solve", sketch=sketch)
    assert solved["converged"] and solved["degrees_of_freedom"] == 0, solved
    assert math.isclose(solved["points"][2][0], 1.6, abs_tol=1e-7)
    sketch_recipe = {"kind": "sketch_extrude", "height": 0.15, "sketch": sketch, "require_fully_constrained": True,
                     "plate_template": [1.6, 1.0, 0.18, 0.15]}
    solid = client.invoke("cad.set", name="Constrained plate", recipe=sketch_recipe)
    expected = (1.6 - math.pi * 0.18**2) * .15
    assert math.isclose(solid["design"]["volume_m3"], expected, rel_tol=1e-7), solid
    step = output / "Constrained-plate.step"
    client.invoke("cad.export_step", id=solid["id"], path=str(step))
    assert step.read_bytes().startswith(b"ISO-10303-21;")
    imported = client.invoke("cad.import_step", path=str(step))
    assert math.isclose(imported["design"]["volume_m3"], expected, rel_tol=1e-7)

    inconsistent = plate()
    inconsistent["constraints"].append({"type": "distance", "points": [0, 1], "value": 3})
    assert not client.invoke("cad.sketch_solve", sketch=inconsistent)["converged"]
    rejects(client, "cad.set", "WorkerError", id=solid["id"], recipe={**sketch_recipe, "sketch": inconsistent})
    current = client.invoke("scene.inspect")["objects"][0]
    assert current == solid
    assert client.invoke("cad.sketch_solve", sketch={"points": [[0, 0], [1, 1]],
                         "constraints": [{"type": "horizontal", "points": [0, 1]}]})["degrees_of_freedom"] == 3
    assert client.invoke("cad.sketch_solve", sketch={"points": [[0, 0], [1, 0], [.7, .1]],
        "constraints": [{"type": "fixed", "points": [0], "value": [0, 0]},
                        {"type": "fixed", "points": [1], "value": [1, 0]},
                        {"type": "distance", "points": [0, 2], "value": 1},
                        {"type": "angle", "points": [0, 1, 0, 2], "value": 60}]})["converged"]
    points = [[0, 0], [2, 0], [1, .6], [1.8, .65], [.6, .31], [1.8, .27]]
    geometry = client.invoke("cad.sketch_solve", sketch={"points": points, "constraints": [
        *[{"type": "fixed", "points": [i], "value": points[i]} for i in range(3)],
        {"type": "horizontal", "points": [2, 3]},
        {"type": "tangent_line_circle", "points": [0, 1, 2, 3]},
        {"type": "on_circle", "points": [2, 3, 4]},
        {"type": "on_line", "points": [0, 1, 5]},
    ]})
    assert geometry["converged"], geometry
    solution = geometry["points"]
    assert math.isclose(math.dist(solution[2], solution[3]), .6, abs_tol=1e-6)
    assert math.isclose(math.dist(solution[2], solution[4]), .6, abs_tol=1e-6)
    assert math.isclose(solution[5][1], 0, abs_tol=1e-6)
    client.invoke("object.remove", id=imported["id"])
    client.invoke("object.select", id=solid["id"])
    client.invoke("view.set", workspace="cad", target=[0.8, 0.5, 0.1], distance=3.3)
    client.invoke("scene.save", path=str(output / "Constrained-plate.meshshade"))


def bim(client, output):
    client.invoke("scene.new")
    level = {"name": "Workshop", "elevation": 3.2}
    front = client.invoke("architecture.element", **{"class": "IfcWall"}, name="Entry wall",
                          dimensions=[5, 0.2, 3], position=[0, -1.9, 4.7], storey=level)
    side = client.invoke("architecture.element", **{"class": "IfcWall"}, name="Window wall", axis="y",
                         dimensions=[0.2, 3.6, 3], position=[-2.4, 0, 4.7], storey=level)
    client.invoke("architecture.element", **{"class": "IfcWall"}, name="Rear wall",
                  dimensions=[5, 0.2, 3], position=[0, 1.9, 4.7], storey=level)
    client.invoke("architecture.element", **{"class": "IfcWall"}, name="Service wall", axis="y",
                  dimensions=[0.2, 3.6, 3], position=[2.4, 0, 4.7], storey=level)
    client.invoke("architecture.element", **{"class": "IfcSlab"}, name="Floor",
                  dimensions=[5, 4, 0.2], position=[0, 0, 3.1], storey=level)
    client.invoke("architecture.element", **{"class": "IfcColumn"}, name="Upper column",
                  dimensions=[0.28, 0.28, 2.7], position=[1.7, 1.2, 7.55],
                  storey={"name": "Upper", "elevation": 6.2})
    with_door = client.invoke("architecture.opening_set", id=front["id"], name="Wide entrance",
                              offset=1.8, sill=0, width=1.4, height=2.2)
    assert with_door["triangles"] > front["triangles"]
    client.invoke("architecture.opening_set", id=side["id"], name="Workshop window",
                  offset=1.05, sill=0.9, width=1.4, height=1.1)
    rejects(client, "architecture.opening_set", "InvalidOpening", id=front["id"],
            offset=2.1, sill=0.2, width=0.4, height=0.7)
    plan = output / "Workshop.svg"
    report = client.invoke("architecture.export_plan", path=str(plan), storey="Workshop", cut_height=1.2)
    assert report["walls"] == 4
    root = ET.parse(plan).getroot()
    assert "5.00 m" in "".join(root.itertext()) and "Upper column" not in "".join(root.itertext())
    assert report["sections"] == 7  # Two gaps split two walls.
    with tempfile.TemporaryDirectory() as comparison:
        below = client.invoke("architecture.export_plan", path=str(Path(comparison) / "Lower-cut.svg"),
                              storey="Workshop", cut_height=0.5)
        assert below["sections"] == 6  # The lower cut crosses the entrance only.
    ifc = output / "Workshop.ifc"
    report = client.invoke("architecture.export_ifc", path=str(ifc))
    assert report["storeys"] == report["openings"] == 2
    text = ifc.read_text(encoding="utf-8")
    assert text.count("IFCRELVOIDSELEMENT(") == 2 and "IFCEXTRUDEDAREASOLID(" in text
    with tempfile.TemporaryDirectory() as comparison:
        repeat = Path(comparison) / "Reexported.ifc"
        client.invoke("architecture.export_ifc", path=str(repeat))
        pattern = r"=IFC(?:WALL|SLAB|COLUMN|OPENINGELEMENT)\('([0-3][0-9A-Za-z_$]{21})'"
        assert len(re.findall(pattern, text)) == 8
        assert re.findall(pattern, text) == re.findall(pattern, repeat.read_text(encoding="utf-8"))
    client.invoke("scene.new")
    assert client.invoke("architecture.import_ifc", path=str(ifc))["imported"] == 6
    restored = next(obj for obj in client.invoke("scene.inspect")["objects"] if obj["name"] == side["name"])
    assert restored["design"]["storey"] == level and restored["design"]["axis"] == "y"
    opening = restored["design"]["openings"][0]
    assert opening["name"] == "Workshop window" and len(opening["guid"]) == 22
    client.invoke("architecture.opening_remove", id=restored["id"], opening=opening["id"])
    assert client.invoke("history.undo")["changed"]
    client.invoke("object.select", id=restored["id"])
    for element in client.invoke("scene.inspect")["objects"]:
        cls = element["design"]["class"]
        tone = {"IfcSlab": [.56, .49, .39], "IfcColumn": [.53, .57, .64]}.get(cls, [.69, .72, .75])
        client.invoke("material.set", id=element["id"], color=tone, roughness=.68, metallic=.04)
    client.invoke("view.set", workspace="architecture", target=[0, 0, 4.7], pitch=0.7, distance=13.5)
    client.invoke("scene.save", path=str(output / "Workshop.meshshade"))


def main(output):
    output.mkdir(parents=True, exist_ok=True)
    with Client(str(Path(sys.argv[1]).resolve())) as session:
        cad(session, output)
        bim(session, output)
    print("Constrained sketch, exact STEP, authored IFC openings and SVG plan verified.")


if __name__ == "__main__":
    if len(sys.argv) > 2:
        main(Path(sys.argv[2]).resolve())
    else:
        with tempfile.TemporaryDirectory() as folder:
            main(Path(folder))
