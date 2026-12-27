---
id: materials
title: Paint, simulate and render
description: Work with PBR layers and maps, physics caches and Vulkan rendering.
section: MeshShade manual
parent: overview
order: 5
revision: 8
---

# Paint, simulate and render

## PBR painting {#paint}

Use **Paint → 3D**, **Split** or **UV**. Edit color, roughness, metalness, normals and other supported channels on the same surface. Layers offer masks, opacity and blending. Use **Simulate spread** for diffusion and runoff on the UV islands, **Contact deposition** to project a brush path, and **Baked emitter contact** to use a cached rigid-body trajectory. Set **Material → Paint canvas** before painting and press Enter. Each slot starts at 512 px and accepts a square canvas up to 8192 px. Clear painted pixels before resizing. Try **Aster** for layered painting or **Enamel** for painted normals.

The **Material** tab imports Shaderixel presets and maps by a common filename prefix. **Bake mesh maps** uses Shaderixel's baker for occlusion, convexity, concavity and thickness. Keep the UVs in the 0–1 tile. Use the DirectX option when importing an ORM map with the corresponding normal orientation.

## Multiple materials on one object {#slots}

1. In **Model → Mesh tools → Face**, select faces. Hold Shift to extend the selection.
2. Open **Material**, select an existing slot or click **+ Add material**, then **Assign to selected faces**. A quad always uses one slot. **Assign to all faces** replaces every assignment.
3. Edit the color, roughness and metalness or load PBR maps for the selected slot. Each map keeps its own dimensions, including rectangular PNGs. Reused images share storage. The number of maps depends on device limits and available memory.
4. Save the project or export a GLB. Keep the referenced PNGs with the project. Removing a slot sends its faces to slot 0. Multi-material projects require a reader supporting project version 6.

The **+** menu also creates a **Hollow frame** with adjustable corners and a **Cable or rod** with adjustable sag. Set sag to zero for a straight rod.

## Shaderixel coatings and Unreal {#coatings}

1. Select the object and its slot in **Material**. **Load preset or SXL** accepts layer JSON and Patina-style SXL1 v2 coatings. A file named `Name_Patina.sxl` uses `T_Name_Patina.png`, `T_Name_Deposit.png` and `T_Name_Detail_N.png` from the same directory or a neighboring `Textures` directory. Both masks are linear. The detail normal uses DirectX conventions.
2. Adjust **Wear**, **Dust**, **Scuffs**, **Runoff** and the palette. **Tiling, detail and finish** controls scale, detail normal, finish and emission. The editor displays sRGB swatches. SDK and instance values are linear. Dragging uses a raster preview and commits one undo step.
3. **Manage slots and faces → Copy slot from scene** creates an independent variant that shares the images. Assign the new slot to the desired faces. **Save coating preset** writes reusable JSON. Keep the referenced PNGs with the project. Reimport the SXL to reload parameters and external PNGs. MeshShade evaluates the Patina coating model. Graph rewiring and internal pixel edits stay in Shaderixel.
4. **Export Unreal instances** writes a JSON manifest for visible objects. Each coating slot references an instance, a parent and three shared textures. Run `bin/resources/unreal_instances.py` inside Unreal Editor with Python and Editor Scripting Utilities enabled. Set `MESHSHADE_INSTANCES` to the manifest path before launching Unreal. An opaque **Default Lit** parent must already exist at **Unreal parent**. Import the PNGs into a `Textures` directory alongside `Materials` or set `MESHSHADE_TEXTURES` to their Unreal directory. Disable sRGB and use Normalmap compression for the normal.
5. The script creates or updates instances under `/Game/MeshShade/<manifest name>`. Give each scene a distinct manifest name. The log shows which slots to assign. Meshes stay untouched. Regular GLB and BLEND export flattens the finish to one PBR tile. Outside 0–1 UVs, noninteger tiling can repeat differently from the parent. The instance manifest excludes mesh paint layers.

## Edge wear and live links {#live}

