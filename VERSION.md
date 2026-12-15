# MeshShade 0.14.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.14.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Linked instances share source geometry and sockets while retaining their own transforms and materials. Check assembly connections and preview source changes from the SDK.
- Automatic LOD generation protects open edges, UV seams and material boundaries. The Vulkan raster viewport selects levels by distance and batches compatible instances. Ray rendering keeps full detail.
- Voxel reconstruction creates a new mesh. Union, difference and intersection accuracy depends on voxel resolution.
- Inspect topology and UV overlaps, preview winding repairs and transfer attributes. High-to-low baking can now transfer materials and highlight missed areas.
- glTF and GLB exchange preserves PBR textures, secondary UVs and vertex colors. The Unreal exporter assembles an ISM or HISM Blueprint with LODs, materials and UCX collisions. The SDK can sync base color, roughness and metallic with a dedicated Shaderixel Paint 3D fill layer.

Keep an earlier project copy before saving linked instances in format 9. In Unreal Editor, run the supplied import script with Python and Editor Scripting Utilities enabled. Paint layers, coatings and POM require separate preparation.

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.14.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
