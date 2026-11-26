# SPDX-License-Identifier: GPL-3.0-or-later
"""Exact CAD and IFC exchange worker. Input and result files use metre-based JSON."""

import base64
import io
import json
import math
import os
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent / "python-packages"))
sys.path.insert(0, str(Path(__file__).resolve().parent))


def atomic_export(path, writer):
    target = Path(path).absolute()
    with tempfile.TemporaryDirectory(prefix=".meshshade-", dir=target.parent) as directory:
        result = Path(directory) / target.name
        writer(str(result))
        os.replace(result, target)


def dimensions(value, length, positive=False):
    if not isinstance(value, list) or len(value) != length:
        raise ValueError(f"Expected {length} coordinates")
    return [dimension(component, positive) for component in value]


def dimension(value, positive=False):
    if type(value) not in (int, float) or not math.isfinite(value) or abs(value) > 100000:
        raise ValueError("Invalid dimension")
    if positive and value < 0.00001:
        raise ValueError("Dimensions must be positive")
    return float(value) * 1000.0


def sketch_face(sketch, solution):
    from OCP.BRepBuilderAPI import (BRepBuilderAPI_MakeEdge, BRepBuilderAPI_MakeFace,
                                    BRepBuilderAPI_MakePolygon, BRepBuilderAPI_MakeWire)
    from OCP.gp import gp_Ax2, gp_Circ, gp_Dir, gp_Pnt

    points = solution["points"]

    def at(index):
        if type(index) is not int or not 0 <= index < len(points):
            raise ValueError("Profile references an unknown sketch point")
        return points[index]

    def polygon(indices, inner=False):
        if not isinstance(indices, list) or not 3 <= len(indices) <= len(points):
            raise ValueError("A polygon must have at least three sketch points")
        ring = [at(index) for index in indices]
        signed_area = sum(x1 * y2 - x2 * y1 for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]))
        if abs(signed_area) < 1e-12:
            raise ValueError("Sketch ring has no area")
        if (signed_area > 0) == inner:
            ring.reverse()
        maker = BRepBuilderAPI_MakePolygon()
        for xy in ring:
            maker.Add(gp_Pnt(*dimensions(xy, 2), 0))
        maker.Close()
        if not maker.IsDone():
            raise ValueError("Sketch ring is degenerate")
        return maker.Wire()

    face = BRepBuilderAPI_MakeFace(polygon(sketch["outline"]), True)
    holes = sketch.get("holes", [])
    if not isinstance(holes, list) or len(holes) > 32:
        raise ValueError("A sketch accepts up to 32 holes")
    for hole in holes:
        if isinstance(hole, dict):
            center, rim = at(hole["center"]), at(hole["rim"])
            circle = gp_Circ(gp_Ax2(gp_Pnt(*dimensions(center, 2), 0), gp_Dir(0, 0, 1)),
                             dimension(math.dist(center, rim), True))
            wire = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(circle).Edge()).Wire()
            wire.Reverse()
        else:
            wire = polygon(hole, inner=True)
        face.Add(wire)
    if not face.IsDone():
        raise ValueError("The sketch outline or holes do not form a closed face")
    return face.Face()


