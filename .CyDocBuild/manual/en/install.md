---
id: install
title: Install and update
description: Install MeshShade on Windows, update it and keep your projects.
section: MeshShade manual
parent: overview
order: 2
revision: 1
---

# Install and update

## Windows x64 {#windows}

Use the CyInstaller offline setup with a Vulkan 1.1-capable driver. The setup installs for the current user, normally in `%LOCALAPPDATA%\Programs\MeshShade`. Choose an empty folder for the initial installation. For a portable build, extract the complete archive and open **MeshShade.exe** at its root. Keep `bin/resources` and the examples beside the program.

Blender-dependent tools launch a separate Blender process. Install Blender separately and set `MESHSHADE_BLENDER` to its executable if discovery misses it. The Windows package includes the Python runtime and engineering libraries used for STEP and IFC.

## Update and recover {#update}

In a managed installation, choose **File → Check for updates…**. If a release is available, **Open CyInstaller** opens its notes and installation choices. Save open work when MeshShade asks to close. CyInstaller verifies the package, installs it and relaunches the editor. If an update repeatedly fails to start without confirmation, CyInstaller offers the previous version when available.

Preferences, recent files and the MCP profile are stored in `%LOCALAPPDATA%\MeshShade`. Projects stay in the locations you chose when saving them. Run the setup again to repair an installation whose updater files are missing. Linux and macOS do not have tested setup packages for this version.
