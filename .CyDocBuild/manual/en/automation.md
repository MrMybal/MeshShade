---
id: automation
title: CLI, SDK and MCP
description: Automate mesh creation and connect tooling to a document.
section: MeshShade manual
parent: overview
order: 6
revision: 9
---

# CLI, SDK and MCP

## CLI and SDK {#cli}

```text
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

`mesh.bevel` also accepts pairs of base mesh vertex indices. For example, use `c.bevel(obj, .005, edges=[(0, 1)], slot=1)` if a second material exists. Choose either `edges` or `angle`. Native bevels target convex edges on closed solids, including three-way corners and regular rims around openings. If a cut would cross another surface, reduce the radius or change the selection. For complex re-entrant edges use `mesh.blender_edit` with `method="bevel"`.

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

**Volume** — On a closed mesh, `solid` retains interior intervals, `base` extends hit columns towards the local floor according to `strength`, and `envelope` fills between the first and last Z hits. Supply three local dimensions in metres with `dimensions`. Each local `protect` box restores original occupancy before smoothing. Silhouette metrics compare voxels before smoothing. Sub-voxel details can disappear. Review `odd_columns`, components, intersections and openings. Once approved, `c.reconstruct_volume(other, apply=True, **params)` hides the source and creates an undoable neutral copy. Unwrap the copy with `c.unwrap_uv(id, angle=38)` (Blender), check `c.analyze_topology(id, uv_overlaps=True)`, then reproject textures and masks.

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

**Geometry and display** — `c.boolean(a, b, "difference", resolution=128)` previews a native voxel operation. Other modes are `union` and `intersection`. Supply closed solids. Sub-voxel details can disappear. Applying creates an independent neutral result and hides both sources. `c.bevel(obj, .02, adaptive=True)` reduces the radius on detected intersections, degenerate faces or non-manifold edges. `c.audit_asset(obj, triangles=500000)` combines object topology with a visible scene budget. Byte estimates count geometry and image payloads.

Compatible Vulkan raster placements share vertex buffers and batch by material. Increasing LOD distances are measured from camera to pivot, with one level per placement or array. Changing base geometry disables stale levels. Ray renderers keep full detail.

**Unreal** — Provide `ucx={source: boxes}` for local collisions. Run the package’s `unreal_assembly.py` in the editor with Python and Editor Scripting Utilities to create an ISM or HISM Blueprint in a fresh content folder. LODs are imported in order with Unreal handling screen transitions. Variants share textures and PBR parents. Coatings, paint layers and POM need separate preparation. Check warnings in `assembly.json`.

**Shaderixel** — With a dedicated Paint 3D session, create `bridge = ShaderixelLive(c, mesh, shaderixel_cli_path, pid)`. This adds a fill and syncs base color, roughness and metallic. Call `bridge.tick()` or `bridge.watch(stop_event)` from the script owning the client. A changed tab or conflicting edits to the same channel interrupt writes. Save the document in Shaderixel. Use the existing SXL link for coating updates.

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

- **GLB and glTF**. Embedded, base64 and local PNG or JPEG images under the source folder are deduplicated by content. Move the project together with its `.assets` directory. Projects with glTF metadata or new channels require project format 8. GLB export rebuilds tangents with Blender and converts DirectX normals to OpenGL. UV1, transforms and sampler settings survive exchange. The viewport samples UV0 and supports a subset of PBR extensions. Read `exchange.warnings`.
- **FBX**. Sockets become `SOCKET_` nodes with a SHA-256-linked `.meshshade.json` manifest. Map symmetric `peer` connections to `neutral`. For one module, pass a list of boxes as `ucx` to `scene.export_file`. Each box has `centre` and full `size` in metres with three optional orthonormal `axes`, in exported mesh coordinates after rotation and scale. The manifest and reimport report retain the supplied volumes.
- **Topology**. In the editor, open **Model → Modifiers → Topology and UVs** for a base mesh report and a winding preview. `mesh.analyze_topology` compares original indices to a virtual weld. Default `tolerance` is zero for exact positions, in local metres. `limit` caps details without changing counts. Indices start at zero. Null denotes an unchecked or inapplicable metric. Intersection and contact checks compare triangles with no shared vertex. UV overlap counts pairs of intersecting interiors on UV0. Density assumes a square image. Review intentional openings, contacts and stacked islands manually.
- **Orientation and bevel**. `mesh.repair_orientation` previews a minimal set of polygon reversals per component. Use `apply=True` for an undoable edit. Custom normals and global orientation are retained. The `bevel` type for `modifier.add` takes local `radius`, `segments`, `angle`, `smooth` and `clamp`. Colors and UV1 are interpolated from the nearest triangle on new surfaces. Check seams after editing.
- **Attributes**. Supply `uv1` alongside `uv` in `mesh.create`. Use `colors` per vertex or `corner_colors` per polygon corner. `mesh.read` returns linear RGBA values in [0, 1] on split vertices. `Client.ice_mesh` encodes opaque `qanga.ice.v1` data from normalized curvature and measured thickness in cm. Material extras describe `COLOR_0`. Multiply squared alpha by `spanCm` to recover clamped thickness. Generic viewers may tint the material with the mask. Configure the target shader to read data.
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

## Extensions and Ollama {#plugins}

Python extensions live in `resources/plugins` or the directory selected by `MESHSHADE_PLUGINS`. Each declares its commands in `plugin.json` and runs in a separate process. Use **Edit → Run Python extension** to invoke a plugin. The bundled lathe plugin generates a vase.

**Design assistant** can ask a local Ollama model to propose a primitive assembly and validate it before applying it to the document. Use `MESHSHADE_OLLAMA_URL` and `MESHSHADE_OLLAMA_MODEL` to select the instance and model.

## Shared CyModelHub models {#modelhub}

In **Design assistant**, choose **CyModelHub** as the **Model source**, search the catalogue and select a text GGUF model. Install [CyModelHub](https://github.com/MrMybal/CyModelHub/releases/latest) and make the llama.cpp `llama-completion` executable available on PATH or set `MESHSHADE_LLAMA_COMPLETION` to its path. Set `CYMODELHUB_SERVICE` if the client needs the path to the installed service.

The assistant checks the selected model's exact ID and compatibility before loading. If CyModelHub reports that a model is absent or unverified, use CyModelHub to install or verify it. MeshShade sends the ready entry's shared file path directly to llama.cpp for reading.

Via CLI, SDK or MCP, use `ai.modelhub.list` with an optional `query`, then `ai.modelhub.resolve` with the selected `id`. Pass that ID as `modelhub_id` to `ai.suggest_design` along with the `prompt`.
