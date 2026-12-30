# MeshShade 0.19.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.19.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Edit floor outlines, add levels and place elevator shafts. Floor openings and landings follow the plan.
- Walk through the project at eye level. Check collisions and routes to destinations across floors after each edit.
- Edit hull vertices, edges and faces. Use the F8 panel to find gaps and protect intentional openings before sealing a seam.
- Automate checks with the `plan.*` and `walk.*` commands in the `cad` MCP profile.

**Project compatibility** — MeshShade 0.19.0 opens formats 1 through 51. Version 0.18.0 opens formats 1 through 12. Keep a backup before saving a plan in a newer format. When moving `Name.meshshade`, include its `Name.assets` folder and `Name.walk` file if present.

**Updating from 0.18.0?** Save your work and choose **File → Check for updates… → Open CyInstaller**. For a Debian package, install the new `.deb` over the existing package.

[CLI, SDK and MCP](.CyDocBuild/manual/en/automation.md) · [Materials](.CyDocBuild/manual/en/materials.md)

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.19.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
