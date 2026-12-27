---
id: automation
title: CLI, SDK and MCP
description: Automate mesh creation and connect tooling to a document.
section: MeshShade manual
parent: overview
order: 6
revision: 16
---

# CLI, SDK and MCP

## CLI and SDK {#cli}

```text
meshshade-cli --version
meshshade-cli describe
meshshade-cli invoke scene.inspect
meshshade-cli mcp
```

`describe` returns operation schemas. `invoke` runs one operation. `jsonl` keeps a document in memory across calls. In C++, link `MeshShade::SDK` and use `meshshade::Session::tools()`. To add a native operation, call `Session::register_extension(...)`.

The Python client ships in `bin/resources/meshshade_sdk.py`.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as app:
    mesh = app.invoke("mesh.add", type="box", name="Example")
    print(mesh["id"])
```

The live Python SDK uses `Client(port=8765, token=...)`. The `/v1` endpoint requires `MESHSHADE_TOKEN`, a bearer credential with at least 32 characters.

For `mesh.create` and `mesh.create_file`, use either `normals` per vertex or `corner_normals` in polygon order (3 vectors per triangle, 4 per quad). Supply nonzero vectors. Different corner normals split vertices without moving the surface. `mesh.read` returns vertex normals, after modifiers with `evaluated=True`. On profiles, `smooth_angle` sets the crease threshold between side faces in degrees. Caps stay flat.

The Python client exposes `material.bake_high_to_low`. Pass two object IDs, an empty destination and distances in metres. Map attachment is optional and disabled by default in the SDK.

```python
result = c.bake_high_to_low(high, low, "bakes/door", slot=0, resolution=2048,
                            front=0.03, back=0.02, rays=24, padding=16,
                            directx_normal=True, attach=True)
print(result["misses"], result["texels"], result["maps"])
```

Pass `materials` and `face_materials` to `mesh.create` to assign a zero-based slot to each polygon. The SDK sends large mesh requests through a temporary local file using `mesh.create_file`. The client and MeshShade must be able to read the same path. Existing scripts use slot 0. The following example assigns the first eight polygons of a frame to another material.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as app:
    frame = app.invoke("mesh.frame", dimensions=[2, .2, 1], thickness=.1, chamfer=.1)
    obj = frame["id"]
    trim = app.invoke("material.add", id=obj, name="Copper", color=[.72, .24, .08], metallic=.9)
    app.invoke("material.assign", id=obj, slot=trim["slot"], faces=list(range(8)))
    app.invoke("paint.resolution", id=obj, slot=trim["slot"], resolution=2048)
    app.invoke("scene.save", path="Frame.meshshade")
```

## Create meshes with an AI client {#ai-clients}

An MCP client can request a smaller catalogue. Every profile keeps the basic tools and adds `tools.find`, which searches the full catalogue, and `tools.invoke`, which calls any tool found there.

```text
meshshade-cli mcp --tools modeling
meshshade-cli describe --tools essential
MeshShade.exe --mcp-port 8765 --mcp-tools modeling
```

The profiles are `full` (default), `essential`, `modeling`, `materials`, `sculpt`, `animation`, `production` and `cad`. `MESHSHADE_MCP_TOOLS` makes the same choice for the editor. The `--mcp-profile` access profile is separate and still applies.

The `materials` and `production` profiles both include `material.audit`. In Python, run `report = app.audit_materials()` on the open scene. Check `report["issue_counts"]` for totals and `report["slots"]` for per-material details. Review any suggested `fix` before applying it. The audit leaves the scene unchanged.

For faces and reference photos, use `--tools sculpt` or `--tools animation`. Both expose `mesh.zone.*`, `view.photo.*`, `mesh.photo.*`, `mesh.face.*` and `mesh.preview_image`. Choose `animation` for `mesh.morph.extract_zone`, `mesh.morph.freeze`, `mesh.morph.save` and `mesh.morph.load`. The `production` profile includes `mesh.export_unreal_update` and `mesh.preview_image`.

In the Python SDK, `c.zone_remove(obj, name)` keeps the current mask. `c.photo_remove(obj, view)` removes the view, landmarks and contours from the project and leaves the image on disk.

