---
id: overview
title: Get started
description: Open MeshShade, navigate a scene and discover the workspaces.
section: MeshShade manual
order: 1
revision: 2
---

# Get started

MeshShade is a Vulkan 3D editor for mesh modeling, sculpting, animation, procedural geometry, CAD and architecture. The editor, SDK, CLI and MCP share the same operations and document format.

## Open a project {#open-project}

Launch **MeshShade.exe** at the root of the Windows package. On the start screen, choose **New project**, **Open project**, a recent file or a demo. Drop a supported 3D file onto the window to import it. Save a new document as `.meshshade` to keep source meshes, modifiers, sculpt levels, keyframes, paint layers and engineering metadata editable.

```image
{"id":"workspace","src":"assets/workspace.png","alt":"MeshShade retopology workspace with a projected cage, the scene and the tool panels","controls":"minimal"}
```

## Navigation {#navigation}

Right-drag to orbit, middle-drag to pan and scroll to zoom. Press **F** to frame the selection. Use the workspace tabs to switch tools, the scene panel to select objects and the inspector to change their properties. Press **Ctrl+Shift+F** to search commands.

- [Installation and updates](doc:install)
- [Modeling and animation](doc:modeling)
- [CAD, architecture and nodes](doc:engineering)
- [Paint, simulation and rendering](doc:materials)
- [CLI, SDK and MCP](doc:automation)

## Reconstruction and sculpting {#reconstruction}

Open **File → AI Reconstruction**. In **Components**, inspect memory and download only the components you need. Optional models and AI runtimes stay in user storage. Open a static GLB in **Exchange**, protect an opening in **Regions**, sculpt a copy in **Organic** and compare silhouettes or reproject textures in **Production**. Qwen's comments are advisory.

In **Workflow**, load a JSON graph and check its links before running it. Resuming replays scene edits and reuses verified file outputs. Remote computation requires a configured, trusted SSH host. The Documentation folder in the installation includes detailed guides in French.
