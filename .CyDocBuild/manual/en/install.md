---
id: install
title: Install and update
description: Install MeshShade on Windows or Linux, update it and keep your projects.
section: MeshShade manual
parent: overview
order: 2
revision: 10
---

# Install and update

## Windows x64 {#windows}

Use the CyInstaller offline setup with a Vulkan 1.1-capable driver. The setup offers `%LOCALAPPDATA%\Programs\MeshShade` for the current user. Choose another empty folder if you prefer and have write access there.

Blender-dependent tools launch a separate Blender process. Install Blender separately and set `MESHSHADE_BLENDER` to its executable if discovery misses it. The Windows package includes the Python runtime and engineering libraries used for STEP and IFC.

## Linux x64 {#linux}

Use the `.run` for a user installation or install the downloaded `.deb` with `sudo apt install ./MeshShade-0.19.0-linux-x64.deb`. The build targets Ubuntu 24.04-compatible distributions with Vulkan 1.1, the X11 or Wayland runtime libraries and Python 3.12 for the bundled STEP and IFC libraries. Keep the format you installed when updating.

## Portable copies {#portable}

CyInstaller uses `*-portable-payload.zip` to update an existing copy. For a new copy, extract the whole `*-portable.zip` and launch **MeshShade.exe** on Windows or **MeshShade** on Linux from its root. Keep the package together when you move it. This copy keeps its settings in `UserData/config` and preserves `UserData/data`, `UserData/cache`, `UserData/logs` and `Projects`. Use `Projects` for documents that should travel with the copy. Each copy uses its own updater and settings.

## Update and recover {#update}

**Project compatibility** — MeshShade 0.19.0 opens formats 1 through 51. Version 0.18.0 opens formats 1 through 12. Keep a backup before saving a plan in a newer format. When moving `Name.meshshade`, include its `Name.assets` folder and `Name.walk` file if present.

To start a walkthrough for a project with a matching `.walk` file, run `MeshShade --open Name.meshshade --visit` from the application folder with the project path. Fine gap checks apply to the digital liner geometry. They do not certify pressure resistance.

If 0.17.0 could not open a project after a UV seam split a quad, open the original file in 0.19.0 and save a copy. Keep its matching `.assets` folder next to it, especially if the project contains binary geometry.

In a managed installation, choose **File → Check for updates…**. If a release is available, **Open CyInstaller** opens its notes and installation choices. Save open work when MeshShade asks to close. CyInstaller verifies the package, installs it and relaunches the editor. If an update repeatedly fails to start without confirmation, CyInstaller offers the previous version when available.

CyInstaller updates a managed installation in its registered folder. To change that folder, save your work, back up your preferences and projects, and close MeshShade. Uninstall through CyInstaller while keeping configuration and data, then run the offline setup and select the new empty folder. If a legacy installation occupies the intended folder, remove it with its own uninstaller and check that the destination is empty. If the folder contains other files, choose an empty destination.

GitHub mode connects to the public MeshShade repository over HTTPS and verifies downloaded files against their SHA-256 checksums.

Installed preferences and the MCP profile remain in `%LOCALAPPDATA%\MeshShade` on Windows or `$XDG_CONFIG_HOME/MeshShade` on Linux, with `~/.config/MeshShade` as the fallback. Projects remain wherever you saved them.

### Move from the signed Windows 0.10.1 installation {#migration}

Save your work and back up your projects and `%LOCALAPPDATA%\MeshShade`. Close MeshShade, uninstall 0.10.1 with CyInstaller's **Keep** option for configuration and data, then run the 0.19.0 offline setup. With the old installation's CLI, use `_cyinstall\cyinstall.exe uninstall --app mrmybal.meshshade` without `--clean`. The signed receipt rejects GitHub mode through an ordinary update. If you used the old unmanaged portable build, extract 0.19.0 to a new folder and copy your saved projects to `Projects` and your existing `editor.json` to `UserData/config` if you want to carry over its preferences.