- **See the result**. `render.sheet` frames the scene, a group or a list of objects and puts several views in one picture. Without `path`, `render.sheet` and `render.image` return the picture directly to the MCP client. `fit` frames the visible objects in `render.image`.
- **Measure**. Creation and editing tools return `measure` with size, bounds, area, volume and open edges, in scene metres. Above 200,000 triangles, request area, volume and open edges with `mesh.measure`, which also reports the gap between two objects.
- **Assemble without partial failures**. `scene.batch` runs a list of tools as one undo step. If a step fails, the scene does not change. `"as": "base"` names a result and `"$base.id"` reuses it. `dry_run` checks the list without applying it.
- **Cut and join**. `mesh.boolean` computes an exact union, difference or intersection of closed meshes, without Blender or a voxel grid. Flush and nearly coincident faces are accepted, and an operand may overlap itself. `tolerance` sets the distance in metres below which two surfaces touch. A refusal names both objects and gives the position of the open edges.
- **Understand a refusal**. `describe` documents each parameter with its unit and default. A value out of range returns the value received and the accepted interval. An unknown parameter suggests the closest name.
- **Create shapes**. `mesh.revolve` turns a `[radius, height]` profile about Z. `segments` and `rings` set the resolution of primitives. `mesh.select_vertices` and the `where` filter of `mesh.transform_vertices` pick a region by box, sphere or direction.
- **Organize**. `group.set` puts objects in groups such as `Car/Wheels`. `group.transform`, `group.duplicate`, `group.visibility` and `group.remove` act on the whole group.
- **Deliver**. `mesh.unwrap` creates UVs without overlaps and joins neighbouring islands when their common border has the same shape (`join`). A `seam_angle` above 90 also unfolds boxes over their sharp edges: far fewer islands, but a baked normal map shows those edges. `mesh.export` writes GLB, OBJ, STL or PLY. Both work without Blender. The export is static. For skeletons, animation, FBX and BLEND, use `scene.export_file`.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    result = c.batch([
        ["mesh.add", {"type": "box", "dimensions": [2, 1, .5]}, "base"],
        ["mesh.add", {"type": "cylinder", "dimensions": [.4, .4, 2], "segments": 48}, "hole"],
        ["mesh.boolean", {"id": "$base.id", "operands": ["$hole.id"], "mode": "difference",
                          "operand_action": "remove"}, "part"],
        ["mesh.unwrap", {"id": "$part.id"}],
        ["group.set", {"ids": ["$part.id"], "group": "Bracket"}],
    ])
    part = c.invoke("scene.inspect")["objects"][0]["id"]
    print(c.measure(part)["volume"])
    c.sheet("Bracket.png", ["front", "right", "top", "iso"], group="Bracket")
    c.export("Bracket.glb", [part])
```

## Check an assembly {#contacts}

`scene.check_contacts` examines placed parts, visible ones or those given by `ids` or `group`. It measures surfaces, not bounding boxes, in scene metres. For a single object it compares its separate pieces. `parts=true` does the same for several objects.

| Issue | Meaning | Setting |
|---|---|---|
| `support`, `attachment` | A fixing or a declared end no longer touches its target. | `support.set`, `attachments` |
| `floating` | A piece without contact with the rest. The nearest one is given with its distance. | `ground` accepts pieces resting on the floor. |
| `gap` | Two close pieces do not touch. `connected` means other pieces link them. | `search`, 0.01 m by default |
| `opening` | The joint touches on one side and opens on the other. | `max_opening` |
| `overlap` | Penetration deeper than expected. | `max_overlap`, `allow` |
| `doubled_surface` | Two coincident faces with the same orientation, which flicker when rendered. | `allow` |

Without `max_overlap` or `max_opening`, penetrations and openings are measured in `contacts` and raise no issue. `allow` declares pairs that are meant to interlock. Depths and openings are sampled over the contact area, gaps are exact. The inside of an open piece is undefined, `open_pieces` counts them. `issue_counts` gives the totals, `limit` caps the list.

`moving` names the pieces that must keep play, such as a wheel, a hatch or a nozzle. Their play is no longer reported as a gap. `clearance` means less play than `min_clearance`, `blocked` a contact and `floating` a piece farther than `max_clearance`. List the hinge in `allow`.

```python
report = c.check_contacts(moving=[dict(id=hatch, min_clearance=.003, max_clearance=.006)], allow=[[hatch, hinge]])
```

`support.set` seats a part on a surface and stores the link in the project. `support.preview` announces the moves and `support.follow` applies them after the support changes shape, position or orientation. A part whose support is gone stays in place and appears in `lost`.

```python
with Client("meshshade-cli.exe") as c:
    wing = c.invoke("mesh.add", type="sphere", dimensions=[4, 2, .4], position=[0, 0, 0])["id"]
    screw = c.invoke("mesh.add", type="cylinder", dimensions=[.04, .04, .02])["id"]
    c.attach(screw, wing, position=[.5, 0, .2], seat=[0, 0, -.01], offset=-.002)
    c.invoke("mesh.transform_vertices", id=wing, operation="scale", value=[1, 1, 1.5])
    print(c.preview_follow([screw])["moved"])
    print(c.follow([screw])["moved"])
    report = c.check_contacts(max_overlap=.005, max_opening=.001)
    for i, issue in enumerate(report["issues"][:5]):
        print(issue["kind"], issue["position"])
        c.show(f"Defect{i}.png", issue["position"], radius=.1)
