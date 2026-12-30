// SPDX-License-Identifier: GPL-3.0-or-later
// Descriptions of tool parameters. A tool can document a parameter in its own schema, which wins over this table.
#include "parameter_docs.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <string>

namespace meshshade {
namespace {
struct Doc { const char* tool; const char* name; const char* text; };

// An empty tool applies everywhere. A name ending with a star is a prefix. The most precise entry wins.
constexpr Doc docs[] = {
    {"", "id", "Object to work on, as returned by the tool that made it or by scene.inspect."},
    {"", "ids", "Objects to include. Default every visible object."},
    {"", "name", "Name of the object, material or element."},
    {"", "path", "File to read or write. Absolute paths avoid any doubt."},
    {"", "slot", "Zero-based material slot. Default 0."},
    {"", "workspace", "Folder that receives the results. Each run gets its own subfolder."},
    {"", "directory", "Folder of the files."},
    {"", "expected_document_stamp", "Refuse the edit if the document changed since this stamp was read."},
    {"", "expected_content_revision", "Refuse the edit if the scene changed since this revision was read."},
    {"", "position", "Position in world metres, Z up."},
    {"", "rotation", "XYZ rotation in degrees."},
    {"", "scale", "Scale along local X, Y and Z."},
    {"", "dimensions", "Size along X, Y and Z in metres."},
    {"", "offset", "Translation in metres."},
    {"", "origin", "Start of the ray, in local metres."},
    {"", "direction", "Direction vector. Its length does not matter."},
    {"", "center", "Centre in local metres."},
    {"", "radius", "Radius in metres."},
    {"", "width", "Width in metres."},
    {"", "height", "Height in metres."},
    {"", "length", "Length in metres."},
    {"", "thickness", "Thickness in metres."},
    {"", "depth", "Depth in metres."},
    {"", "tolerance", "Tolerance in metres."},
    {"", "apply", "False returns a preview and leaves the scene unchanged. True commits the edit. Default false."},
    {"", "target", "Object that receives the operation."},
    {"", "source", "Object that provides the data."},
    {"", "reference", "Reference image or file to compare with."},
    {"", "resolution", "Side of the square images, in pixels."},
    {"", "seed", "Random seed. The same seed gives the same result."},
    {"", "input", "Source file."},
    {"", "output", "Destination file."},
    {"", "frame", "Frame number, from 1."},
    {"", "to", "Destination frame."},
    {"", "animation_frame", "Animation frame to show, from 1."},
    {"", "visible", "True shows it, false hides it."},
    {"", "include_hidden", "Also include hidden objects. Default false."},
    {"", "limit", "Longest list returned. The counts always cover everything."},
    {"", "evaluated", "Read the result of modifiers and morphs instead of the base mesh."},
    {"", "color", "Linear RGB from 0 to 1."},
    {"", "opacity", "Opacity from 0 to 1."},
    {"", "metallic", "Metalness from 0 to 1."},
    {"", "roughness", "Roughness from 0 to 1."},
    {"", "profile", "Texture contract: full (color, ORM, normal, AO), metal_rough, qanga (4096 px color and ORM) or color. Default full."},
    {"", "channels", "Channels to include."},
    {"", "channel", "Channel to use."},
    {"", "maps", "Image files by channel."},
    {"", "textures", "Image files by channel."},
    {"", "mode", "Method to use."},
    {"", "strength", "Strength of the effect. Zero does nothing."},
    {"", "iterations", "Number of passes. More passes give a stronger or more precise result."},
    {"", "replace", "Overwrite the existing result. Default false."},
    {"", "attach", "Bind the baked images to the material. Default false."},
    {"", "rays", "Rays per texel for occlusion and thickness. More rays reduce noise and take longer."},
    {"", "names", "Names to include. Default all."},
    {"", "category", "Kind of morph target."},
    {"", "mirror_axis", "Local axis across the mirror plane. Default X."},
    {"", "plane", "Position of the mirror plane on its axis, in local metres. Default 0."},
    {"", "caps", "Close both ends. Default true."},
    {"", "smooth", "Smooth shading."},
    {"", "smooth_angle", "Edges above this angle in degrees stay hard. 180 smooths everything."},
    {"", "twist", "Rotation from the first to the last section, in degrees."},
    {"", "segments", "Number of segments. More segments give a rounder shape and more triangles."},
    {"", "sides", "Number of sides of the section."},
    {"", "up", "Direction that the top of the section follows."},
    {"", "angle", "Angle in degrees."},
    {"", "enabled", "False bypasses it without losing its settings."},
    {"", "weight", "Weight. 1 is the full effect."},
    {"", "expected_uv", "Coordinates that the vertex should have. The edit is refused if they changed."},
    {"", "linked", "True shares the geometry with the source: an edit shows in every copy. Default false."},
    {"", "document", "Document identifier."},
    {"", "faces", "Zero-based polygon indices of the base mesh."},
    {"", "vertices", "Zero-based vertex indices of the base mesh."},
    {"", "edges", "Edges as pairs of zero-based vertex indices of the base mesh."},
    {"", "where", "Filter on position, normal, area or slot. Several conditions must all hold."},

    // Local edits
    {"", "min", "Low corner of the region, in local metres."},
    {"", "max", "High corner of the region, in local metres."},
    {"", "zone", "Named zone of the mesh, instead of the min and max box."},
    {"", "falloff", "Distance over which the effect fades outside the region, in metres."},
    {"", "clearance", "Local box that must stay empty, with min and max in metres. The edit is refused if a surface enters it."},
    {"", "allow_contact", "Pairs of zone names that may touch or cross."},
    {"", "contact_tolerance_mm", "Accept new crossings up to this depth and report them. Default 0, so any new crossing refuses the edit."},
    {"", "reduce_on_collision", "Shorten the displacement until no new crossing remains, instead of refusing it."},
    {"", "max_move_cm", "Largest displacement of a vertex, in centimetres."},
    {"", "amount_cm", "Strength of the displacement, in centimetres. Default 2."},
    {"", "detail", "Share of the fine relief that is kept, from 0 to 1. Default 0.8."},
    {"", "wavelength", "Size of the shapes that the edit makes, in metres. Default 0.3."},
    {"", "chips", "Depth of the chips of erode, relative to the wear. 0 gives an even wear. Default 0.5."},
    {"", "plane_m", "Position of the plane of flatten along direction, in local metres. Default 0."},
    {"", "search_m", "Longest distance at which patch looks for the guide, in metres. Default three times max_move_cm."},
    {"", "guide", "MSF1 surface file that patch follows. Written by mesh.surface.save or ai.mesh.patch."},
    {"", "fit_guide", "Align the guide to the region before the edit. Default true."},
    {"", "target_cm", "Wanted thickness in centimetres."},

    // Scheduling of AI jobs
    {"", "gpu", "Index of the GPU to use. Default the one with the most free memory."},
    {"", "reserve_mb", "Video memory kept free for other programs, in MiB."},
    {"", "remote", "Run on the configured SSH worker. Default false."},
    {"", "schedule", "Memory budget of the job: allow_reduce, cache_mb, peers, policy and reserve_ram_mb."},
    {"", "prompt", "Extra question or instruction for the model."},
    {"", "component", "Component of the private AI store."},
    {"", "size_m", "Largest dimension of the result, in metres."},
    {"", "crop", "Region of the image as left, top, right and bottom, from 0 to 1."},
    {"", "comparison_sheet", "The image is a sheet written by mesh.compare_views. Default false."},
    {"ai.components.install", "confirm", "True accepts the download and the installation."},
    {"ai.modelhub.list", "query", "Text to find in the model names."},
    {"ai.modelhub.resolve", "id", "Model identifier returned by ai.modelhub.list."},
    {"ai.suggest_design", "modelhub_id", "Model from ai.modelhub.list. Default the running Ollama model."},
    {"ai.suggest_design", "prompt", "Assembly to propose, in plain words."},
    {"ai.reference.segment", "method", "alpha uses the transparency of the image, u2net finds the subject."},
    {"ai.mesh.finish", "input", "Mesh with its original UVs."},
    {"ai.mesh.finish", "texture", "GLB textured by TRELLIS."},
    {"ai.mesh.finish", "normal", "Tangent-space normal PNG."},
    {"ai.mesh.finish", "ao", "Ambient occlusion PNG."},
    {"ai.mesh.finish", "directx_normal", "The green channel of the normal map points down. Default false."},
    {"ai.mesh.retopology", "faces", "Wanted number of triangles."},
    {"ai.mesh.retopology", "focus", "Box, with min and max, that keeps more triangles. weight says how much."},
    {"ai.mesh.texture", "atlas", "Side of the texture in pixels."},
    {"ai.mesh.texture", "resolution", "Voxel resolution of the model."},
    {"ai.mesh.generate", "resolution", "Voxel resolution of the model."},
    {"ai.mesh.patch", "resolution", "Voxel resolution of the model."},
    {"ai.scheduler.inspect", "resolution", "Voxel resolution that the job would use."},
    {"ai.mesh.patch", "input", "Reference image, or a dual.npz file with resume."},
    {"ai.mesh.patch", "resume", "Read input as an existing dual.npz instead of generating it. Default false."},
    {"ai.workflow.run", "steps", "Tools to run in order, each with op and args."},
    {"ai.job.status", "workspace", "Folder given to the job."},
    {"ai.quality.review", "minimum_cm", "Thickness below which a wall is reported, in centimetres."},

    // Thickness grid
    {"", "columns", "Number of samples across the grid."},
    {"", "rows", "Number of samples along the grid."},
    {"", "across", "Direction of the columns of the grid."},
    {"", "spacing_cm", "Distance between two samples, in centimetres."},
    {"", "minimum_cm", "Thickness below which a sample is reported, in centimetres."},

    // Animation, rig and physics
    {"", "first", "First frame of the range."},
    {"", "last", "Last frame of the range."},
    {"", "fps", "Frames per second."},
    {"", "interpolation", "Curve to the next key."},
    {"", "ease", "Control points of the bezier interpolation, as x1, y1, x2 and y2."},
    {"animation.key_*", "position", "Position at this key, in metres."},
    {"", "bone", "Bone identifier returned by rig.bone_add or rig.frame."},
    {"rig.*", "position", "Translation from the rest pose, in metres."},
    {"rig.*", "rotation", "XYZ rotation from the rest pose, in degrees."},
    {"rig.*", "parent", "Parent bone. 0 makes a root bone."},
    {"", "head", "Start of the bone, in local rest metres."},
    {"", "tail", "End of the bone, in local rest metres."},
    {"", "roll", "Rotation of the bone around its own axis, in degrees."},
    {"", "max_influences", "Bones per vertex, 4 or 8."},
    {"rig.bind", "falloff", "How fast the influence of a bone decreases with distance. Higher values give tighter areas. Default 3."},
    {"rig.frame", "mesh", "Also return the deformed mesh. Default false."},
    {"rig.solve_ik", "target", "Point to reach, in local metres."},
    {"rig.solve_ik", "links", "Number of bones that bend, from the tip. Default 2."},
    {"rig.solve_ik", "tolerance", "Distance to the target at which the solver stops, in metres. Default 0.001."},
    {"rig.solve_ik", "iterations", "Largest number of passes. Default 48."},
    {"rig.weights_read", "offset", "First vertex to read. Default 0."},
    {"rig.weights_read", "limit", "Number of vertices to read. Default 1024."},
    {"rig.weights_set", "vertices", "List of vertex indices, each with its weights as bone and value pairs."},
    {"rig.weight_stroke", "strength", "Influence added at the centre of the brush. Negative removes it."},
    {"", "dabs", "Brush positions along the stroke, each with its centre and a pressure from 0 to 1."},
    {"physics.bake", "frames", "Number of frames to simulate. Default 96."},
    {"physics.bake", "substeps", "Solver steps per frame. More steps are more stable. Default 6."},
    {"physics.bake", "iterations", "Constraint passes per step. Default 24."},
    {"physics.bake", "gravity", "Gravity in metres per second squared."},
    {"physics.bake", "wind", "Wind in metres per second."},
    {"physics.bake", "fps", "Frames per second. Default 24."},
    {"physics.configure", "body", "Role of the object and its physical settings."},
    {"physics.frame", "mesh", "Also return the deformed mesh of the object. Default false."},
    {"physics.*", "frame", "Frame of the simulation cache, from 1."},

    // Body fitting
    {"", "base_body", "Body that the asset fits now."},
    {"", "target_body", "Body that the asset should fit. Same vertex order as base_body."},
    {"", "controls", "Number of control points taken on the body. Default 96."},
    {"", "regularization", "Smoothing of the fit. Raise it when the result is wavy. Default 1e-7."},
    {"mesh.rbf_fit_asset", "radius", "Reach of each control point, in metres. 0 chooses it from the body."},
    {"rig.refit_armature", "radius", "Reach of each control point, in metres. 0 chooses it from the body."},
    {"mesh.rbf_fit_asset", "push_outside_margin", "Smallest gap to keep between the asset and the body, in metres. 0 leaves crossings."},
    {"mesh.rbf_fit_asset", "transfer_skin", "Also copy the skin weights of the target body. Default false."},
    {"", "max_distance", "Longest distance to the surface, in metres."},
    {"", "min_normal_dot", "Smallest dot product between both normals, from -1 to 1. Raise it to avoid the opposite side of a thin part."},
    {"", "smoothing_iterations", "Passes that smooth the transferred weights. Default 0."},
    {"", "smoothing_strength", "Strength of each smoothing pass, from 0 to 1. Default 0.5."},

    // Architecture and CAD
    {"architecture.element", "class", "IFC class of the element."},
    {"architecture.element", "axis", "Horizontal axis along which the element runs. Default x."},
    {"", "storey", "Storey name, or its name and elevation in metres."},
    {"", "opening", "Opening identifier, listed with the wall."},
    {"architecture.opening_set", "offset", "Distance from the start of the wall to the opening, in metres."},
    {"architecture.opening_set", "sill", "Height of the lower edge above the base of the wall, in metres."},
    {"architecture.export_plan", "cut_height", "Height of the cut above the storey, in metres. Default 1.2."},
    {"plan.section", "axis", "Normal to the cutting plane along world X, Y or Z."},
    {"plan.sweep_box", "start", "Initial box centre in world XYZ metres."},
    {"plan.sweep_box", "end", "Final box centre in world XYZ metres. Use the same centre for a static test."},
    {"plan.sweep_box", "size", "Full positive box dimensions along world X, Y and Z in metres."},
    {"plan.sweep_box", "ignore", "Optional scene object ID of the moving part to exclude, including its array copies."},
    {"plan.section", "coordinate", "Cutting plane coordinate on that axis, in metres."},
    {"plan.sample", "progress", "Fraction of path length for walking, or elapsed fraction of delivery or flight, from 0 to 1."},
    {"architecture.room", "origin", "Position of the room, in world metres."},
    {"", "animation", "Include the animation. Default true."},
    {"cad.set", "recipe", "Feature tree of the solid. Read MODELING_COOKBOOK or an example for its nodes."},
    {"cad.*", "tolerance", "Largest distance between the mesh and the exact surface, in metres. Default 0.001."},
    {"cad.sketch_solve", "sketch", "Points, curves and constraints of a planar sketch."},
    {"cad.set", "id", "Solid to replace. Leave it out to create one."},

    // Export and packages
    {"asset.export", "lightmap", "Also write a lightmap UV1 for this size, in pixels."},
    {"asset.export", "game_name", "Name of the node and mesh in the file."},
    {"asset.export", "reference", "GLB whose images must be identical byte for byte."},
    {"export.validate", "reference", "GLB whose images must be identical byte for byte."},
    {"export.validate", "channels", "glTF texture names that every material needs, instead of profile."},
    {"shaderixel.exchange", "channels", "glTF texture names that every material needs, instead of profile."},
    {"shaderixel.exchange", "mask", "PNG of region masks to send with the model."},
    {"shaderixel.exchange", "semantics", "Meaning of the r, g, b and a channels of mask."},
    {"shaderixel.exchange", "input", "GLB to send, with embedded images."},
    {"asset.unpack", "maps", "Also write the embedded PNG images. Default false."},
    {"unreal.prepare", "name", "Asset name, starting with SM_."},
    {"unreal.prepare", "lightmap", "Lightmap size in pixels. A UV1 is made for it when the mesh has none. Default 512."},
    {"unreal.prepare", "nanite", "Record that Nanite should be enabled at import. Default true."},
    {"unreal.prepare", "height_cm", "Scale the asset uniformly to this height, in centimetres."},
    {"unreal.prepare", "pivot", "Pivot of the asset: base centre, centre of the bounds, or the present origin. Default base."},
    {"unreal.prepare", "minimum_iou", "Smallest silhouette overlap between a level and the source, from 0 to 1. Default 0.94."},
    {"unreal.prepare", "collision_parts", "Number of collision boxes along the longest axis. Default 1."},
    {"unreal.prepare", "clearance", "Local box, with min and max in metres, that collision and geometry must leave free."},
    {"unreal.prepare", "profile", "Texture contract that every slot must meet. Without it, the channels shared by all slots are checked."},
    {"", "ratios", "Triangles kept by each level, as shares of the source, in decreasing order."},
    {"", "sharp_angle", "Edges above this angle in degrees are kept by the simplification. Default 50."},
    {"mesh.generate_lods", "distances", "Camera distance at which each level appears, in metres."},
    {"mesh.generate_lods", "ids", "Objects that receive levels of detail."},
    {"", "live", "Keep the file up to date while the scene changes. Default false."},
    {"material.shaderixel_import", "live", "Follow later changes of the SXL file. Default false."},
    {"", "local_fbx_name", "Export one object at its own origin, without its placement, under this name."},
    {"scene.export_file", "path", "Destination. The extension chooses the format: .blend, .glb, .gltf, .fbx, .obj, .stl or .ply."},
    {"scene.export_file", "ucx", "Collision boxes of a static FBX, each with centre, size and axes in metres."},
    {"scene.import_file", "path", "File to import: .blend, .glb, .gltf, .fbx, .obj, .stl or .ply."},
    {"mesh.export", "path", "Destination. The extension chooses the format: .glb, .obj, .stl or .ply."},
    {"mesh.export", "ids", "Objects to export. Default every visible object."},
    {"scene.export_decals", "glb", "Also write the geometry of mesh decals. Default true."},
    {"scene.export_decals", "package", "Copy the images beside the file. Default false."},
    {"scene.export_decals", "unreal", "Also write the axes and units of Unreal. Default true."},
    {"mesh.export_unreal_update", "reference", "Object that has the shape now in Unreal."},
    {"mesh.export_unreal_update", "source", "File exported from the asset now in Unreal."},
    {"mesh.export_unreal_update", "max_move_cm", "Refuse the update when a vertex moves further, in centimetres. Default 12."},
    {"mesh.export_unreal_update", "max_morph_cm", "Refuse the update when an expression moves a vertex further, in centimetres. Default 8."},
    {"quality.batch", "items", "GLB files to check, each with path and optional name, profile, reference, center, direction and minimum_cm."},
    {"quality.batch", "raster", "Also rasterize the UVs to find conflicts between texels. Default false."},
    {"quality.batch", "roundtrip", "Also export each file again and compare it. Default false."},
    {"", "uv_overlaps", "Look for triangles that overlap in the UV layout. Default false."},

    // Decals
    {"decal.*", "path", "RGBA PNG, MeshShade .decal.json preset, or Shaderixel .sxdecal.json or .sxmat.json with its height map and parallax."},
    {"decal.export_preset", "path", "Destination, a .json file."},
    {"decal.*", "maps", "PNG files by channel: base_color with alpha, normal, orm, emissive and height."},
    {"decal.project", "target", "Object that receives the decal."},
    {"decal.*", "offset", "Distance to the surface in metres, to avoid flicker."},
    {"decal.*", "angle", "Largest angle in degrees between the projector and a surface that receives it."},
    {"decal.*", "order", "Decals with a higher number are drawn on top."},
    {"decal.*", "dimensions", "Width, height and projection depth, in metres."},
    {"decal.*", "position", "Centre of the decal, in world metres."},
    {"decal.*", "rotation", "XYZ rotation in degrees. Local +Z points out of the surface."},
    {"decal.mesh", "id", "UV mesh to turn into a decal. Leave it out to create a quad."},

    // Graphs
    {"graph.*", "graph", "Nodes and links of the geometry graph."},
    {"graph.evaluate", "node", "Node to read. Default the output."},
    {"", "include_mesh", "Also return the vertices and faces. Default false."},
    {"graph.layout", "nodes", "Nodes to move, each with id and position."},
    {"workflow.run", "graph", "Nodes to run, each with key, op and args. $node/key/field links a result."},
    {"workflow.run", "plan_only", "Check the graph and return the order without running it. Default false."},

    // Groups and scene
    {"", "group", "Group path, with / between levels."},
    {"group.set", "ids", "Objects to move to the group."},
    {"group.duplicate", "offset", "Translation of the copy, in metres."},
    {"group.transform", "pivot", "Fixed point in world metres. Default the centre of the bounds."},
    {"group.transform", "rotate", "XYZ rotation in degrees."},
    {"group.transform", "translate", "Translation in metres."},
    {"group.transform", "scale", "Uniform scale. Default 1."},
    {"object.transform", "dimensions", "Size of a parametric primitive, in metres."},
    {"object.duplicate", "offset", "Translation of the copy, in metres."},
    {"object.refresh_source", "path", "Static .meshshade module to read again."},
    {"scene.new", "reset_history", "Also clear undo and redo. Default false."},
    {"scene.save", "path", "Destination .meshshade file."},
    {"scene.save", "bundle_textures", "Copy the images beside the project so that it can move to another computer. Default false."},
    {"scene.open", "path", ".meshshade file to open."},
    {"scene.add_primitives", "objects", "Primitives to add, each with type, position, dimensions and name."},
    {"scene.assemble", "modules", "Module files by name."},
    {"scene.assemble", "instances", "Placements, each with id, module, origin_m, yaw_deg or rotation, and scale."},
    {"scene.assemble", "links", "Pairs of sockets to check, each as placement id and socket name."},
    {"scene.batch", "operations", "Steps, each with tool, arguments and an optional name in as."},
    {"scene.check_connections", "tolerance", "Largest gap accepted between two sockets, in metres. Default 0.0001."},
    {"scene.check_contacts", "attachments", "Parts that must touch their support, with the gap or depth accepted."},
    {"scene.check_contacts", "ids", "Objects to check. Default every visible object."},

    // Lights and views
    {"light.environment", "sky", "Brightness of the sky. 1 is the default, 0 is black."},
    {"light.set", "kind", "Type of light. off removes it."},
    {"light.set", "slot", "Light to set."},
    {"light.set", "vector", "Direction toward a sun, or position of a point or area light in metres."},
    {"light.set", "intensity", "Brightness of the light."},
    {"light.set", "radius", "Size of an area light in metres. A larger light gives softer shadows, at the same power."},
    {"render.*", "mode", "raster is fast. path computes shadows, reflections and indirect light."},
    {"render.*", "samples", "Samples per pixel of the path mode. More samples reduce noise."},
    {"render.*", "path", "Destination PNG. Leave it out to receive the picture directly."},
    {"render.image", "width", "Width in pixels. Default 1280."},
    {"render.image", "height", "Height in pixels. Default 720."},
    {"render.image", "isolate", "Show only this object."},
    {"render.image", "frame_isolated", "Frame the isolated object. Default false."},
    {"render.image", "ray_backend", "auto uses the ray hardware when there is one, software never does. Default auto."},
    {"render.image", "view", "Camera for this picture: target, yaw, pitch and distance. The viewport keeps its own."},
    {"view.set", "target", "Point that the camera looks at, in world metres."},
    {"view.set", "yaw", "Horizontal angle of the camera, in radians."},
    {"view.set", "pitch", "Vertical angle of the camera, in radians. Positive looks down."},
    {"view.set", "distance", "Distance from the camera to the target, in metres."},
    {"view.set", "path_preview", "Path tracing in the viewport."},
    {"view.set", "cyveyl_preview", "Cyveyl rendering in the viewport."},
    {"view.set", "paint_layout", "Paint workspace: model, UV, or both."},
    {"view.set", "model_panel", "Panel of the Model workspace."},
    {"view.set", "animation_panel", "Panel of the Animation workspace."},
    {"view.set", "animation_frame", "Animation frame to show. 0 shows the rest pose."},
    {"view.set", "physics_frame", "Frame of the simulation cache to show. 0 shows the document."},
    {"view.set", "photo", "Calibrated photo to look through, or null for the free camera."},

    // Materials
    {"material.adaptive_project", "source", "Detailed object to read."},
    {"material.adaptive_project", "target", "Object with the UVs to fill."},
    {"material.adaptive_project", "limit_cm", "Longest projection distance, in centimetres. Default 10."},
    {"", "max_miss_ratio", "Largest share of texels without a source, from 0 to 1. Above it the images are written but not attached."},
    {"", "transfer_material", "Also copy the color, roughness and metalness of the source."},
    {"material.add", "copy_from", "Material to copy, with id and slot."},
    {"material.assign", "slot", "Slot to assign."},
    {"material.clean_borders", "limit", "Number of borders to list. Default 16. The counts cover everything."},
    {"material.assign", "all", "Assign every face. Default false."},
    {"material.assign", "triangles", "Zero-based triangle indices. The whole polygons are assigned."},
    {"material.bake_high_to_low", "high", "Detailed object to read."},
    {"material.bake_high_to_low", "low", "Object with the UVs to fill."},
    {"material.bake_high_to_low", "front", "How far outside the low surface a ray starts, in metres. Default 5 % of the object radius."},
    {"material.bake_high_to_low", "back", "How far inside the low surface a ray goes, in metres. Default 5 % of the object radius."},
    {"material.bake_high_to_low", "directory", "New or empty folder for the images."},
    {"material.bake_high_to_low", "directx_normal", "Write the green channel of the normal map downward. Default true."},
    {"material.bake_high_to_low", "nearest_distance", "Fill a missed texel from the nearest surface within this distance, in metres. Default 0, no recovery."},
    {"material.bake_high_to_low", "padding", "Pixels added around each UV island. Default 16."},
    {"material.bake_high_to_low", "prefer_source_masks", "Keep the Shaderixel masks of the source where it has them. Default false."},
    {"material.bake_high_to_low", "review_mask", "Also write an image of the missed and recovered texels. Default false."},
    {"material.bake_high_to_low", "stabilize_normals", "Fade the baked normal where the detail faces away from the low surface or lies far from it. Default false."},
    {"material.bake_high_to_low", "resolution", "Side of the images, in pixels. Default 1024."},
    {"material.bake_high_to_low", "rays", "Rays per texel for occlusion and thickness. Default 16."},
    {"", "fit_bounds", "Scale the source to the bounds of the target before the transfer. Default false."},
    {"material.coating", "parent", "Unreal parent material."},
    {"material.coating", "parameters", "Values to change."},
    {"material.shaderixel_import", "path", "Shaderixel .sxmat.json, .sxdecal.json, .sxl or layer JSON. Default the brass example."},
    {"material.shaderixel_import", "parent", "Unreal parent material of an SXL coating."},
    {"material.shaderixel_import", "textures", "Images of an SXL coating: Patina, Deposit and DetailNormal."},
    {"material.shaderixel_textures", "directory", "Folder of the exported images. Used with prefix."},
    {"material.shaderixel_textures", "prefix", "Start of the file names, before _BaseColor, _Normal, _ORM and the others."},
    {"material.shaderixel_textures", "directx", "Read the Unreal export: DirectX normal and a file named ORM. Default false."},
    {"material.shaderixel_textures", "maps", "Image files by channel, instead of directory and prefix."},
    {"material.shaderixel_bake", "path", "Destination PNG."},
    {"material.shaderixel_bake", "resolution", "Side of the image, in pixels. Default 512."},
    {"material.shaderixel_bake", "rays", "Rays per texel for occlusion and thickness. Default 24."},
    {"material.parallax", "depth", "Amplitude of the relief in UV units, from 0 to 0.25. Same value as the POM scale of Shaderixel. 0 disables it."},
    {"material.parallax", "height", "Linear height PNG, white at the top. Default the one already in the slot."},
    {"material.parallax", "min_steps", "Steps when the surface is seen from the front. Default 8."},
    {"material.parallax", "max_steps", "Steps at grazing angles. Default 32."},

    // Mesh creation
    {"mesh.add", "type", "Shape to create."},
    {"mesh.add", "position", "Centre of the shape in world metres. Default half a metre above the ground."},
    {"mesh.array", "count", "Number of copies, with the original."},
    {"mesh.array", "step", "Offset between two copies, in metres."},
    {"mesh.bevel", "radius", "Radius of the rounding, in metres. The result says where the shape allowed less."},
    {"mesh.bevel", "segments", "Segments of the rounding. Default 4."},
    {"mesh.bevel", "angle", "Round the convex edges sharper than this angle in degrees. Default 30. Not used with edges."},
    {"mesh.bevel", "edges", "Edges to round, as pairs of zero-based vertex indices. Not used with angle."},
    {"mesh.bevel", "clamp", "Reduce the radius where two roundings would meet, instead of refusing. Default true."},
    {"mesh.bevel", "adaptive", "Use fewer segments on small roundings. Default false."},
    {"mesh.bevel", "smooth", "Smooth shading on the rounding. Default true."},
    {"mesh.bevel", "protect", "Edges that stay sharp, as pairs of vertex indices."},
    {"mesh.bevel", "protect_boxes", "Local boxes whose edges stay sharp, each with min and max in metres."},
    {"mesh.bevel", "protect_zone", "Named zone whose edges stay sharp."},
    {"mesh.blender_edit", "method", "Operation to run. mesh.boolean and mesh.bevel do the same without Blender."},
    {"mesh.blender_edit", "value", "Main amount of the method. Metres for extrude (0.15), inset (0.06), solidify (0.06), bevel (0.05), weld (0.001) and the "
        "remesh voxel (0.04). Share kept for decimate (0.5). Levels for subdivision (1). Factor for smooth (0.35). Largest angle in degrees for uv."},
    {"mesh.blender_edit", "operand", "Second object of union, cut and intersect."},
    {"mesh.blender_edit", "faces", "Polygons for extrude, inset and delete_faces."},
    {"mesh.blender_edit", "vertices", "Vertices for delete_vertices, weld and smooth. Default all for the last two."},
    {"mesh.blender_edit", "edges", "Edges for bevel, subdivide_edges, delete_edges, bridge_edges, loop_cut and fill_holes, as pairs of vertex indices."},
    {"mesh.blender_edit", "axis", "Axis of mirror (default x) and bisect (default z)."},
    {"mesh.blender_edit", "offset", "Position of the bisect plane on its axis, in local metres. Default 0."},
    {"mesh.blender_edit", "side", "Side that bisect keeps. Default both."},
    {"mesh.blender_edit", "cap", "Close the cut of bisect when one side is kept. Default true."},
    {"mesh.blender_edit", "weld_seams", "Join vertices split by UVs or normals before the edit. Default true."},
    {"mesh.blender_edit", "depth", "Height of the face made by inset, in metres. Default 0."},
    {"mesh.blender_edit", "twist", "Shift between both rims of bridge_edges, in vertices. Default 0."},
    {"mesh.blender_edit", "sides", "Largest number of sides of the holes that fill_holes closes. 0 closes all of them, the default."},
    {"mesh.blender_edit", "segments", "Cuts of subdivide_edges and loop_cut (1), or segments of bevel (3)."},
    {"mesh.blender_edit", "uv_margin", "Space between the islands of uv, as a share of the tile. Default 0.025."},
    {"mesh.boolean", "id", "First object. The result replaces it."},
    {"mesh.boolean", "operands", "Objects to combine with the first one, in order."},
    {"mesh.boolean", "mode", "union joins, difference removes the operands from the first object, intersection keeps the common volume."},
    {"mesh.boolean", "operand_action", "What happens to the operands. Default hide."},
    {"mesh.cable", "sag", "Lowest point below the straight line, in metres. Default 0."},
    {"mesh.cable", "segments", "Segments along the cable. Default 32."},
    {"mesh.cable", "sides", "Sides of the section. Default 12."},
    {"mesh.create", "positions", "Vertices in local metres, Z up."},
    {"mesh.create", "indices", "Triangles as triples of vertex indices, in a flat list. A quad is two triangles on the same diagonal, see face_sizes."},
    {"mesh.create", "face_sizes", "3 or 4 for each polygon, in order. Default triangles only."},
    {"mesh.create", "normals", "One normal per vertex. Left out, they are computed."},
    {"mesh.create", "corner_normals", "One normal per polygon corner, for hard edges. Instead of normals."},
    {"mesh.create", "colors", "One linear RGBA per vertex."},
    {"mesh.create", "corner_colors", "One linear RGBA per polygon corner. Instead of colors."},
    {"mesh.create", "uv", "One coordinate per vertex. v goes up, so v 1 is the first row of an image."},
    {"mesh.create", "uv1", "Second UV channel, for a lightmap for example."},
    {"mesh.create", "uv2", "Third UV channel."},
    {"mesh.create", "uv3", "Fourth UV channel."},
    {"mesh.create", "face_materials", "Zero-based material slot of each polygon."},
    {"mesh.create", "materials", "Materials in slot order, each with name, color, roughness and metallic."},
    {"mesh.create", "layer_names", "Names of the UV and color layers, written by BLEND and FBX exports."},
    {"mesh.create", "mask_profile", "Declare that the vertex colors are masks of this profile."},
    {"mesh.create_file", "path", "JSON file with the fields of mesh.create."},
    {"mesh.extrude_profile", "profile", "Closed outline as X and Y points in metres, without repeating the first one."},
    {"mesh.sweep", "profile", "Closed section as X and Y points in metres."},
    {"mesh.revolve", "profile", "Radius and height of each point, in metres."},
    {"mesh.revolve", "angle", "Angle of the turn in degrees. Default 360."},
    {"mesh.revolve", "closed", "The profile is a closed section, as for a ring. Default false."},
    {"mesh.revolve", "segments", "Segments around the axis. Default 64."},
    {"mesh.revolve", "caps", "Close an open profile on the axis, and both ends of a partial turn. Default true."},
    {"mesh.loft", "sections", "One closed section per path point, as X and Y points in metres. Same number of points and same winding."},
    {"mesh.tube", "radius", "Radius at the start, in metres."},
    {"mesh.tube", "end_radius", "Radius at the end, in metres. Default the same as radius."},
    {"mesh.tube", "sides", "Sides of the section. Default 24."},
    {"mesh.frame", "chamfer", "Cut of the outer corners, in metres. Default 0."},
    {"mesh.frame", "thickness", "Width of the bars, in metres."},
    {"mesh.frame", "dimensions", "Width, depth and height, in metres."},
    {"plugin.lathe.vessel", "segments", "Segments around the axis."},

    // Mesh inspection
    {"mesh.analyze_topology", "tolerance", "Distance under which two vertices count as one, in metres. Default 0."},
    {"mesh.analyze_topology", "intersections", "Look for triangles that cross or touch. Slower. Default false."},
    {"mesh.analyze_topology", "resolution", "Texture size used to judge the gap between UV islands, in pixels. Default 1024."},
    {"mesh.compare_views", "source", "Object before the edit."},
    {"mesh.compare_views", "target", "Object after the edit."},
    {"mesh.compare_views", "resolution", "Side of each view, in pixels. Default 192."},
    {"mesh.compare_views", "qwen", "Also ask the local vision model to describe the differences. Default false."},
    {"mesh.compare_views", "minimum_iou", "Smallest silhouette overlap for the comparison to pass, from 0 to 1. Default 0."},
    {"mesh.compare_views", "reference", "Image to show with the comparison."},
    {"mesh.edge_path", "edges", "One edge to start from, or the edges already chosen, as pairs of vertex indices."},
    {"mesh.edge_path", "kind", "loop follows the edge end to end, ring takes the opposite edges of the quads."},
    {"mesh.measure", "other", "Second object, to also get the gap or overlap between both bounds."},
    {"mesh.verify_canonical", "reference", "Object with the expected order of vertices and polygons."},
    {"mesh.verify_canonical", "symmetry", "Also check that both sides match across the plane. Default true."},
    {"mesh.verify_canonical", "strict", "Also reject the defects that the reference already has. Default false."},
    {"mesh.verify_canonical", "tolerance", "Distance under which two positions match, in metres. Default 0.00001."},
    {"uv.stretch", "channel", "UV channel to measure. Default uv."},
    {"uv.stretch", "evaluated", "Measure the result of modifiers and morphs. Default true."},
    {"uv.stretch", "limit", "Number of stretched triangles to list. Default 8."},

    // Sculpt and selection
    {"mesh.sculpt", "amount", "Displacement at the centre, in metres. Negative pushes inward."},
    {"mesh.sculpt", "center", "Centre of the brush, in local metres."},
    {"mesh.sculpt_level", "level", "Subdivision level to edit. 0 is the base."},
    {"mesh.stroke", "brush", "Sculpt brush."},
    {"mesh.stroke", "strength", "Strength of the brush. Negative inverts it."},
    {"", "symmetry", "Mirror the stroke. Add 1 for X, 2 for Y and 4 for Z. Default 0."},
    {"mesh.filter_mask", "method", "Change applied to the whole mask."},
    {"mesh.extract_mask", "threshold", "Mask value above which a face is taken, from 0 to 1. Default 0.5."},
    {"mesh.extract_mask", "thickness", "Thickness of the new shell in metres. 0 keeps a single surface."},
    {"mesh.transform_vertices", "operation", "What value means."},
    {"mesh.transform_vertices", "value", "Offset in metres, XYZ rotation in degrees or scale per axis, depending on operation."},
    {"mesh.transform_vertices", "pivot", "Fixed point of a rotation or scale, in local metres. Default the object origin."},
    {"mesh.clearance.validate", "min", "Low corner of the box that must stay empty, in local metres."},
    {"mesh.clearance.validate", "max", "High corner of the box that must stay empty, in local metres."},
    {"mesh.region.protect", "value", "Mask to paint, from 0 (free) to 1 (locked). Default 1."},
    {"mesh.region.deform", "offset", "Displacement at the centre of the region, in local metres."},
    {"mesh.region.consolidate", "direction", "Direction in which the thickness is measured."},
    {"mesh.region.*", "iterations", "Number of passes. Default 8."},
    {"mesh.region.*", "strength", "Strength of each pass, from 0 to 1. Default 0.25."},

    // Organic edits
    {"mesh.organic", "mode", "Shape to make: inflate, solidify, flatten, carve, relax, patch, erode, fracture, squash, organic or asymmetric."},
    {"mesh.organic", "replace", "Edit the object itself instead of making a copy. Default false."},
    {"mesh.organic*", "direction", "Direction of the edit. Default +Z."},
    {"mesh.organic*", "iterations", "Passes of the smoothing that separates shape and detail. Default 5."},
    {"ai.mesh.patch", "iterations", "Passes of the smoothing that separates shape and detail. Default 5."},
    {"mesh.organic.variants", "modes", "One mode for each variant."},
    {"mesh.organic.variants", "min_difference_cm", "Smallest difference between two variants, in centimetres. Default 0.01."},
    {"mesh.organic.bridge", "first", "Vertex indices of the first open rim, in order."},
    {"mesh.organic.bridge", "second", "Vertex indices of the second open rim, in the same order and with the same start."},
    {"mesh.reconstruct_volume", "mode", "solid fills the closed volume, base also fills below it down to the local ground, envelope fills each column between its lowest and highest surface. union, intersection and difference use operand. Default solid."},
    {"mesh.reconstruct_volume", "operand", "Second object of union, intersection and difference."},
    {"mesh.reconstruct_volume", "resolution", "Voxels along the longest side. Default 96. Raise it when the result lists lost surfaces."},
    {"mesh.reconstruct_volume", "smooth", "Smoothing passes of the voxels. Default 3."},
    {"mesh.reconstruct_volume", "strength", "How far base goes down, from 0 to 1. 1 reaches the local ground, the default."},
    {"mesh.reconstruct_volume", "protect", "Local boxes that stay empty, each with min and max in metres."},
    {"mesh.reconstruct_volume", "dimensions", "Size of the result, in metres. Default the size of the source."},
    {"mesh.surface.save", "blocks", "Extra data to keep: morphs, zones and skin."},
    {"mesh.surface.save", "keep_uv", "Write the UVs and normals. Default true with blocks."},
    {"mesh.transfer_attributes", "uv1", "Copy UV1 to UV3. Default true."},
    {"mesh.transfer_attributes", "colors", "Copy the vertex colors. Default true."},
    {"mesh.transfer_attributes", "mask", "Copy the sculpt mask. Default true."},
    {"mesh.transfer_attributes", "materials", "none keeps the slots of the target. copy takes the slots and materials of the source. atlas takes the slots and gives each one the single material of the target. Default none."},

    // Morphs, zones, faces and photos
    {"mesh.morph.*", "name", "Name of the morph."},
    {"mesh.morph.apply", "weight", "Weight of the morph. 1 is the full shape, the default."},
    {"mesh.morph.extract_delta", "id", "Neutral mesh that receives the morph."},
    {"mesh.morph.extract_*", "target", "Mesh with the wanted shape. Same order of vertices as id."},
    {"mesh.morph.extract_zone", "zone", "Named zone to take from target."},
    {"mesh.morph.extract_zone", "head", "Zone that aligns both faces when position is split. Default every vertex."},
    {"mesh.morph.extract_zone", "ring", "Lowest and highest zone value of the skin used to align the donor. Default 0.02 and 0.4."},
    {"mesh.morph.extract_zone", "rigid_parts", "Move closed parts such as eyeballs and teeth whole, or not at all. Default true."},
    {"mesh.morph.extract_zone", "mirror", "Compute one side and reflect it on the other. Default false."},
    {"mesh.morph.extract_zone", "split", "Write separate morphs for shape, size and position. Default shape only."},
    {"mesh.morph.load", "format", "msmorph for files of mesh.morph.save, ue27 for raw .morph files. Default msmorph."},
    {"mesh.morph.save", "normals", "How to store the normals: packed on 4 bytes, exact, or none. Default packed."},
    {"mesh.morph.freeze", "names", "Morphs to bake. Default every FaceIdentity target."},
    {"mesh.morph.export_cydna", "part", "Part of the character that the mesh is. Default Body."},
    {"mesh.morph.export_cydna", "forward", "Axis that the character looks along. Default +X."},
    {"mesh.zone.*", "name", "Name of the zone."},
    {"mesh.zone.copy", "source", "Object with the zones. Same order of vertices and polygons as id."},
    {"mesh.zone.load", "combine", "How the zone mixes with the painted mask. Default replace."},
    {"mesh.face.*", "lip_crossing_mm", "Depth at which the lips may cross, in millimetres. Default 2.5."},
    {"mesh.face.check", "max_expression_cm", "Longest displacement accepted in an expression, in centimetres. Default 8."},
    {"mesh.face.check", "max_base_cm", "Longest displacement accepted at rest, in centimetres. Default 12."},
    {"mesh.face.seat_lids", "lining_depth_mm", "How far the lining of the lids goes under the eyeball, in millimetres."},
    {"mesh.photo.*", "contours", "Contours to use. Default all."},
    {"mesh.photo.*", "views", "Photos to use. Default all."},
    {"view.photo.solve", "views", "Photos to solve. Default all."},
    {"mesh.photo.fit_shape", "passes", "Alternations between the shape and the cameras."},
    {"mesh.photo.measure", "reach_mm", "Longest distance searched on each side of the contour, in millimetres. Default 16."},
    {"mesh.photo.measure", "spacing_mm", "Distance between two measures along the contour, in millimetres. Default 1."},
    {"mesh.photo.measure", "size", "Side of the picture in pixels. Default 768."},
    {"mesh.photo.measure", "path", "Destination PNG of the picture."},
    {"mesh.photo.measure", "zone", "Zone of the model to compare, instead of the zone of each contour."},
    {"view.photo.*", "view", "Name of the photo."},
    {"view.photo.*", "pivot", "Point around which the photo cameras turn, in model centimetres."},
    {"view.photo.*", "origin", "Origin of the photo frame, in model centimetres."},
    {"view.photo.load", "distance", "Expected distance from the camera to the subject, in centimetres. Default 167."},
    {"view.photo.load", "yaw", "Expected horizontal angle of the photo, in radians."},
    {"view.photo.load", "yaw_tolerance", "How far the angle may differ from yaw, in radians."},
    {"view.photo.*", "name", "Name of the landmark or contour."},
    {"view.photo.contour", "zone", "Zone of the model whose edge was traced, such as the head without the neck."},
    {"view.photo.contour", "px", "Points of the line, in pixels of the photo."},
    {"view.photo.contour", "outside", "Side that is not the subject: left, right, up, down or a direction."},
    {"view.photo.contour", "inside_px", "One pixel on the subject, instead of outside."},
    {"view.photo.contour", "thickness_mm", "Space between the skin and the line, in millimetres. Hair or cloth for example."},
    {"view.photo.*", "remove", "Remove it instead of writing it. Default false."},
    {"view.photo.mark", "marks", "Several landmarks at once, with the same fields."},
    {"view.photo.mark", "px", "Position of the landmark, in pixels of the photo."},
    {"view.photo.mark", "vertex", "Vertex of the model at the landmark."},
    {"view.photo.mark", "vertices", "Three vertices of the triangle at the landmark. Used with weights."},
    {"view.photo.mark", "weights", "Barycentric weights of the three vertices."},
    {"view.photo.mark", "position", "Point of the model in local metres. The nearest surface point is taken."},
    {"view.photo.mark", "weight", "Importance of the landmark. Default 1."},
    {"view.photo.show", "centre", "Point at the centre of the view, from 0 to 1 across the photo."},
    {"view.photo.show", "opacity", "Opacity of the photo in overlay mode, from 0 to 1."},
    {"view.photo.show", "zoom", "Zoom from 1 to 64. Default 1."},
    {"view.photo.show", "mode", "overlay mixes the photo and the model, split cuts the view, blink alternates, outline draws the edge."},
    {"view.photo.solve", "identity", "FaceIdentity morphs that the solver may adjust. Default none."},
    {"view.photo.solve", "pull", "How strongly the adjusted morphs are held back. Raise it when they reach extreme weights. Default 0.6."},

    // Modifiers
    {"modifier.*", "modifier", "Identifier of the modifier, from modifier.add or scene.inspect."},
    {"modifier.*", "type", "Kind of modifier."},
    {"modifier.*", "parameters", "Settings of the modifier. Those left out keep their value."},
    {"modifier.move", "index", "Zero-based position in the stack."},
    {"modifier.set", "stack", "Modifiers in order, each with type, parameters and enabled. An empty list clears them."},

    // Paint
    {"paint.*", "layer_id", "Paint layer. Default the active one."},
    {"paint.*", "channel", "Material channel to paint."},
    {"paint.*", "channels", "Values for several channels in one stroke, instead of channel and value."},
    {"paint.*", "value", "RGB value from 0 to 1. Roughness, metalness and masks read the first one."},
    {"paint.*", "brush", "deposit adds paint, erase removes it, raised and recessed shape the normals. Default deposit."},
    {"paint.*", "hardness", "Edge of the brush, from 0 (soft) to 1 (hard). Default 0.4."},
    {"paint.contact", "opacity", "Opacity from 0 to 1. Default 0.8."},
    {"paint.stroke", "opacity", "Opacity from 0 to 1. Default 0.8."},
    {"paint.uv_stroke", "opacity", "Opacity from 0 to 1. Default 0.8."},
    {"paint.uv_stroke", "radius", "Radius in object metres."},
    {"paint.*", "flow", "How far wet paint spreads, from 0 to 1. Default 0.65."},
    {"paint.*", "drying", "How fast the paint dries, from 0 to 1. Default 0.08."},
    {"paint.*", "runoff", "How much the paint runs along flow_direction, from 0 to 1. Default 0."},
    {"paint.*", "flow_direction", "Direction in which the paint runs."},
    {"paint.*", "steps", "Number of diffusion steps."},
    {"paint.contact", "direction", "Direction from the emitter to the surface."},
    {"paint.contact", "reach", "Longest distance at which the emitter leaves paint, in metres."},
    {"paint.contact", "emitter_id", "Object whose simulated motion is followed, instead of a path."},
    {"paint.contact", "path", "Points of the emitter path, in world metres."},
    {"paint.contact", "first_frame", "First frame of the simulated motion. Default 1."},
    {"paint.contact", "last_frame", "Last frame of the simulated motion. Default the end of the cache."},
    {"paint.export", "prefix", "Start of the file names."},
    {"paint.layer_move", "index", "Zero-based position from the bottom."},
    {"paint.layer_set", "blend", "Blending with the layers below."},
    {"paint.layer_set", "locked", "A locked layer cannot be painted."},
    {"paint.resolution", "resolution", "Side of the canvas, in pixels."},

    // Retopology
    {"retopo.auto", "faces", "Wanted number of quads. Default 2000."},
    {"retopo.auto", "symmetry", "Make a symmetric mesh. Default true."},
    {"retopo.auto", "preserve_sharp", "Follow the sharp edges. Default false."},
    {"retopo.auto", "preserve_boundary", "Follow the open edges. Default true."},
    {"retopo.*", "target", "Object to follow."},
    {"retopo.*", "hide_target", "Hide the followed object. Default false."},
    {"retopo.start", "cage", "Existing mesh to resume as the cage."},
    {"retopo.*", "offset", "Distance between the cage and the surface, in metres. Default 0.002."},
    {"retopo.*", "position", "Point near the surface, in local metres. Instead of a ray."},
    {"retopo.*", "point", "Zero-based index of the cage point."},
    {"retopo.*", "points", "Zero-based indices of the cage points."},
    {"retopo.*", "from", "Cage point that disappears."},
    {"retopo.*", "to", "Cage point that stays."},
    {"retopo.*", "face", "Zero-based index of the cage face."},
    {"retopo.grid_patch", "corners", "Four cage points around the patch."},
    {"retopo.grid_patch", "columns", "Quads along the first side."},
    {"retopo.grid_patch", "rows", "Quads along the second side."},
    {"retopo.inspect", "geometry", "Also return the points and faces. Default false."},
    {"retopo.relax", "factor", "Strength of each pass, from 0 to 1. Default 0.5."},
    {"retopo.relax", "iterations", "Number of passes. Default 1."},
    {"retopo.relax", "keep_boundary", "Leave the open edges in place. Default true."},

    // Sockets and supports
    {"socket.set", "type", "Kind of joint. Two sockets connect when their types match."},
    {"socket.set", "polarity", "A plug fits a socket. neutral fits neutral. Default neutral."},
    {"socket.set", "position", "Position in local metres."},
    {"socket.set", "normal", "Direction out of the part."},
    {"socket.set", "up", "Direction that fixes the rotation around normal."},
    {"socket.snap", "socket", "Socket of the object that moves."},
    {"socket.snap", "target", "Object that stays in place."},
    {"socket.snap", "target_socket", "Socket of the object that stays."},
    {"socket.snap", "gap", "Space between both sockets, in metres. Default 0."},
    {"socket.snap", "turn", "Rotation around the normal of the target, in degrees. Default 0."},
    {"support.*", "ids", "Parts to work on. Default every supported part."},
    {"support.*", "target", "Object that carries the parts."},
    {"support.set", "seat", "Point of the part that touches the support, in its local metres."},
    {"support.set", "axis", "Local direction of the part that points out of the support."},
    {"support.set", "position", "World point near the surface where the part sits. Default its present place."},

    // UV repair
    {"uv.raster_check", "resolution", "Side of the raster, in pixels. Default 2048."},
    {"uv.repair", "vertex", "Zero-based index of the vertex whose UV moves."},
    {"uv.repair", "offset_px", "Displacement in texels."},
    {"uv.repair", "resolution", "Texture size that defines a texel, in pixels."},
    {"uv.repair_local", "resolution", "Texture size, in pixels."},
    {"uv.repair_local", "margin_px", "Free pixels around each moved patch."},
    {"uv.repair_local", "patch_px", "Side of each moved patch, in pixels."},
    {"uv.repair_local", "resolve_overlaps", "Also move the triangles that overlap. Default false."},
    {"mesh.unwrap", "channel", "UV channel to write. uv1 leaves the textures untouched. Default uv."},
};
} // namespace

const char* parameter_description(std::string_view tool, std::string_view name) {
    static const auto index = [] {
        std::multimap<std::string_view, const Doc*> result;
        for (const auto& doc : docs) result.emplace(doc.name, &doc);
        return result;
    }();
    const Doc* best = nullptr;
    std::size_t score = 0;
    const auto [first, last] = index.equal_range(name);
    for (auto it = first; it != last; ++it) {
        std::string_view scope = it->second->tool;
        std::size_t value = 1;
        if (scope == tool) value = 1000;
        else if (scope.ends_with('*')) {
            scope.remove_suffix(1);
            if (!tool.starts_with(scope)) continue;
            value = 1 + scope.size();
        } else if (!scope.empty()) continue;
        if (value > score) { score = value; best = it->second; }
    }
    return best ? best->text : nullptr;
}

void describe_parameters(std::string_view tool, cymcp::Json& schema) {
    const auto properties = schema.find("properties");
    if (properties == schema.end() || !properties->is_object()) return;
    for (auto& [name, value] : properties->items())
        if (value.is_object() && !value.contains("description"))
            if (const auto* text = parameter_description(tool, name)) value["description"] = text;
}

namespace {
std::string text_of(const cymcp::Json& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number_float()) {
        // Limits are stored in single precision: .005f reads as 0.005, not 0.004999999888241291.
        char digits[32];
        const auto end = std::to_chars(digits, digits + sizeof(digits), value.get<float>(), std::chars_format::general).ptr;
        return {digits, end};
    }
    return value.dump();
}

std::string shortened(const cymcp::Json& value) {
    auto text = value.dump(-1, ' ', false, cymcp::Json::error_handler_t::replace);
    if (text.size() > 60) text = text.substr(0, 57) + "...";
    return text;
}

// Names one edit away, or that contain the other one.
std::size_t edit_distance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        auto diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const auto above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] != b[j - 1])});
            diagonal = above;
        }
    }
    return row.back();
}
} // namespace

