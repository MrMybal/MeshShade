---
id: automation
title: CLI, SDK and MCP
description: Automate mesh creation and connect tooling to a document.
section: MeshShade manual
parent: overview
order: 6
revision: 6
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