```

In the SDK, `c.clear_support([screw])` removes the link without moving the part. Use `c.clean_borders(obj)` to inspect material borders, then `c.clean_borders(obj, apply=True)` to straighten them.

`focus` in `render.sheet` and `render.image` frames a defect. Give `position` and `radius`, or `id` and `faces` to paint those faces red. Geometry farther away is left out of the picture, the project does not change.

## Export an expression for CyDNA {#cydna}

In a Python session `c`, `neutral` and `target` are the IDs of a resting face and an edited copy. They must have matching topology and vertex order. A weight of 0.5 previews the blend halfway. Use the `.json` extension to inspect the deltas as text.

```python
report = c.verify_canonical(neutral, target)
if report["valid"]:
    c.morph_extract_delta(neutral, target, "JawOpen", category="FacsExpression")
    c.morph_apply(neutral, "JawOpen", 0.5)
    c.morph_export_cydna(neutral, "Jaw.cydnapack", name="JawOpen", part="Head")
else:
    print(report)
```

## Mix faces by zone {#face-zones}

`neutral` and `donor` need the same vertices and polygons. A named zone keeps a painted mask with the object. `mesh.morph.extract_zone` takes that zone from the donor and seats it on the skin around it. With `split`, shape, size and position get separate weights. Weight 0 gives back the neutral mesh and nothing moves outside the zone.

```python
c.zone_store(neutral, "nose")  # the painted sculpt mask
r = c.morph_extract_zone(neutral, donor, "nose", "nose_A", split=["shape", "size", "position"])
print(r["size"], r["seam_gap_mm"], r["flipped_faces"])
c.morph_apply(neutral, "nose_A", 1)
c.morph_apply(neutral, "nose_A_size", .5)
c.invoke("mesh.region.deform", id=neutral, zone="nose", offset=[0, .001, 0],
         contact_tolerance_mm=.05, apply=True)
c.morph_save(neutral, "Face.msmorph")
c.morph_freeze(neutral)
```

`contact_tolerance_mm` accepts new crossings below that depth and still reports them. Without it, any new crossing refuses the edit. `mesh.morph.freeze` bakes the `FaceIdentity` targets into the neutral mesh and keeps the expressions. `mesh.morph.load` reads the saved file on a mesh with the same triangles, or raw `.morph` files with `format="ue27"`.

From 16 MiB of data, `scene.save` puts large arrays in a binary file inside the `.assets` folder. Keep that folder with the project. Pass `binary=False` to keep everything in the JSON file.

## Bake, check and seat a talking face {#face-bake}

The expressions of a face are moves computed for its own shape. `mesh.face.bake` freezes a mixed face and blends the expressions of each donor into its zone, with the weight, size and place of its targets. Donors must still be in the scene with expressions of the same names. Without `apply=True`, nothing changes.

```python
trial = c.face_bake(neutral)
print(trial["check"]["verdict"], trial["check"]["review"])
c.face_bake(neutral, apply=True, name="New head",
            expected_document_stamp=trial["document_stamp"])
c.preview_image(neutral, path="Sheet.png", frame="face", poses=[
    {"name": "rest", "weights": {}},
    {"name": "blink", "weights": {"eyeBlinkLeft": 1, "eyeBlinkRight": 1}}])
