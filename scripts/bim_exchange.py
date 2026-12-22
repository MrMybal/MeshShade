# SPDX-License-Identifier: GPL-3.0-or-later
"""IFC4 authoring and scaled plan export for MeshShade's parametric elements."""

from html import escape
import json
import math
from pathlib import Path
import uuid


def export_ifc(request, atomic_export):
    import numpy as np
    from ifcopenshell import guid
    from ifcopenshell.api import aggregate, context, feature, geometry, project, pset, root, spatial, unit

    file = project.create_file(version="IFC4")
    model = root.create_entity(file, ifc_class="IfcProject", name="MeshShade Project")
    unit.assign_unit(file, units=[unit.add_si_unit(file, unit_type="LENGTHUNIT")])
    model_context = context.add_context(file, context_type="Model")
    body = context.add_context(file, context_type="Model", context_identifier="Body",
                               target_view="MODEL_VIEW", parent=model_context)
    site = root.create_entity(file, ifc_class="IfcSite", name="Site")
    building = root.create_entity(file, ifc_class="IfcBuilding", name="Building")
    aggregate.assign_object(file, products=[site], relating_object=model)
    aggregate.assign_object(file, products=[building], relating_object=site)
    levels, seen = {}, set()
    count = 0
    supported = {"IfcWall", "IfcSlab", "IfcColumn", "IfcBeam", "IfcDoor", "IfcWindow", "IfcBuildingElementProxy"}

    def set_guid(entity, metadata):
        stored = metadata.get("guid")
        source = metadata.get("ifc_uuid")
        if not stored and isinstance(source, str) and len(source) == 32:
            try:
                stored = guid.compress(uuid.UUID(hex=source, version=4).hex)
            except ValueError:
                pass
        if isinstance(stored, str) and len(stored) == 22 and stored not in seen:
            entity.GlobalId = stored
        seen.add(entity.GlobalId)

    def solid(product, length, thickness, height, placement):
        representation = geometry.add_wall_representation(file, context=body, length=length,
                                                          height=height, thickness=thickness)
        geometry.assign_representation(file, product=product, representation=representation)
        geometry.edit_object_placement(file, product=product, matrix=placement)

    for obj in request["objects"]:
        meta = obj.get("bim") or {}
        cls = meta.get("class", "IfcBuildingElementProxy")
        if cls not in supported:
            cls = "IfcBuildingElementProxy"
        product = root.create_entity(file, ifc_class=cls, name=obj["name"])
        set_guid(product, meta)
        level = meta.get("storey", {"name": "Level 0", "elevation": 0.0})
        key = (level["name"], level["elevation"])
        if key not in levels:
            storey = root.create_entity(file, ifc_class="IfcBuildingStorey", name=key[0])
            storey.Elevation = float(key[1])
            aggregate.assign_object(file, products=[storey], relating_object=building)
            matrix = np.eye(4)
            matrix[2, 3] = storey.Elevation
            geometry.edit_object_placement(file, product=storey, matrix=matrix)
            levels[key] = storey
        spatial.assign_container(file, products=[product], relating_structure=levels[key])
        if meta.get("parametric") and cls in {"IfcWall", "IfcSlab", "IfcColumn", "IfcBeam"}:
            w, t, h = obj["dimensions"]
            x, y, z = obj["position"]
            placement = np.eye(4)
            axis_y = cls == "IfcWall" and meta.get("axis") == "y"
            if axis_y:
                placement[0:2, 0:2] = [[0, -1], [1, 0]]
                placement[0:3, 3] = [x + w / 2, y - t / 2, z - h / 2]
            else:
                placement[0:3, 3] = [x - w / 2, y - t / 2, z - h / 2]
            length, thickness = (t, w) if axis_y else (w, t)
            solid(product, length, thickness, h, placement)
            openings = []
            for item in meta.get("openings", []):
                opening = root.create_entity(file, ifc_class="IfcOpeningElement", name=item["name"])
                set_guid(opening, item)
                local = np.eye(4)
                local[0:3, 3] = [item["offset"], -0.001, item["sill"]]
                solid(opening, item["width"], thickness + 0.002, item["height"], placement @ local)
                feature.add_feature(file, feature=opening, element=product)
                openings.append({**item, "guid": opening.GlobalId})
                count += 1
            definition = {"dimensions": obj["dimensions"], "position": obj["position"],
                          "axis": meta.get("axis", "x"), "openings": openings}
            properties = pset.add_pset(file, product=product, name="MeshShadeAuthoring")
            pset.edit_pset(file, pset=properties, properties={"Definition": json.dumps(definition, separators=(",", ":"))})
        else:
            raw = obj["indices"]
            faces = [tuple(raw[index:index + 3]) for index in range(0, len(raw), 3)]
            representation = geometry.add_mesh_representation(file, context=body, vertices=[obj["positions"]],
                                                              faces=[faces], unit_scale=1)
            geometry.assign_representation(file, product=product, representation=representation)
            geometry.edit_object_placement(file, product=product)
    atomic_export(request["path"], file.write)
    return {"exported": len(request["objects"]), "storeys": len(levels), "openings": count}


