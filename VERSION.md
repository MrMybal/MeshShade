# MeshShade 0.13.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.13.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Cyveyl 2.4 adds a progressive ReSTIR viewport with projected decals, mesh decals and Shaderixel materials, plus offline rendering. Cyveyl requires Vulkan ray queries on a compatible GPU.
- Meshes can exceed one million triangles per object. Capacity depends on memory, Vulkan buffers and 32-bit indices.
- High-to-low baking produces six maps including tangent normals, curvature, ambient occlusion and height. Adjust parallax occlusion mapping per material slot.
- Native bevels round convex edges of closed solids by selection or angle, including three-way corners and regular hollow frames. Imported meshes and profiles support custom shading normals.
- Typed module sockets align parts by polarity, orientation and gap. The Python SDK and MCP expose the new modelling, baking and assembly tools.
- CyUI 1.3.0 and local CyModelHub catalogue support in the design assistant. Compatible shared GGUF models use llama.cpp.
- CyInstaller 0.1.0 offline setup (.exe), Linux packages (.run and .deb) and complete managed portable archives.
- Portable settings and projects stay with each copy. CyInstaller relaunches MeshShade and the editor reopens the saved project.

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.13.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