```

`c.face_check(obj, reference)` measures the gap between lids and eyeballs, the opening left by a blink, the lips at rest, folded faces and the size of every expression. Each line answers `bon` or `à revoir`. `c.face_seat_lids(obj)` brings sunk lids back in front of the eyeball, at rest and in every expression. A lid is reported when it lies more than 0.2 mm behind the eyeball, so a smaller fault on a head with a wide healthy gap may pass. Look at the sheet as well.

`mesh.preview_image` draws grey pictures on the processor. It does not need a graphics card.

## Match photos {#photos}

Link 20 to 40 pixels of a photo to points of the model, then solve its camera. The error of each landmark is in millimetres. Over 6 mm it is nearly always misplaced. Raw Unreal points look towards +Y: add `front="+y"` when loading the photo.

```python
c.photo_load(head, "Front.png", "front", pose="front")
c.photo_mark(head, "front", [{"name": "nose", "px": [593, 760], "vertex": 1204}])  # and the others
for view in c.photo_solve(head)["views"]:
    print(view["name"], view["rms_mm"])
c.photo_contour(head, "front", "jaw", line, outside="right")
print(c.photo_measure(head, path="Gaps.png")["views"])
trial = c.photo_fit(head, "face", lock=["eyelids"])
c.photo_fit(head, "face", lock=["eyelids"], apply=True, expected_document_stamp=trial["document_stamp"])
```

`mesh.photo.fit_shape` finds the smoothest change that brings a zone onto the landmarks and contours. It writes the `photo_fit` target. Locked zones and the rest of the model keep their exact position. A move of more than 15 mm stops the fit and names the nearest contour or landmark.

## Update a character in Unreal {#unreal-update}

`mesh.export_unreal_update` changes the shape and the expressions of a skeletal mesh that already exists in Unreal, without a new import. Points keep their number. Bones, skin weights, materials and hair stay those of Unreal.

The **MeshShade Update** plugin is in the installed `Unreal/MeshShadeUpdate` folder. It holds C++ and must be compiled for each Unreal version. With Unreal closed, copy it into the `Plugins` folder of the project. A C++ project compiles it when it opens. For a Blueprint project, compile it once and copy the result:

```text
Engine\Build\BatchFiles\RunUAT.bat BuildPlugin -Plugin=PATH\MeshShadeUpdate.uplugin -Package=OUTPUT -TargetPlatforms=Win64
```

Read the character in the Python console of Unreal:

```python
import meshshade_update
meshshade_update.read("/Game/People/SK_Head", "C:/Work/Head")
```

Edit it with the SDK:

```python
head = c.invoke("mesh.surface.load", path="C:/Work/Head/surface.msf")["id"]
c.morph_load(head, "C:/Work/Head/Morphs", format="ue27", category="FacsExpression", weight=0)
c.export_unreal_update(head, "C:/Work/Head_new", source="C:/Work/Head")
```

Then check and write in Unreal. The second call saves the asset over the old one, so keep a copy.

```python
meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new")
meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new", apply=True)
```

Every file is checked before anything is written. The update is refused when the mesh in Unreal has another number of points or is no longer at its starting position. Only LOD 0 is written. Unreal rebuilds the LODs it generated, not imported ones. Both calls also work without a window, with `UnrealEditor-Cmd.exe Project.uproject -run=pythonscript -nullrhi -script="meshshade_update.py update /Game/People/SK_Head C:/Work/Head_new"`.

## Profiles and decals {#decals}

Creation helpers return object IDs. Distances are in metres. Use `extrude` for a simple XY outline, `sweep` for a 3D path and `loft` for matching sections with the same corner count and order. Omit the repeated closing vertex. Use `tube`, `beam` and `panel` for pipes, beams and chamfered panels. These create editable geometry natively. Tight bends may self-intersect. `faces` filters local polygons by normal, angle in degrees, area in square metres or material slot. `assign_where` filters and assigns in one operation.

```python
from meshshade_sdk import Client, rectangle

with Client("meshshade-cli.exe") as c:
    panel = c.panel(2, 1, .2, bevel=.025, chamfer=.1)
    slot = c.invoke("material.add", id=panel, name="Face")["slot"]
    c.assign_where(panel, slot, normal=[0, 0, 1], angle=2)
    tube = c.tube([[0, 0, 0], [1, 0, 0], [2, 1, 0]], .05, end_radius=.03)
    beam = c.sweep(rectangle(.1, .2), [[0, 0, 0], [0, 0, 1]])
    mark = c.project_decal(panel, "Badge.png", [0, 0, .2], [.7, .4, .05])
    c.invoke("scene.save", path="Panel.meshshade")
    c.export_decals("Exchange", glb=True, unreal=True)
