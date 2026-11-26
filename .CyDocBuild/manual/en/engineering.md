---
id: engineering
title: CAD, architecture and nodes
description: Build exact solids, model a building and generate geometry from graphs.
section: MeshShade manual
parent: overview
order: 4
revision: 1
---

# CAD, architecture and nodes

## CAD solids {#cad}

In **CAD**, open **Sketch editor** to define a profile, construction points and circular holes. Shift-click points in constraint order, then use **Solve preview** to see the solution and its remaining degrees of freedom. Choose **Use profile**, then **Create solid** or **Update solid**. Use STEP to exchange the exact Open CASCADE B-rep. **Constrained plate** is an editable example.

The SDK command `cad.sketch_solve` returns solved coordinates, residual and degrees of freedom. Use the same sketch with `cad.set` and a `sketch_extrude` recipe to create the solid. Enable `require_fully_constrained` to require zero remaining degrees of freedom.

## Architecture {#architecture}

Open **Workshop** to edit walls, slabs, beams or columns on named storeys. **Room shell** creates a floor and four walls. Select an X- or Y-oriented wall and add a rectangular door or window opening. Use IFC4 to exchange the building and openings. **File → Export → Dimensioned plan** writes a dimensioned SVG. Editable parameters on reimport use MeshShade's authoring properties.

## Geometry nodes {#nodes}

Build graphs from primitives, transforms, arrays, surface scattering, deformation, mirror, weld and subdivision. Select a node to edit its parameters in the inspector. **Fit nodes** frames the graph and **Arrange nodes** reorganizes its editors. Parameters, links and layout are saved in the document. Use **Bake to mesh** to sculpt or animate an evaluated solid or graph result. `graph.describe` lists operators and `graph.evaluate` inspects geometry at a node.
