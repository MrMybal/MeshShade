# MeshShade 0.12.1

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.12.1)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Ray tracing supports multi-million-triangle scenes with up to one million triangles per object, subject to Vulkan limits and available memory.
- Assign multiple materials to an object by face selection. Imported textures keep their resolution in a dynamic atlas.
- PBR shading uses GGX reflections. MeshShade generates curvature masks and tracks saved Shaderixel Patina files. The MeshShade Live plugin synchronizes material instances in Unreal.
- Use the Python SDK for profile extrusion, sweeps, tubes, lofts and face selection by criteria.
- Export projected and mesh decals to GLB and Unreal. Run the supplied script in Unreal to import decals.
- CyUI 1.3.0 and local CyModelHub catalogue support in the design assistant. Compatible shared GGUF models use llama.cpp.
- CyInstaller 0.1.0 offline setup (.exe), Linux packages (.run and .deb) and complete managed portable archives.
- Portable settings and projects stay with each copy. CyInstaller relaunches MeshShade and the editor reopens the saved project.

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.12.1 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