def editable_openings(openings, related, length, height):
    if not isinstance(openings, list) or len(openings) > 32:
        return False
    if {item["guid"] for item in openings} != related or len(openings) != len(related):
        return False
    ids = {item["id"] for item in openings if type(item["id"]) is int and 0 < item["id"] <= 1_000_000}
    if len(ids) != len(openings):
        return False
    for item in openings:
        x, z, w, h = (item[key] for key in ("offset", "sill", "width", "height"))
        if (not isinstance(item["name"], str) or not item["name"] or
                not all(type(v) in (float, int) and math.isfinite(v) for v in (x, z, w, h)) or
                min(x, z) < 0 or min(w, h) < 0.001 or x + w > length + 1e-6 or z + h > height + 1e-6):
            return False
    return True


def import_ifc(request):
    import ifcopenshell
    import ifcopenshell.geom
    from ifcopenshell.util.element import get_container, get_pset
    from ifcopenshell.util.unit import calculate_unit_scale

    source = ifcopenshell.open(request["path"])
    unit = calculate_unit_scale(source)
    settings = ifcopenshell.geom.settings()
    settings.set("use-world-coords", True)
    entries, warnings = [], []
    for obj in source.by_type("IfcElement"):
        if not obj.Representation or obj.is_a("IfcOpeningElement"):
            continue
        try:
            shape = ifcopenshell.geom.create_shape(settings, obj)
        except RuntimeError as error:
            warnings.append(f"{obj.is_a()} {obj.Name or obj.GlobalId} was skipped: {error}")
            continue
        geometry = shape.geometry
        vertices = list(geometry.verts)
        triangles = list(geometry.faces)
        if not triangles:
            continue
        meta = {"class": obj.is_a(), "guid": obj.GlobalId}
        storey = get_container(obj, ifc_class="IfcBuildingStorey")
        if storey:
            meta["storey"] = {"name": storey.Name or "Level 0", "elevation": float(storey.Elevation or 0) * unit}
        related_openings = {rel.RelatedOpeningElement.GlobalId for rel in getattr(obj, "HasOpenings", [])}
        if related_openings:
            meta["opening_count"] = len(related_openings)
        entry = {"name": obj.Name or obj.is_a(),
                 "positions": [vertices[i:i + 3] for i in range(0, len(vertices), 3)],
                 "indices": triangles, "bim": meta}
        saved = get_pset(obj, "MeshShadeAuthoring", "Definition")
        if (obj.is_a() in {"IfcWall", "IfcSlab", "IfcColumn", "IfcBeam"} and
                isinstance(saved, str) and len(saved) < 32768):
            try:
                info = json.loads(saved)
                size, center = info["dimensions"], info["position"]
                openings = info.get("openings", [])
                axis = info.get("axis", "x")
                if (axis in {"x", "y"} and isinstance(size, list) and isinstance(center, list)
                        and len(center) == len(size) == 3
                        and all(type(v) in (int, float) and math.isfinite(v) and abs(v) <= 100000 for v in center)
                        and all(type(v) in (int, float) and math.isfinite(v) and 0.001 <= v <= 10000 for v in size)
                        and editable_openings(openings, related_openings, size[1] if axis == "y" else size[0], size[2])):
                    entry["dimensions"], entry["position"] = size, center
                    entry["positions"] = [[coordinate - center[axis] for axis, coordinate in enumerate(vertex)]
                                          for vertex in entry["positions"]]
                    meta.update(parametric=True, axis=axis, openings=openings)
            except (KeyError, TypeError, ValueError, OverflowError):
                pass
        entries.append(entry)
        if len(entries) > 512:
            raise ValueError("IFC import exceeds the document object limit")
    return {"objects": entries, **({"warnings": warnings} if warnings else {})}


