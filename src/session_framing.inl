// SPDX-License-Identifier: GPL-3.0-or-later
// Cameras aimed from object bounds, shared by single renders and contact sheets.
constexpr int inline_image_side = 1024;
const Json include_image{{"type", "boolean"},
    {"description", "Return the picture with the result, at most 1024 pixels wide or high. Default true without a path."}};

WorldBounds visible_bounds(const Scene& scene) {
    WorldBounds total{vec3(std::numeric_limits<float>::max()), vec3(std::numeric_limits<float>::lowest())};
    bool found = false;
    for (const auto& object : scene.objects) {
        if (!object.visible || effective_mesh(object)->indices.empty()) continue;
        const auto box = world_bounds(object);
        total = {glm::min(total.low, box.low), glm::max(total.high, box.high)};
        found = true;
    }
    if (!found) throw Error("Render", "No visible object to frame");
    return total;
}

// Smallest distance that keeps all eight corners inside the 37 degree vertical field of view.
void frame_camera(ViewportState& camera, const WorldBounds& bounds, float aspect) {
    const vec3 back{std::cos(camera.yaw) * std::cos(camera.pitch), std::sin(camera.yaw) * std::cos(camera.pitch), std::sin(camera.pitch)};
    const auto right = glm::normalize(glm::cross(vec3(0, 0, 1), back)), up = glm::cross(back, right);
    const float vertical = std::tan(glm::radians(18.5f)) * .9f, horizontal = vertical * aspect;
    camera.target = (bounds.low + bounds.high) * .5f;
    float distance = 0;
    for (int i = 0; i < 8; ++i) {
        const auto corner = vec3(i & 1 ? bounds.high.x : bounds.low.x, i & 2 ? bounds.high.y : bounds.low.y,
                                 i & 4 ? bounds.high.z : bounds.low.z) - camera.target;
        distance = std::max(distance, glm::dot(corner, back) +
            std::max(std::abs(glm::dot(corner, right)) / horizontal, std::abs(glm::dot(corner, up)) / vertical));
    }
    camera.distance = std::clamp(distance, closest_view, farthest_view);
}

// Hidden geometry would only be serialized and parsed again by the render process.
void drop_hidden(Scene& scene) {
    std::set<std::uint64_t> needed;
    for (const auto& object : scene.objects) if (object.visible) {
        needed.insert(object.id);
        if (object.instance_of) needed.insert(object.instance_of);
        if (object.decal && object.decal->target) needed.insert(object.decal->target);
    }
    // Detail levels are hidden objects picked by distance for their source and its instances.
    const auto sources = needed;
    for (const auto& object : scene.objects) if (object.lod_of && sources.contains(object.lod_of)) needed.insert(object.id);
    for (const auto& object : scene.objects) if (object.lod_of && needed.contains(object.id)) needed.insert(object.lod_of);
    if (std::erase_if(scene.objects, [&](const Object& object) { return !needed.contains(object.id); })) {
        scene.connections.clear();
        scene.retopology.reset();
        if (!needed.contains(scene.selected)) scene.selected = 0;
    }
}

// The editor grid is opaque. Anything under it disappears in a view from above.
bool below_grid(const WorldBounds& bounds) { return bounds.low.z < -1e-3f; }

const Json focus_schema = Json{{"type", "object"}, {"additionalProperties", false}, {"properties",
    {{"id", id_schema}, {"faces", {{"type", "array"}, {"minItems", 1}, {"maxItems", 100000}, {"items", {{"type", "integer"}, {"minimum", 0}}}}},
     {"evaluated", {{"type", "boolean"}}}, {"position", vec_schema()}, {"radius", numeric(.0001f, 10000)}}},
    {"description", "Show only the surroundings of a defect: a world position, or faces of one object painted red. "
                    "Geometry beyond the radius is cut away, so nothing hides it."}};

