---
id: materials
title: Paint, simulate and render
description: Work with PBR layers and maps, physics caches and Vulkan rendering.
section: MeshShade manual
parent: overview
order: 5
revision: 1
---

# Paint, simulate and render

## PBR painting {#paint}

Use **Paint → 3D**, **Split** or **UV**. Edit color, roughness, metalness, normals and other supported channels on the same surface. Layers offer masks, opacity and blending. Use **Simulate spread** for diffusion and runoff on the UV islands, **Contact deposition** to project a brush path, and **Baked emitter contact** to use a cached rigid-body trajectory. Painting uses 512 × 512 textures per material. Try **Aster** for layered painting or **Enamel** for painted normals.

The **Material** tab imports Shaderixel presets and maps by a common filename prefix. **Bake mesh maps** uses Shaderixel's baker for occlusion, convexity, concavity and thickness. Keep the UVs in the 0–1 tile. Use the DirectX option when importing an ORM map with the corresponding normal orientation.

## Physics {#physics}

Assign collision, rigid-body, cloth, soft-body or particle settings in **Physics**, then select **Bake simulation**. For a liquid or gas, add a **Fluid domain** and at least one source of the same type. Use the timeline to inspect the baked cache. **Rest pose** displays the source geometry, while **Apply current pose** commits the selected frame as an undoable edit. Fluid bakes support up to 60 frames at a resolution of 16–48. Other bakes support up to 240 frames.

## Vulkan render {#render}

Use **Path** for progressive previews. MeshShade uses GPU ray queries when Vulkan supports them, with a Vulkan BVH backend available on other supported devices. Configure lights under **Edit → Scene lighting**. **Render** exports a PNG from the current camera. The render settings offer up to 4096 × 4096 pixels and 64 samples, with GPU denoising for path tracing.