**Auto edge wear** measures convex creases across UV seams and material boundaries. Increase **Wear** to expose the alloy. Increase **VertexWear** to limit the effect to edges. At 1, flat areas stay painted. At 0, wear follows the Patina texture alone. The editable mesh and sculpt mask stay intact. The preview creates an inner ring on affected faces when the geometry budget allows it. Rigged or very dense meshes use existing vertices, so a sparse face can receive a broader gradient.

For Unreal, export a static **FBX** through Blender with edge wear enabled. Set **Vertex Color Import Option** to **Replace**. The parent must read the red vertex channel through **VertexWear**. A legacy parent can still use a value of 0. GLB and BLEND bake the shared texture tile without this per-vertex effect.

1. Choose a slot in **Material** and use **Link SXL on save...** to select a Patina SXL. This loads its parameters immediately. A subsequent save in Shaderixel reloads its named parameters. A change to an external PNG refreshes the linked slot in MeshShade. An incomplete save keeps the last valid data. **Unlink Shaderixel** keeps the current settings.
2. With Unreal closed, copy the installed `Unreal/MeshShadeLive` folder into your project's `Plugins` folder. Enable MeshShade Live, Python Editor Script Plugin and Editor Scripting Utilities. Prepare the parent and textures as above. The editor plugin runs automatically.
3. Choose **Link Unreal...** in MeshShade and select `Saved/MeshShade/Live.json` in that Unreal project. Assign each generated `/Game/MeshShade/Live/MI_MeshShade_<object ID>_<slot>` once. The plugin saves changes to these dedicated assets after each committed edit. Use one linked scene per Unreal project to avoid reusing instance IDs. **Disconnect Unreal** stops publishing edits.

