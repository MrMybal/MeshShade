# Shaderixel mesh baker

The files in this directory come from Shaderixel by MrMybal, revision `391b0c71ddea4bc6aabaabddefe9b11fbdd43be5`, under the GNU General Public License version 3. MeshShade removes the unused GPU header from `Mesh.h` and includes `<memory>` directly in `MeshBake.h` so the baker can build independently of Shaderixel's windowing and rendering backends.

MeshShade also adds an opt-in strict UV check to the projection baker in `MeshBake.h` and `MeshBake.cpp` to flag collapsed UV triangles and overlapping texel interiors.

The noise and mask formulas in `shaders/shaderixel_masks.slang` are adapted from Shaderixel's `shaders/mesh_generator.slang` at the same revision.

The paint brush material values in `src/paint.cpp` come from Shaderixel's `src/ui/MaterialLayers.cpp` at the same revision.