```

In **+ → Decals**, set the full size, choose **Project onto surface** or **Place mesh decal**, select an RGBA PNG or **MeshShade.Decal.1** JSON preset and click a surface. Escape cancels placement. To use an existing single-material UV object, choose **Material → Use UV mesh as decal**. Adjust pose under **Object**, opacity, order and projection under **Material**. Projections are world-space boxes clipped to their receiver. Use **Freeze to mesh decal** to keep the current cut when moving or removing the receiver.

**Export decals for Unreal + GLB** requires Blender and an empty folder. GLB carries the markings as transparent UV meshes. In Unreal Editor, open the level containing the receiver alone, enable Python and Editor Scripting Utilities, then run the packaged `unreal_decals.py`. Check the projected surfaces before saving the level. This manual import runs independently of MeshShade Live.

## Bevels and module sockets {#modules}

In **Model → Tools → Mesh tools → Bevel**, select edges or set the minimum angle between face normals. The radius is in metres after scaling. Use 1 segment for a chamfer or up to 32 to round the edge. **Clamp radius** reduces the radius to fit nearby faces. **Smooth bevel** smooths the rounded strips. Large flat faces retain their UVs.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    a, b = [c.invoke("mesh.frame", dimensions=[1.5, .15, 2],
                     thickness=.13, chamfer=.1)["id"] for _ in range(2)]
    for obj in (a, b):
        result = c.bevel(obj, .018, segments=6, angle=30)
        print(result["beveled_edges"], result["radius"], result["clamped"])
        c.socket(obj, "R", "PERSONNEL", [.75, 0, 0], [1, 0, 0], polarity="plug")
        c.socket(obj, "L", "PERSONNEL", [-.75, 0, 0], [-1, 0, 0], polarity="socket")
    c.snap(b, "L", a, "R", turn=0, gap=0)
    print(c.sockets(b))
    c.invoke("view.set", cyveyl_preview=True)
    c.invoke("scene.save", path="Modules.meshshade")
```

`mesh.bevel` also accepts pairs of base mesh vertex indices. For example, use `c.bevel(obj, .005, edges=[(0, 1)], slot=1)` if a second material exists. Choose either `edges` or `angle`. Where the shape leaves no room the radius is reduced and `reduced` says where. `clamp=False` refuses instead. `protect`, `protect_boxes` and `protect_zone` keep edges sharp. Native bevels target convex edges on closed solids, including three-way corners and regular rims around openings. If a cut would cross another surface, reduce the radius or change the selection. For complex re-entrant edges use `mesh.blender_edit` with `method="bevel"`.

In **Object → Module sockets**, give the socket a name unique to the object, a type, a local position in metres, an outward normal and a non-parallel up vector. Click **Add socket**. To align the active module, pick a saved socket and a compatible target, then click **Snap module**. Types must match. A `plug` mates with a `socket` and `neutral` accepts either. The normals face each other. Use `turn` for roll around the target normal in degrees and `gap` for separation in metres.

The commands `socket.set`, `socket.list`, `socket.remove` and `socket.snap` use the same frame. Sockets are saved in the project. Snapping moves the base object once, without a persistent constraint or collision detection.

## Instances, LODs and volumes {#production}

In **Instances, LODs and volume**, create a linked copy or detach it to edit its geometry. A source controls the evaluated mesh and sockets. Each placement keeps its own transform and materials. Detach followers before deleting a source. Linked projects use format 9. Keep an earlier copy for older readers.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    source = c.invoke("mesh.add", type="sphere", dimensions=[2, 2, 2])["id"]
    other = c.instance(source, offset=[3, 0, 0])
    batch = c.generate_lods([source, other], [.80, .55, .30], sharp_angle=55)
    for level in batch["levels"]:
        print(level["source"], level["level"], level["triangles"])
    print(batch["skipped"])
    c.detach(other)
    params = dict(mode="base", resolution=96, strength=.8, smooth=5,
                  protect=[dict(min=[-.2, -1, -1], max=[.2, 1, 0])])
    preview = c.reconstruct_volume(other, **params)
    print(preview["silhouette_change"], preview["topology"])
