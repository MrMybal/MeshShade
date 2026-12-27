# MeshShade 0.18.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Reopen projects that failed to load after a UV seam split a quad. Sculpted vertices, shading and bundled textures survive saving to another folder.
- Chain cuts with `mesh.boolean` even when faces nearly coincide. Use `mesh.bevel` with `clamp=false` to reject a radius that would need to shrink.
- Run `material.audit` or `c.audit_materials()` to check texture paths, UVs and relief. GLB keeps the height map and parallax settings in `extras.MeshShade.relief` for reimport into MeshShade.
- Keep UV and color layer names across BLEND and FBX exchange. For FBX vertex colors encoded as sRGB, pass `vertex_colors="srgb"` to `scene.import_file`.
- Check the installed version with `meshshade-cli --version`. Use `describe` to look up parameter units and defaults.

**Project compatibility** — MeshShade 0.18.0 opens formats 1 through 12. Projects with named zones, photos or binary arrays use format 12, which 0.16.0 cannot open. Keep a backup before saving. When the arrays reach 16 MiB, `scene.save` writes a binary file by default. Move the matching `Name.assets` folder with `Name.meshshade`.

**Updating from 0.17.0?** Save your work and choose **File → Check for updates… → Open CyInstaller**. For a Debian package, install the new `.deb` over the existing package.

[CLI, SDK and MCP](.CyDocBuild/manual/en/automation.md) · [Materials](.CyDocBuild/manual/en/materials.md)

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.18.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
