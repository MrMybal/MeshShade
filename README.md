<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/en/overview">Manual</a><br>
      <a href="https://github.com/MrMybal/MeshShade">Repository</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <img src=".CyDocBuild/assets/meshshade.png" alt="MeshShade" width="128">
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Application license</sub><br><a href="LICENSE"><strong>GPL-3.0-or-later</strong></a></p>
      <p><sub>Version</sub><br><a href="CHANGELOG.md"><strong>0.18.0</strong></a><br><strong>In development</strong></p>
      <p><a href="https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0"><strong>Release files</strong></a><br><sub>Windows x64 · Linux x64</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">MeshShade</h1>

[Optional AI reconstruction, from a reference image to a textured GLB (French guide)](Documentation/Reconstruction.fr.md)

[Organic editing, visual comparison, workflow graphs and Unreal preparation (French guide)](Documentation/Production.fr.md)

MeshShade is a native C++20 and Vulkan 3D editor for artists, technical designers and developers who want to work on the same model from the viewport, scripts or an MCP client.

MeshShade 0.18.0 reopens projects affected by UV seams, handles long sequences of Boolean cuts and keeps Shaderixel relief in GLB files. Run `material.audit` before export to find missing images or textures without UVs. [Release notes](VERSION.md)

![MeshShade retopology workspace with the projected cage and editing tools](.CyDocBuild/assets/workspace.png)

## Workspaces

- **Model, Sculpt and Retopo** edit mesh components, build modifier stacks, sculpt with masks and draw projected quad cages.
- **Animation** edits object and skeleton keys, Bézier curves, bone weights and inverse kinematics. BLEND and GLB exchange includes supported rigs and sampled animation.
- **CAD, Architecture and Geometry nodes** offer constrained profiles and exact STEP solids, IFC4 models and dimensioned SVG plans, and editable procedural graphs.
- **Paint, Physics and Render** offer layered PBR painting, Shaderixel map import and baking, cached simulation and Vulkan rendering with progressive path previews.
- **Automation** shares document operations across the C++ SDK, Python, CLI and MCP. Extensions can generate meshes or design assemblies. The design assistant supports Ollama and compatible local CyModelHub models. [Automation manual](Documentation/Documentation.html#/en/automation)

---

## Installation

Download the Windows x64 offline setup, the Linux x64 .run or .deb, or the complete `*-portable.zip`. Linux targets Ubuntu 24.04-compatible systems. Both platforms need a Vulkan 1.1-capable driver. [Release files](https://github.com/MrMybal/MeshShade/releases/tag/v0.18.0)

On Windows, the setup offers `%LOCALAPPDATA%\Programs\MeshShade` for the current user. You can choose another empty folder where you have write access. For portable use, extract the full archive and launch **MeshShade.exe** on Windows or **MeshShade** on Linux. Install Blender separately for Blender-backed tools.

**Updating from 0.17.0?** Save your work and choose **File → Check for updates… → Open CyInstaller**. For a Debian package, install the new `.deb` over the existing package.

CyInstaller checks each download against its SHA-256 checksum over HTTPS. Existing signed Windows 0.10.1 installations require uninstalling while keeping configuration and data, followed by the 0.18.0 offline setup. [Installation and migration manual](Documentation/Documentation.html#/en/install)

## Build from source

<details>
<summary>CMake and dependencies</summary>

Use CMake 3.24+, a C++20 compiler, Ninja, a Vulkan driver and `slangc`. HTTP automation and Ollama use libcurl. On Windows, start in the Visual Studio x64 developer prompt. Linux needs the dependencies for its GLFW window system. The macOS Vulkan path uses MoltenVK.

```sh
python -m pip install --target build/engineering-packages -r requirements-engineering.txt
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DMESHSHADE_PYTHON_PACKAGES=build/engineering-packages
cmake --build build
cmake --install build --prefix build/stage
```

For the optional Cyveyl viewport and PNG rendering, configure the desktop build with `-DMESHSHADE_CYVEYL_SOURCE_DIR=<Cyveyl-2.4-source>` and point `CMAKE_PREFIX_PATH` at the installed CMake packages for Cyprisme, CySkalyr and CySokl. The build compiles the shaders and installs a separate `meshshade-cyveyl` worker. See [rendering and high-to-low baking](.CyDocBuild/manual/en/materials.md) and the [vent example](examples/build_high_to_low.py).

Use `CURL_ROOT` if CMake needs help finding libcurl. `MESHSHADE_PYTHON_RUNTIME` selects an embeddable Python matching the installed wheel ABI. Otherwise use `MESHSHADE_PYTHON` or Python on PATH. Set `MESHSHADE_BLENDER` if Blender is outside its standard install locations. Use `MESHSHADE_APP_LOCAL_CRT=ON` to stage the MSVC runtime with a portable release.

CMake uses pinned dependency revisions and supports explicit local sources via `FETCHCONTENT_SOURCE_DIR_*`. CyMCPSDK 0.7.5 uses commit `35d2d4fd85982d3d0ba278594e85fa37f325b4f2`.

Use CyInstaller 0.1.1 and verify its download checksums before running the native packaging tools.

```powershell
./scripts/package-cyinstaller.ps1 -AppDir ./build/stage -OutDir ./out/win-x64 -CyInstall ./tools/cyinstall.exe
```

```sh
python3 scripts/package-cyinstaller.py build --app-dir build/stage --out out/linux-x64 --engine ./tools/cyinstall
python3 scripts/package-cyinstaller.py merge out/win-x64 out/linux-x64 --out out/v0.18.0 --engine ./tools/cyinstall
```

</details>

---

## License

MeshShade is licensed under [GPL-3.0-or-later](LICENSE). The Windows package includes the applicable library notices under `share/MeshShade/licenses` and the original Python package metadata.

| Component | License | Use |
| --- | --- | --- |
| Cyveyl, Cyprisme, CySkalyr, CySokl | MIT | Vulkan rendering and mesh processing |
| [CyUI](https://github.com/MrMybal/CyUI) and [CyMCPSDK](https://github.com/MrMybal/CyMCPSDK) | See each repository’s license and the bundled notices | Interface, local automation and Ollama support |
| [Shaderixel](third_party/shaderixel/NOTICE.md) | GPL-3.0-or-later | PBR presets and reused mesh baker |
| Dear ImGui, GLM and nlohmann/json | MIT | Interface, geometry math and JSON |
| GLFW and Vulkan Volk | zlib and MIT, respectively | Windowing and Vulkan loading |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Per-file notices in the package | Vulkan API declarations |
| stb, cpp-httplib, PicoSHA2 and libcurl | See the bundled notices | Image I/O, transport and hashes |
| [xatlas](https://github.com/jpcy/xatlas) | MIT | UV unwrapping |
| Open CASCADE, IfcOpenShell and Python dependencies | See the packaged license files and wheel metadata | CAD, building exchange and sketch solving |
| Blender | GPL, see Blender’s license | Separate optional process |
| [CyInstaller](https://github.com/MrMybal/CyInstaller) and [CyDoc](https://github.com/MrMybal/CyDoc) | MIT | Windows setup and offline manual |

## References

- [User manual](Documentation/Documentation.html#/en/overview)
- [Version notes](VERSION.md) · [Changelog](CHANGELOG.md) · [Issues](https://github.com/MrMybal/MeshShade/issues)
- [Local release packaging](scripts/package-cyinstaller.ps1)