```

For modular layouts, call `c.assemble(layout, {"A": "A.meshshade"})` with one static object per file. Supply an `instances` list with `id`, `module`, `origin_m` in metres and optional `yaw_deg`. Each item in `links` pairs two endpoints, for example `[["p1","right"],["p2","left"]]`. The first placement of each module becomes the source. Run `scene.check_connections` to check positions, occupancy, types and orientation after moving parts. Connections do not move objects. Preview `c.refresh_source(source, path)` before repeating with `apply=True`. Keep material names, count and order unchanged.

**LOD** — Supply decreasing ratios relative to the source. Open edges, split UVs, material boundaries, creases and vertices masked above 50% are protected. A level can exceed its target (`constrained`). Duplicates appear in `skipped`. Levels are hidden independent static objects. Regenerate after editing the source. Export each level by ID with `scene.export_file`. For Unreal, supply UCX on the base FBX and import subsequent files as LODs. A single-object FBX export drops the trailing `_LOD1`, `_LOD2`, etc. from the socket prefix. Use a separate GLB without collision geometry for Shaderixel painting.

**Volume** — On a closed mesh, `solid` retains interior intervals, `base` extends hit columns towards the local floor according to `strength`, and `envelope` fills between the first and last Z hits. Supply three local dimensions in metres with `dimensions`. Each local `protect` box restores original occupancy before smoothing. Silhouette metrics compare voxels before smoothing. Sub-voxel details can disappear. Review `warnings`, `lost_surface`, `odd_columns`, components, intersections and openings. Once approved, `c.reconstruct_volume(other, apply=True, **params)` hides the source and creates an undoable neutral copy. Unwrap the copy with `c.unwrap_uv(id, angle=38)` (Blender), check `c.analyze_topology(id, uv_overlaps=True)`, then reproject textures and masks.

## Transfer and delivery {#delivery}

`mesh.transfer_attributes` measures deviations between distinct objects in scene space in metres. Check misses, opposing normals and face distribution. With `apply=True`, it transfers linear RGBA, sculpt masks and available UV1. Target UV0 stays intact. Use `materials="copy"` for compatible UVs or `materials="atlas"` to share a baked target atlas among the original slot names. The source face nearest each polygon centre determines its slot. Exceeding the distance limit prevents application. Use `fit_bounds=True` to fit local bounds after intentional resizing.

```python
from meshshade_sdk import Client, ShaderixelLive

with Client("meshshade-cli.exe") as c:
    source = c.invoke("mesh.add", type="box", dimensions=[2, 1, 1])["id"]
    result = c.finish_asset(source, "Delivery", volume=dict(resolution=48, smooth=2),
                            front=.12, back=.12, nearest_distance=.4, resolution=512,
                            view=dict(target=[0, 0, .5], distance=5, pitch=.3, yaw=-1.3))
    print(result["ready"], result["warnings"])
    if result["ready"]:
        mesh = result["target"]
        c.generate_lods([mesh], [.65, .35], distances=[12, 30])
        print(c.invoke("scene.budget"))
        c.export_unreal_assembly("Kit", objects=[mesh], hierarchical=True)