def build_shape(recipe, depth=0, diagnostics=None):
    from OCP.BRepAlgoAPI import BRepAlgoAPI_Common, BRepAlgoAPI_Cut, BRepAlgoAPI_Fuse
    from OCP.BRepBuilderAPI import BRepBuilderAPI_MakeFace, BRepBuilderAPI_MakePolygon, BRepBuilderAPI_Transform
    from OCP.BRepCheck import BRepCheck_Analyzer
    from OCP.BRepFilletAPI import BRepFilletAPI_MakeFillet
    from OCP.BRepPrimAPI import BRepPrimAPI_MakeBox, BRepPrimAPI_MakeCylinder, BRepPrimAPI_MakePrism
    from OCP.BRep import BRep_Builder
    from OCP.BRepTools import BRepTools
    from OCP.TopAbs import TopAbs_EDGE
    from OCP.TopExp import TopExp_Explorer
    from OCP.TopoDS import TopoDS, TopoDS_Shape
    from OCP.gp import gp_Pnt, gp_Trsf, gp_Vec

    if not isinstance(recipe, dict) or depth > 12:
        raise ValueError("Invalid or overly deep CAD feature tree")
    operation = recipe["kind"]
    if operation == "box":
        shape = BRepPrimAPI_MakeBox(*dimensions(recipe["size"], 3, True)).Shape()
    elif operation == "cylinder":
        shape = BRepPrimAPI_MakeCylinder(dimension(recipe["radius"], True),
                                       dimension(recipe["height"], True)).Shape()
    elif operation == "extrude":
        points = recipe["profile"]
        if not isinstance(points, list) or not 3 <= len(points) <= 256:
            raise ValueError("A sketch profile must contain 3 to 256 points")
        wire = BRepBuilderAPI_MakePolygon()
        for point in points:
            wire.Add(gp_Pnt(*dimensions(point, 2), 0))
        wire.Close()
        face = BRepBuilderAPI_MakeFace(wire.Wire(), True).Face()
        shape = BRepPrimAPI_MakePrism(face, gp_Vec(0, 0, dimension(recipe["height"], True))).Shape()
    elif operation == "sketch_extrude":
        from sketch_solver import solve_sketch

        sketch = recipe["sketch"]
        solution = solve_sketch(sketch)
        if not solution["converged"]:
            raise ValueError("Sketch constraints are inconsistent or did not converge")
        if recipe.get("require_fully_constrained") and solution["degrees_of_freedom"]:
            raise ValueError(f"Sketch still has {solution['degrees_of_freedom']} degrees of freedom")
        shape = BRepPrimAPI_MakePrism(sketch_face(sketch, solution),
                                     gp_Vec(0, 0, dimension(recipe["height"], True))).Shape()
        if diagnostics is not None:
            diagnostics["sketch_solution"] = solution
    elif operation == "brep":
        shape = TopoDS_Shape()
        encoded = recipe["data"]
        if not isinstance(encoded, str) or len(encoded) > 32 * 1024 * 1024:
            raise ValueError("B-rep data exceeds the document limit")
        BRepTools.Read_s(shape, io.BytesIO(base64.b64decode(encoded, validate=True)), BRep_Builder())
    elif operation == "fillet":
        base = build_shape(recipe["input"], depth + 1)
        fillet = BRepFilletAPI_MakeFillet(base)
        radius = dimension(recipe["radius"], True)
        edges = TopExp_Explorer(base, TopAbs_EDGE)
        visited = set()
        while edges.More():
            edge = TopoDS.Edge(edges.Current())
            if edge not in visited:
                fillet.Add(radius, edge)
                visited.add(edge)
            edges.Next()
        fillet.Build()
        if not fillet.IsDone():
            raise ValueError("CAD fillet could not be calculated")
        shape = fillet.Shape()
    elif operation in {"cut", "union", "intersect"}:
        algorithm = {"cut": BRepAlgoAPI_Cut, "union": BRepAlgoAPI_Fuse, "intersect": BRepAlgoAPI_Common}
        boolean = algorithm[operation](build_shape(recipe["a"], depth + 1),
                                       build_shape(recipe["b"], depth + 1))
        if not boolean.IsDone():
            raise ValueError(f"CAD {operation} failed")
        shape = boolean.Shape()
    else:
        raise ValueError(f"Unknown CAD feature {operation}")
    if shape.IsNull() or not BRepCheck_Analyzer(shape).IsValid():
        raise ValueError("CAD feature produced invalid topology")
    if "at" in recipe:
        transform = gp_Trsf()
        transform.SetTranslation(gp_Vec(*dimensions(recipe["at"], 3)))
        shape = BRepBuilderAPI_Transform(shape, transform, True).Shape()
    return shape