Links last for the current editing session. The direction is Shaderixel → MeshShade → Unreal. The editor reuses existing texture assets. Reimport externally edited images and geometry in Unreal as needed, or [update a character in place](doc:automation#unreal-update). For automation, use `live=true` with `material.shaderixel_import` or `scene.export_unreal_materials`. A headless client calls `scene.sync_links` to poll. Use `mesh.edge_mask` to inspect the mask.

## Physics {#physics}

Assign collision, rigid-body, cloth, soft-body or particle settings in **Physics**, then select **Bake simulation**. For a liquid or gas, add a **Fluid domain** and at least one source of the same type. Use the timeline to inspect the baked cache. **Rest pose** displays the source geometry, while **Apply current pose** commits the selected frame as an undoable edit. Fluid bakes support up to 60 frames at a resolution of 16–48. Other bakes support up to 240 frames.

## Vulkan render {#render}

Use **Path** for progressive previews. MeshShade uses GPU ray queries when Vulkan supports them, with a Vulkan BVH backend available on other supported devices. Configure lights under **Edit → Scene lighting**. **Render** exports a PNG from the current camera. The render settings offer up to 4096 × 4096 pixels and 64 samples, with GPU denoising for path tracing.

Meshes can exceed one million triangles per object. Rendering counts visible objects and array copies together. Capacity depends on Vulkan buffers, memory and 32-bit indexing. A project or worker request can occupy up to 1 GiB of JSON. Procedural operations also check memory before expanding geometry. For the native path tracer, inspect `triangles` and `path_capacity` in the `render.image` result.

## Parallax occlusion mapping {#parallax}

In **Material → Height / POM**, load a linear height PNG. Red encodes height, from black at the bottom to white at the surface. Importing a Shaderixel set recognizes `_Height.png`. You can also pass `maps.height` to `material.shaderixel_textures`. Each slot keeps its own map and settings.

Check **Enable parallax** and set **UV depth** and the minimum and maximum steps. Start at 0.02 with 8 to 32 steps and inspect the surface at an oblique angle. The view angle determines the step count within those bounds. POM offsets surface map UVs without changing the silhouette, geometric shadows or collisions. Provide UVs and visible surface detail such as a normal map or pattern.

In Python use `c.parallax(obj, .02, slot=1, height="Grille_Height.png", min_steps=8, max_steps=32)`. The `material.parallax` command accepts a depth of 0 to 0.25 UV units and 1 to 128 steps. Set depth to zero to disable the effect while keeping the map. `paint.export` includes the bound height map.

`material.shaderixel_import` reads a Shaderixel `.sxmat.json` or `.sxdecal.json` profile with its images, height and parallax. `decal.project` accepts `.sxdecal.json` too. The POM scale of Shaderixel and `depth` have the same value. The zero level differs: mid grey in Shaderixel, white at the surface in MeshShade.

`material.audit`, or `c.audit_materials()`, checks every slot without changing the scene: missing or unreadable images, relief that the profile describes and the slot lacks, textures without UVs. When possible an issue gives the call that repairs it in `fix`. `profiles` searches a folder for profiles by image content.

glTF has no parallax. MeshShade keeps the height map and its settings in `extras.MeshShade.relief` of the GLB and reads them back on import. FBX, OBJ, STL and PLY cannot carry them and the export says so.

## Cyveyl {#cyveyl}

On a build with Cyveyl and a GPU with Vulkan ray queries, select **Cyveyl** beside **Material** and **Path** in the 3D view. ReSTIR renders directly in the viewport. Raster rendering keeps navigation responsive during movement. With a steady camera the preview refines from one to eight accumulated frames with denoising and two bounces. The longest side is capped at 1536 pixels in this view. The status bar shows progress. Projects remember this setting, also available via `view.set` with `cyveyl_preview=true`.

Both Cyveyl modes evaluate POM and Shaderixel layer masks. SXL Patina coatings become PBR tiles at load time. Vertex wear placement can differ. Projected and mesh decals use alpha masking. Intermediate opacity uses a stable texture-space coverage pattern.

For PNG export, select **Render → Renderer → Cyveyl ReSTIR**. Start with 8 to 16 frames, 2 bounces and SVGF denoising. **Cyveyl offline** accumulates samples without denoising. Start with 32 samples and 4 bounces.

`tone="agx"` lifts dark tones and holds back bright ones. The default curve, `aces`, is the one of the `path` and `raster` modes.

For `render.image`, pass `mode="cyveyl_rt"` or `mode="cyveyl_pt"`, `samples` from 1 to 64 and `bounces` from 1 to 8. The first call loads resources. Keep the session open to reuse the GPU scene between camera changes. The worker exits after 30 seconds idle. Inspect `scene_reused`, `backend`, `decals`, `host_materials` and `timing_ms`.

## High to low projection {#bake-detail}

1. Align both objects in metres. Give the target material a unique unwrap inside the 0–1 tile. The detailed source may be hidden and needs no UVs. Disable arrays. Modifiers and object transforms are evaluated.
2. Select the low poly and its material slot. In **Material → Bake high to low**, choose the high poly and an empty directory. Set **Front** and **Back** in metres from the target surface. Rays start in front of the surface and travel back through it along the normal.
3. Choose DirectX for Unreal or uncheck it for OpenGL. **Apply normal, height and masks to low poly** binds all three maps to the selected slot. Keep the PNGs with the project. Hide the high poly to inspect the result.
4. Compare `misses` with `texels`. Missed rays keep low-poly information. Adjust distances and check the normals. No files are published if all rays miss.

The six 8-bit PNG maps are tangent normal, curvature (0.5 on a plane), ambient occlusion, relative height (0.5 at the low surface), thickness and `mesh_maps` (R occlusion, G convexity, B concavity, A thickness). Enable POM on the low poly to use the height map in the viewport. Projection keeps the low-poly silhouette and topology.

The first row of the images is the top, where `v` is 1. `channel="uv1"` bakes into the second UV set when the first one repeats. Those images are not bound to the material. `edge_radius` sets in metres how far convexity spreads from an edge: reduce it around screws and small fillets. `ao_distance` limits the reach of occlusion. The result gives the distances used. `material.shaderixel_bake` has the same settings.