```

`finish_asset` needs a new directory. It creates a reconstructed copy or edits a supplied independent single-material working target. Set `quad_faces` to create new topology using QuadriFlow. Edits are individually undoable. After correcting winding it tries several Blender projections. Use `uv_angles=()` to keep existing UVs. Input textures require repeating, untransformed UV0. Flatten complex coatings before baking.

`report.json` distinguishes unresolved misses, nearest-surface recovery and opposing normals. Nearest recovery is disabled by default. Remaining misses leave maps on disk without binding them. Recovery above 25% triggers a warning by default. Review warnings even when a GLB exists. Comparisons use a common camera. If Pillow is installed the mean channel error includes silhouette and lighting changes.

**Geometry and display** — For an exact cut, use `c.combine(a, b, "difference")`. `c.boolean(a, b, "difference", resolution=128)` previews a native voxel operation. Other modes are `union` and `intersection`. Supply closed solids. Sub-voxel details can disappear. Applying creates an independent neutral result and hides both sources. `c.bevel(obj, .02, adaptive=True)` reduces the radius on detected intersections, degenerate faces or non-manifold edges. `c.audit_asset(obj, triangles=500000)` combines object topology with a visible scene budget. Byte estimates count geometry and image payloads.

Compatible Vulkan raster placements share vertex buffers and batch by material. Increasing LOD distances are measured from camera to pivot, with one level per placement or array. Changing base geometry disables stale levels. Ray renderers keep full detail.

**Unreal** — Provide `ucx={source: boxes}` for local collisions. Run the package’s `unreal_assembly.py` in the editor with Python and Editor Scripting Utilities to create an ISM or HISM Blueprint in a fresh content folder. LODs are imported in order with Unreal handling screen transitions. Variants share textures and PBR parents. Files are named after the object, or with `names={source: "SM_MN_004"}`. Each slot keeps its height map and POM settings. In Unreal, depth and step counts are instance parameters and a zero depth keeps relief off. Coatings and paint layers need separate preparation. Check warnings in `assembly.json`.

**To Shaderixel** — `shaderixel.exchange` checks materials, UV ranges and the installed version before writing a recipe. It picks direct import or reprojection onto new UVs. If neither can work, it stops, names the materials and triangles involved and explains how to prepare a compatible copy. Details are in `preflight` inside `channels.json`.

**Shaderixel Live** — With a dedicated Paint 3D session, create `bridge = ShaderixelLive(c, mesh, shaderixel_cli_path, pid)`. This adds a fill and syncs base color, roughness and metallic. Call `bridge.tick()` or `bridge.watch(stop_event)` from the script owning the client. A changed tab or conflicting edits to the same channel interrupt writes. Save the document in Shaderixel. Use the existing SXL link for coating updates.

## Mesh exchange and inspection {#exchange}

Use `scene.exchange_info` to check the Blender executable. Set `MESHSHADE_BLENDER` to its path before starting the client. The SDK calls below use the same operations as the CLI and MCP.

```python
from meshshade_sdk import Client

with Client("meshshade-cli.exe") as c:
    assert c.invoke("scene.exchange_info")["available"]
    obj = c.invoke("scene.import_file", path="part.glb")["selected"]
    report = c.analyze_topology(obj, intersections=True, uv_overlaps=True, resolution=4096)
    print(report["raw"]["boundary_edges"], report["welded"]["samples"])
    print(c.repair_orientation(obj))  # preview only
    c.invoke("scene.save", path="part.meshshade")

with Client("meshshade-cli.exe") as c:
    c.invoke("scene.open", path="part.meshshade")
    print(c.invoke("scene.export_file", path="verified.glb")["exchange"])
