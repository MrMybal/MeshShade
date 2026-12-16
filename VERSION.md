# MeshShade 0.15.0

[Français](VERSION.fr.md) · [README](README.md) · [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.15.0)

MeshShade is in development. This release includes the desktop editor, CLI and Python SDK for Windows and Linux x64.

- Install geometry, segmentation, Qwen3-VL 8B and LocalMesh with TRELLIS.2 separately in **File → AI Reconstruction**. Components download on demand. MeshStudio is not required.
- Protect openings, measure thickness, sculpt a copy and generate variations. Compare silhouettes from seven matching views before reprojecting textures and inspecting texels that need attention.
- Build a production graph, reuse verified results and schedule supported stages locally or on a configured SSH host.
- Prepare LODs, lightmap UVs and collision volumes for review in Unreal. Exchange the GLB and review mask with Shaderixel as a separate application.

Image-guided fitting is experimental and preserves existing mesh connectivity. Qwen provides visual suggestions. Installers exclude model weights and optional AI runtimes.

[Reconstruction](Documentation/Reconstruction.fr.md) · [Quality checks](Documentation/Qualite.fr.md) · [Production](Documentation/Production.fr.md) (French guides)

Linux targets Ubuntu 24.04-compatible systems. Some mesh, rig and simulation tools require a separate Blender installation.

Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.15.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

[Changelog](CHANGELOG.md) · [Issue tracker](https://github.com/MrMybal/MeshShade/issues)
