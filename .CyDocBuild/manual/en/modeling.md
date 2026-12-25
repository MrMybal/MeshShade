---
id: modeling
title: Model, sculpt and animate
description: Edit mesh components, build retopology and animate objects or rigs.
section: MeshShade manual
parent: overview
order: 3
revision: 4
---

# Model, sculpt and animate

## Mesh modeling {#mesh}

In **Model**, press **Tab** to switch between object and component modes, and **1**, **2** or **3** for vertices, edges or faces. Use **Shift** to extend selections and **B** for box selection. **G**, **R** and **S** select the transform gizmos. **Shift** enables snapping during the transform and **Escape** cancels it. **Shift+D** duplicates the object.

Use **Edge → Select loop**, **Select ring** or **Loop cut** on connected quad strips. Use **Bridge loops** or **Fill holes** for open boundaries. Stack mirror, subdivision, shell and array operations in **Tools → Modifiers**. Reorder stages with **Up** and **Down**, commit modified parameters with **Apply settings**, and use **Bake stack** to replace the base mesh with the evaluated result. The **Vent grille** example shows this workflow.

## Retopology and sculpture {#surface}

Open **Surface cage** in **Retopo**. In **Quad draw**, place four corners on the reference in contour order, reusing nearby points. **Grid patch** subdivides the corners into projected quads. **Move** slides points, **Weld on snap** merges nearby points, and controls under **Surface and relaxation** offset, relax or reproject the cage. **Finish cage** creates an editable mesh. Use QuadriFlow for automatic retopology on a compatible surface.

In **Sculpt**, drag a brush across the mesh. Hold **Shift** to smooth or **Alt** to invert a stroke. **Topology** manages levels and voxel remeshing. **Mask** protects regions, and **Mask controls** filters the mask or extracts it to a separate editable mesh with thickness. Compatible Windows Ink pen events supply pressure.

## Animation and exchange {#animation}

Open **Rotor test** or **Flex arm**. Pick a timeline frame and press **I** to insert a key. Press **Space** to play the range. Drag a key to change its time, or edit individual channels and Bézier handles in **Curves**. In **Armature**, create parented bones, bind the mesh, then paint a bone's weights. Pose individual bones or aim a chain with inverse kinematics.

Import BLEND, GLB, glTF, OBJ, STL, PLY and FBX through **File → Import**. Export BLEND, GLB, OBJ, STL or PLY. BLEND preserves editable quad faces and armature data. GLB exports triangulated geometry with supported joints, weights and sampled animation. Blender controller graphs and constraints are not reconstructed on import.

## Fit a character and accessories {#characters}

Work in a shared local rest space. Keep a copy of the neutral body. To change proportions, move vertices while keeping their order and the original faces. Run `mesh.verify_canonical` and review vertex correspondence, UV seams, flipped faces and symmetry.

Use `rig.refit_armature` to fit the skeleton to the new body. `mesh.rbf_fit_asset` interpolates the body deformation onto clothing or accessories. Set `transfer_skin=True` to transfer weights at the same time. For an accessory that already fits, use `rig.transfer_skin` directly. Check the joints in motion afterwards. A rig supports up to 512 bones. Binding uses four influences by default or eight with `max_influences=8`.

For an expression, extract the differences between the neutral and target shapes with `mesh.morph.extract_delta`. Call `mesh.morph.edit` to sculpt a single target, then call it without a name to return to the blend. [Python example for CyDNA](doc:automation#cydna)

To mix faces that share the same topology, paint a mask in **Sculpt** and keep it under **Zones** with **Store mask**. **Show** displays a zone in colour and **Copy zones from** reuses the zones of another face. Under **Face**, choose a donor for each zone, then set its **Shape**, **Size** and **Place**. **Random** draws a whole face as one undo step. **Freeze face** bakes the result into the neutral mesh. When the donors are still in the scene, it also blends their expressions into each zone. Otherwise the expressions of the neutral mesh are kept. [Python example for face zones](doc:automation#face-zones), [checks and lids](doc:automation#face-bake)

Photos of the character appear in a strip at the bottom of the view once they are linked to the model. Click one to look through its camera, then compare with **Overlay**, **Half**, **Blink** or **Outline**. Orbiting returns to the free view. [Python example for photos](doc:automation#photos)

A character that already exists in Unreal can receive its new shape and expressions without a new import. [Update a character in Unreal](doc:automation#unreal-update)