```

- **Blender**. One instance stays ready after the first operation and closes after 60 idle seconds. `MESHSHADE_WARM_BLENDER=0` restores one process per operation. Imports read a single animation. `clip` selects it by name, and `warnings` lists the others along with unsupported content.
- **GLB and glTF**. Embedded, base64 and local PNG or JPEG images under the source folder are deduplicated by content. Move the project together with its `.assets` directory. Projects with glTF metadata or new channels require project format 8. GLB export rebuilds tangents with Blender and converts DirectX normals to OpenGL. UV1 to UV3, transforms and sampler settings survive exchange. The viewport samples UV0 and supports a subset of PBR extensions. Read `exchange.warnings`.
- **FBX**. If Blender wrote vertex colors as sRGB, pass `vertex_colors="srgb"` to `scene.import_file` to convert them to linear values. FBX does not specify the encoding, so check the source export settings before choosing. Sockets become `SOCKET_` nodes with a SHA-256-linked `.meshshade.json` manifest. Map symmetric `peer` connections to `neutral`. For one module, pass a list of boxes as `ucx` to `scene.export_file`. Each box has `centre` and full `size` in metres with three optional orthonormal `axes`, in exported mesh coordinates after rotation and scale. The manifest and reimport report retain the supplied volumes.
- **Topology**. In the editor, open **Model → Modifiers → Topology and UVs** for a base mesh report and a winding preview. `mesh.analyze_topology` compares original indices to a virtual weld. Default `tolerance` is zero for exact positions, in local metres. `limit` caps details without changing counts. Indices start at zero. `checks` sorts every check into `passed`, `failed`, `not_run` or `no_data`. Self-intersections and UV overlaps only run on request. Each sample gives its scene position and material. Intersection and contact checks compare triangles with no shared vertex. UV overlap counts pairs of intersecting interiors on UV0. Density assumes a square image. Review intentional openings, contacts and stacked islands manually.
- **Orientation and bevel**. `mesh.repair_orientation` previews a minimal set of polygon reversals per component. Use `apply=True` for an undoable edit. Custom normals and global orientation are retained. The `bevel` type for `modifier.add` takes local `radius`, `segments`, `angle`, `smooth` and `clamp`. Colors and UV1 to UV3 are interpolated from the nearest triangle on new surfaces. Check seams after editing.
- **Stretch and borders**. `uv.stretch` reports, per material, the share of area whose texture is stretched beyond 4:1, adjustable with `threshold`. Object and texture scale both count. `material.clean_borders` finds saw-toothed material borders along diagonals, `apply=true` straightens them.
- **Attributes**. Supply `uv1`, `uv2` and `uv3` alongside `uv` in `mesh.create`, in that order and not limited to the 0–1 tile. MeshShade preserves the names of imported UV and color layers when you save the project or export to BLEND or FBX. Use `colors` per vertex or `corner_colors` per polygon corner. `mesh.read` returns linear RGBA values in [0, 1] on split vertices. `Client.ice_mesh` encodes opaque `qanga.ice.v1` data from normalized curvature and measured thickness in cm. Material extras describe `COLOR_0`. Multiply squared alpha by `spanCm` to recover clamped thickness. Generic viewers may tint the material with the mask. Configure the target shader to read data.
- **Projection**. `material.bake_high_to_low` returns a `miss_mask` path. White pixels mark missed rays. With `transfer_material=True`, the same hits also transfer base color, ORM and available `source_mesh_maps` and `vertex_colors`. This requires untransformed repeating UV0 and flattened coatings. Source masks remain separate from the newly baked `mesh_maps`.

## Local MCP {#mcp}

`meshshade-cli mcp` serves an independent document over stdio. To automate the open editor, run `meshshade --mcp-port 8765` and connect to `http://127.0.0.1:8765/mcp`. `/.well-known/cymcp` advertises the server and whether a token is required.

| Profile | Token on `/mcp` | Allowed tools |
| --- | --- | --- |
| `free` (default) | No | All exposed tools |
| `local_controlled` | No | Read-only tools |
| `token_only` | Yes | All exposed tools |
| `protected` | Yes | Read-only tools |

Set `--mcp-profile PROFILE` or `MESHSHADE_MCP_PROFILE` for the current launch. The editor also reads a saved `access_profile` from `MeshShade/editor.json`. In Free, a local MCP client can create and change mesh geometry with the same exposed tools as the editor.

**Unsaved work** — In the editor, `scene.open` and `scene.new` return the `UnsavedChanges` error when the displayed project has changes. Call `scene.save` first, or pass `discard_changes=true` to lose them. The CLI is not affected. The editor also keeps recovery copies and offers them at the next start after an unexpected exit. `MESHSHADE_RECOVERY_DIR` sets their folder and `MESHSHADE_RECOVERY_SECONDS` their interval.

## Extensions and Ollama {#plugins}

Python extensions live in `resources/plugins` or the directory selected by `MESHSHADE_PLUGINS`. Each declares its commands in `plugin.json` and runs in a separate process. Use **Edit → Run Python extension** to invoke a plugin. The bundled lathe plugin generates a vase.

**Design assistant** can ask a local Ollama model to propose a primitive assembly and validate it before applying it to the document. Use `MESHSHADE_OLLAMA_URL` and `MESHSHADE_OLLAMA_MODEL` to select the instance and model.

## Shared CyModelHub models {#modelhub}

In **Design assistant**, choose **CyModelHub** as the **Model source**, search the catalogue and select a text GGUF model. Install [CyModelHub](https://github.com/MrMybal/CyModelHub/releases/latest) and make the llama.cpp `llama-completion` executable available on PATH or set `MESHSHADE_LLAMA_COMPLETION` to its path. Set `CYMODELHUB_SERVICE` if the client needs the path to the installed service.

The assistant checks the selected model's exact ID and compatibility before loading. If CyModelHub reports that a model is absent or unverified, use CyModelHub to install or verify it. MeshShade sends the ready entry's shared file path directly to llama.cpp for reading.

Via CLI, SDK or MCP, use `ai.modelhub.list` with an optional `query`, then `ai.modelhub.resolve` with the selected `id`. Pass that ID as `modelhub_id` to `ai.suggest_design` along with the `prompt`.