// Cut the scene down to the neighbourhood of a defect.
std::pair<Scene, WorldBounds> focus_scene(const Scene& scene, const Json& focus) {
    if (focus.contains("faces") != focus.contains("id") || focus.contains("faces") == focus.contains("position"))
        throw Error("Focus", "Give a position, or an object ID with its faces");
    std::set<std::size_t> marked;
    std::uint64_t subject = 0;
    std::shared_ptr<const Mesh> marked_mesh;
    vec3 centre{};
    float radius = focus.value("radius", .1f);
    const auto starts = [](const Mesh& mesh) {
        std::vector<std::size_t> result(mesh.face_count() + 1);
        for (std::size_t face = 0; face < mesh.face_count(); ++face) result[face + 1] = result[face] + mesh.face_width(face);
        return result;
    };
    if (focus.contains("faces")) {
        const auto& object = find_object(scene, focus);
        subject = object.id;
        marked_mesh = focus.value("evaluated", false) ? modified_mesh(object) : object.mesh;
        const auto offsets = starts(*marked_mesh);
        vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
        for (const auto& value : focus.at("faces")) {
            const auto face = value.get<std::size_t>();
            if (face >= marked_mesh->face_count()) throw Error("Focus", "This face does not exist on the object");
            marked.insert(face);
            for (auto i = offsets[face]; i < offsets[face + 1]; ++i) {
                const auto p = object.position + local_to_object(object, marked_mesh->vertices[marked_mesh->indices[i]].position);
                low = glm::min(low, p);
                high = glm::max(high, p);
            }
        }
        centre = (low + high) * .5f;
        if (!focus.contains("radius")) radius = std::max(.02f, glm::length(high - low));
    } else centre = vector(focus.at("position"));
    auto result = scene;
    result.objects.clear();
    result.connections.clear();
    result.retopology.reset();
    result.physics.reset();
    result.selected = 0;
    std::uint64_t id = 1;
    const auto reach = radius * 1.7f;
    for (const auto& object : scene.objects) {
        if ((!object.visible && object.id != subject) || object.decal) continue;
        const auto& mesh = object.id == subject ? *marked_mesh : *modified_mesh(object);
        if (mesh.indices.empty()) continue;
        const auto offsets = starts(mesh);
        std::vector<vec3> points;
        points.reserve(mesh.vertices.size());
        for (const auto& v : mesh.vertices) points.push_back(object.position + local_to_object(object, v.position));
        for (std::uint32_t copy = 0; copy < object.array_count; ++copy) {
            const auto shift = object.array_step * float(copy);
            auto cut = std::make_shared<Mesh>();
            cut->custom_normals = true;
            cut->uv_present = mesh.uv_present;
            std::vector<std::uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
            const auto red = static_cast<std::uint32_t>(object.material_count());
            for (std::size_t face = 0; face < mesh.face_count(); ++face) {
                vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
                for (auto i = offsets[face]; i < offsets[face + 1]; ++i) {
                    low = glm::min(low, points[mesh.indices[i]] + shift);
                    high = glm::max(high, points[mesh.indices[i]] + shift);
                }
                if (glm::distance(glm::clamp(centre, low, high), centre) > reach) continue;
                for (auto i = offsets[face]; i < offsets[face + 1]; ++i) {
                    auto& index = remap[mesh.indices[i]];
                    if (index == UINT32_MAX) {
                        index = static_cast<std::uint32_t>(cut->vertices.size());
                        cut->vertices.push_back(mesh.vertices[mesh.indices[i]]);
                        cut->copy_channels(mesh, mesh.indices[i]);
                    }
                    cut->indices.push_back(index);
                }
                const bool mark = !copy && object.id == subject && marked.contains(face);
                for (std::size_t k = 0; k < mesh.face_width(face) / 3; ++k) cut->face_materials.push_back(mark ? red : mesh.slot(face));
            }
            if (cut->indices.empty()) continue;
            Object part;
            part.id = id++;
            part.name = object.name;
            part.source = "mesh";
            part.position = object.position + shift;
            part.rotation = object.rotation;
            part.scale = object.scale;
            part.material = object.material;
            part.extra_materials = object.extra_materials;
            Material signal;
            signal.color = {.9f, .02f, .02f};
            signal.roughness = .8f;
            signal.metallic = 0;
            part.extra_materials.push_back(signal);
            part.mesh = std::move(cut);
            update_pose_mesh(part);
            result.objects.push_back(std::move(part));
            if (result.objects.size() > max_objects) throw Error("SceneLimit", "Too many pieces around this place. Use a smaller radius");
        }
    }
    if (result.objects.empty()) throw Error("Focus", "No visible geometry within the radius");
    return {std::move(result), {centre - radius, centre + radius}};
}