def export_plan(request, atomic_export):
    sections, dimensions = [], []
    for obj in request["objects"]:
        w, t, h = obj["size"]
        x, y, z = obj["center"]
        cut = obj["cut"] if "cut" in obj else request["cut_height"] + obj["elevation"]
        wall = obj["kind"] == "IfcWall"
        slab = obj["kind"] == "IfcSlab"
        bottom = z - h / 2
        if (not slab and not bottom <= cut <= bottom + h) or (slab and bottom > cut):
            continue
        along_y = wall and obj.get("axis") == "y"
        length = t if along_y else w
        gaps = []
        if wall:
            for opening in obj["openings"]:
                if opening["sill"] <= cut - bottom < opening["sill"] + opening["height"]:
                    gaps.append((opening["offset"], opening["offset"] + opening["width"]))
        ends = [(0, 0), *sorted(gaps), (length, length)]
        for (_, begin), (end, _) in zip(ends, ends[1:]):
            if end <= begin:
                continue
            rect = (x - w / 2, -(y - t / 2 + end), w, end - begin) if along_y else (
                x - w / 2 + begin, -(y + t / 2), end - begin, t)
            sections.append((rect, "#b0c2cf" if slab else "#243b50"))
        if wall:
            dimensions.append((obj["name"], along_y, x, -y, length, w if along_y else t))
    if not sections:
        raise ValueError("The cut does not intersect any elements on the selected storey")
    left = min(rect[0] for rect, _ in sections)
    top = min(rect[1] for rect, _ in sections)
    right = max(rect[0] + rect[2] for rect, _ in sections)
    bottom = max(rect[1] + rect[3] for rect, _ in sections)
    stroke = max(max(right - left, bottom - top) / 550, 0.002)
    font = stroke * 9
    margin = font * 5
    width, height = right - left + 2 * margin, bottom - top + 2 * margin
    marks = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{left-margin:g} {top-margin:g} {width:g} {height:g}">',
             f'<rect x="{left-margin:g}" y="{top-margin:g}" width="{width:g}" height="{height:g}" fill="#f7fafc"/>']
    marks.append(f'<g font-family="sans-serif" font-size="{font:g}" fill="#152536">')
    title = escape(request["storey"])
    marks.append(f'<text x="{left:g}" y="{top-margin+2*font:g}">{title} · cut {request["cut_height"]:g} m</text></g>')
    for (x, y, w, h), color in sorted(sections, key=lambda section: section[1] == "#243b50"):
        marks.append(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" fill="{color}"/>')
    for name, along_y, x, y, length, thickness in dimensions:
        if along_y:
            transform = f'translate({x+thickness/2+font*1.8:g} {y:g}) rotate(-90)'
        else:
            transform = f'translate({x:g} {y-thickness/2-font*1.8:g})'
        half = length / 2
        marks.append(f'<g transform="{transform}"><path d="M{-half:g} 0 H{half:g} M{-half:g} {-font/3:g} V{font/3:g} '
                     f'M{half:g} {-font/3:g} V{font/3:g}" fill="none" stroke="#40627b" stroke-width="{stroke:g}"/>'
                     f'<text x="0" y="{-font/3:g}" text-anchor="middle" fill="#152536" font-size="{font:g}" '
                     f'font-family="sans-serif">{length:.2f} m<title>{escape(name)}</title></text></g>')
    marks.append("</svg>")
    atomic_export(request["path"], lambda path: Path(path).write_text("\n".join(marks), encoding="utf-8"))
    return {"exported": True, "walls": len(dimensions), "sections": len(sections), "storey": request["storey"]}
