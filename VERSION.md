# MeshShade 0.16.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.16.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Check gaps and penetrations with `scene.check_contacts`. Frame a defect in a multi-view sheet and preview how fasteners will move after editing their support.
- Transfer skin weights, refit a rig or fit an accessory with radial basis functions. Check topology before exporting morph targets to JSON or `.cydnapack`.
- Group operations into a single undo step with `scene.batch`. Limit the advertised MCP tools with `--tools` or `--mcp-tools`.
- Measure texture stretch per material and use up to four UV channels. Unreal packages carry height maps and parallax settings.
- Recover a project after an unexpected shutdown and keep sharp edges connected while smoothing or sculpting.

**Project compatibility** — Keep a copy before saving if you need to return to 0.15.0. Morph targets, rigs with more than 128 bones and eight-influence skinning require at least format 10. Groups, supports, extra UV channels and some primitives with custom tessellation or seams use format 11. Version 0.15.0 reads up to format 9.

[Assemblies and scripts](.CyDocBuild/manual/en/automation.md) · [Characters](.CyDocBuild/manual/en/modeling.md)

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.16.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
