# MeshShade 0.17.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.17.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Paint a mask in **Sculpt**, save it as a named zone and blend the shape, size and position of a donor feature independently. Use `mesh.face.bake` to adapt the expressions to the new face.
- Calibrate photos from landmarks, measure contour gaps in millimetres and preview a local adjustment with `mesh.photo.fit_shape`. Locked zones stay in place.
- Check blinks, eyelids and lips with `mesh.face.check`. Preview the result on the CPU with `mesh.preview_image`.
- Update an existing Unreal skeletal mesh with `mesh.export_unreal_update`. The **MeshShade Update** plugin ships as C++ source and requires compilation for your Unreal version. Skin weights, materials and hair stay in Unreal.
- The full MCP catalogue now offers 270 tools, up from 245. The Python SDK covers all 25 additions.

**Project compatibility** — MeshShade 0.17.0 opens formats 1 through 12. Projects with named zones, photos or binary arrays use format 12, which 0.16.0 cannot open. Keep a backup before saving. When the arrays reach 16 MiB, `scene.save` writes a binary file by default. Move the matching `Name.assets` folder with `Name.meshshade`.

[CLI, SDK and MCP](.CyDocBuild/manual/en/automation.md) · [Characters](.CyDocBuild/manual/en/modeling.md)

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.17.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