// The library names the place and the rule. Add the limit, the accepted values and what was received.
std::string explain_rejection(const std::string& message, const cymcp::Json& arguments, const cymcp::Json& schema) {
    const auto split = message.find(": ");
    if (!message.starts_with("$") || split == std::string::npos) return message;
    const auto place = message.substr(1, split - 1), rule = message.substr(split + 2);
    const cymcp::Json* value = &arguments;
    const cymcp::Json* rules = &schema;
    const cymcp::Json* parent = nullptr;
    std::string name;
    for (std::size_t start = 0; start < place.size();) {
        const auto end = std::min(place.find('/', start + 1), place.size());
        name = place.substr(start + 1, end - start - 1);
        start = end;
        parent = rules;
        if (value->is_object() && value->contains(name)) {
            value = &value->at(name);
            const auto properties = rules->find("properties");
            if (properties != rules->end() && properties->contains(name)) rules = &properties->at(name);
            else if (rules->contains("additionalProperties")) rules = &rules->at("additionalProperties");
            else return message;
        } else if (value->is_array() && !name.empty() && std::ranges::all_of(name, [](char c) { return c >= '0' && c <= '9'; }) &&
                   std::stoul(name) < value->size() && rules->contains("items")) {
            value = &value->at(std::stoul(name));
            rules = &rules->at("items");
        } else return message;
    }
    auto result = message;
    const auto explain = [&](const cymcp::Json& about) {
        if (!about.is_object() || !about.contains("description") || !about.at("description").is_string()) return;
        auto text = about.at("description").get<std::string>();
        if (text.ends_with('.')) text.pop_back();
        result += ". " + text;
    };
    constexpr std::string_view missing = "missing required property ";
    if (rule.starts_with(missing)) {
        const auto wanted = rule.substr(missing.size());
        if (rules->contains("properties") && rules->at("properties").contains(wanted)) explain(rules->at("properties").at(wanted));
        return result;
    }
    const auto bound = [&](const char* key) { return rules->is_object() && rules->contains(key) ? text_of(rules->at(key)) : std::string(); };
    if (rule == "value forbidden" && parent && parent->contains("properties")) {
        std::string close, all;
        for (const auto& [known, unused] : parent->at("properties").items()) {
            if (edit_distance(known, name) <= std::max<std::size_t>(2, name.size() / 3)) close += (close.empty() ? "" : ", ") + known;
            all += (all.empty() ? "" : ", ") + known;
        }
        return "$" + place + ": unknown parameter" + (!close.empty() ? ". Did you mean " + close + "?" : ". Known parameters: " + all);
    }
    if (rule == "below minimum" || rule == "above maximum" || rule == "below exclusive minimum" || rule == "above exclusive maximum") {
        const auto low = !bound("minimum").empty() ? bound("minimum") : bound("exclusiveMinimum");
        const auto high = !bound("maximum").empty() ? bound("maximum") : bound("exclusiveMaximum");
        result += ". Received " + shortened(*value) + ", accepted ";
        result += low.empty() ? "up to " + high : high.empty() ? "from " + low : "from " + low + " to " + high;
    } else if (rule == "value outside enum" && rules->contains("enum")) {
        std::string all;
        for (const auto& item : rules->at("enum")) all += (all.empty() ? "" : ", ") + text_of(item);
        result += ". Received " + shortened(*value) + ", accepted: " + all;
    } else if (rule == "unexpected type" && rules->contains("type")) {
        result += ". Received " + shortened(*value) + ", expected " + (rules->at("type").is_string() ? text_of(rules->at("type")) : rules->at("type").dump());
    } else if (rule == "size below minimum" || rule == "size above maximum") {
        const bool list = value->is_array(), text = value->is_string();
        const auto low = bound(list ? "minItems" : text ? "minLength" : "minProperties"), high = bound(list ? "maxItems" : text ? "maxLength" : "maxProperties");
        result += ". Received " + std::to_string(text ? value->get_ref<const std::string&>().size() : value->size()) + (list ? " items" : text ? " characters" : " fields") + ", accepted ";
        result += low == high ? low : low.empty() ? "up to " + high : high.empty() ? "at least " + low : "from " + low + " to " + high;
    }
    explain(*rules);
    return result;
}
} // namespace meshshade