def exact_shape_entry(shape):
    from OCP.BRepTools import BRepTools

    output = io.BytesIO()
    BRepTools.Write_s(shape, output)
    return {"kind": "brep", "data": base64.b64encode(output.getvalue()).decode("ascii")}


def tessellate(shape, tolerance):
    from OCP.BRep import BRep_Tool
    from OCP.BRepGProp import BRepGProp
    from OCP.BRepMesh import BRepMesh_IncrementalMesh
    from OCP.GProp import GProp_GProps
    from OCP.TopAbs import TopAbs_FACE, TopAbs_REVERSED
    from OCP.TopExp import TopExp_Explorer
    from OCP.TopLoc import TopLoc_Location
    from OCP.TopoDS import TopoDS

    BRepMesh_IncrementalMesh(shape, dimension(tolerance, True), False, 0.30, True)
    positions, indices = [], []
    explorer = TopExp_Explorer(shape, TopAbs_FACE)
    while explorer.More():
        face = TopoDS.Face(explorer.Current())
        location = TopLoc_Location()
        mesh = BRep_Tool.Triangulation_s(face, location)
        if mesh:
            offset = len(positions) - 1
            transform = location.Transformation()
            for index in range(1, mesh.NbNodes() + 1):
                point = mesh.Node(index).Transformed(transform)
                positions.append([point.X() / 1000, point.Y() / 1000, point.Z() / 1000])
            for index in range(1, mesh.NbTriangles() + 1):
                a, b, c = mesh.Triangle(index).Get()
                if face.Orientation() == TopAbs_REVERSED:
                    b, c = c, b
                indices.extend((offset + a, offset + b, offset + c))
        explorer.Next()
    if not indices:
        raise ValueError("CAD feature has no tessellated faces")
    props = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, props)
    return {"positions": positions, "indices": indices, "volume_m3": props.Mass() / 1e9}


def import_step(request):
    from OCP.IFSelect import IFSelect_RetDone
    from OCP.STEPControl import STEPControl_Reader

    reader = STEPControl_Reader()
    if reader.ReadFile(request["path"]) != IFSelect_RetDone or reader.TransferRoots() == 0:
        raise ValueError("Could not read any solids from the STEP file")
    shape = reader.OneShape()
    mesh = tessellate(shape, request.get("tolerance", 0.001))
    return {**mesh, "recipe": exact_shape_entry(shape)}


def export_step(request):
    from OCP.IFSelect import IFSelect_RetDone
    from OCP.STEPControl import STEPControl_AsIs, STEPControl_Writer

    shape = build_shape(request["recipe"])
    writer = STEPControl_Writer()
    if writer.Transfer(shape, STEPControl_AsIs) != IFSelect_RetDone:
        raise ValueError("STEP translation failed")

    def write(path):
        if writer.Write(path) != IFSelect_RetDone:
            raise ValueError("STEP write failed")

    atomic_export(request["path"], write)
    return {"exported": True}


def run(request):
    action = request["action"]
    if action == "cad.sketch_solve":
        from sketch_solver import solve_sketch
        return solve_sketch(request["sketch"])
    if action == "cad.evaluate":
        diagnostics = {}
        shape = build_shape(request["recipe"], diagnostics=diagnostics)
        return {**tessellate(shape, request.get("tolerance", 0.001)), **diagnostics}
    from bim_exchange import export_ifc, export_plan, import_ifc
    actions = {"cad.import_step": import_step, "cad.export_step": export_step,
               "architecture.import_ifc": import_ifc,
               "architecture.export_ifc": lambda value: export_ifc(value, atomic_export),
               "architecture.export_plan": lambda value: export_plan(value, atomic_export)}
    return actions[action](request)


if __name__ == "__main__":
    try:
        result = run(json.loads(Path(sys.argv[1]).read_text(encoding="utf-8")))
        answer = {"result": result}
    except Exception as error:
        answer = {"error": f"{type(error).__name__}: {error}"}
    Path(sys.argv[2]).write_text(json.dumps(answer, allow_nan=False, separators=(",", ":")), encoding="utf-8")
