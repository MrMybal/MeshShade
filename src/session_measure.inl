// SPDX-License-Identifier: GPL-3.0-or-later
// Sizes, volume and closure reported with every object, so an automated client can check its edit.
constexpr std::size_t automatic_measure_limit = 200'000; // Triangles. mesh.measure has no limit.

bool is_primitive(std::string_view source) {
    return source == "box" || source == "sphere" || source == "knot" || source == "plane" ||
        source == "cylinder" || source == "cone" || source == "torus";
}

bool seam_changed(const Object& object) {
    return !object.seamless && (object.source == "sphere" || object.source == "knot");
}

Json primitive_detail(int minimum, const char* description) {
    return {{"type", "integer"}, {"minimum", minimum}, {"maximum", primitive_detail_limit}, {"description", description}};
}

const Json group_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 256},
                        {"description", "Slash separated path, such as House/Roof."}};
std::string read_group(const Json& value) {
    if (!value.is_string()) throw Error("InvalidGroup", "Expected a group path");
    const auto& path = value.get_ref<const std::string&>();
    // 256 characters of up to four bytes.
    if (path.size() > 1024) throw Error("InvalidGroup", "The group path is too long");
    if ((!path.empty() && (path.front() == '/' || path.back() == '/')) || path.find("//") != path.npos)
        throw Error("InvalidGroup", "Use names separated by single slashes, such as House/Roof");
    return path;
}
bool in_group(const Object& object, std::string_view path) {
    return object.group.size() >= path.size() && std::string_view(object.group).substr(0, path.size()) == path &&
        (object.group.size() == path.size() || object.group[path.size()] == '/');
}

struct MeshBounds {
    vec3 low{}, high{};
    double area{};
    vec3 size() const { return high - low; }
};

// Meshes are immutable once shared. The weak pointer rejects a recycled address.
template<class Value, class Compute>
Value cached_measure(const std::shared_ptr<const Mesh>& mesh, Compute compute) {
    static std::mutex mutex;
    static std::map<const Mesh*, std::pair<std::weak_ptr<const Mesh>, Value>> values;
    {
        std::lock_guard lock(mutex);
        const auto found = values.find(mesh.get());
        if (found != values.end() && found->second.first.lock() == mesh) return found->second.second;
    }
    const Value value = compute(*mesh);
    std::lock_guard lock(mutex);
    if (values.size() >= 2048) std::erase_if(values, [](const auto& entry) { return entry.second.first.expired(); });
    if (values.size() < 4096) values[mesh.get()] = {mesh, value};
    return value;
}

MeshBounds mesh_bounds(const std::shared_ptr<const Mesh>& source) {
    return cached_measure<MeshBounds>(source, [](const Mesh& mesh) {
        MeshBounds result;
        if (mesh.indices.empty()) return result;
        result.low = result.high = mesh.vertices[mesh.indices[0]].position;
        for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
            const auto a = mesh.vertices[mesh.indices[i]].position, b = mesh.vertices[mesh.indices[i + 1]].position,
                       c = mesh.vertices[mesh.indices[i + 2]].position;
            result.low = glm::min(result.low, glm::min(a, glm::min(b, c)));
            result.high = glm::max(result.high, glm::max(a, glm::max(b, c)));
            result.area += glm::length(glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a))) / 2;
        }
        return result;
    });
}

ClosedReport mesh_closure(const std::shared_ptr<const Mesh>& mesh) {
    return cached_measure<ClosedReport>(mesh, [](const Mesh& value) { return measure_closed(value); });
}

struct WorldBounds { vec3 low{}, high{}; };
WorldBounds world_bounds(const Object& object) {
    const auto bounds = mesh_bounds(effective_mesh(object));
    const auto last = object.array_step * static_cast<float>(object.array_count - 1);
    return {object.position + bounds.low + glm::min(last, vec3(0)), object.position + bounds.high + glm::max(last, vec3(0))};
}

// Turn local defect samples into places to look at.
void locate_samples(const Object& object, Json& samples) {
    const auto locate = [&](Json& sample) {
        if (!sample.contains("position")) return;
        sample["world"] = array(object.position + local_to_object(object, vector(sample.at("position"))));
        if (!sample.contains("slot")) return;
        const auto slot = sample.at("slot").get<std::size_t>();
        if (slot < object.material_count() && !object.material_at(slot).name.empty()) sample["material"] = object.material_at(slot).name;
    };
    if (samples.is_array()) for (auto& sample : samples) locate(sample);
    else for (auto& list : samples) for (auto& sample : list) locate(sample);
}

// World metres. Area and volume cover one array copy.
Json measure_object(const Object& object, std::size_t limit) {
    const auto [low, high] = world_bounds(object);
    const auto& mesh = modified_mesh(object);
    Json out{{"size", array(high - low)}, {"min", array(low)}, {"max", array(high)},
             {"area", mesh_bounds(effective_mesh(object)).area}};
    if (mesh->indices.size() / 3 > limit) return out;
    const auto closure = mesh_closure(mesh);
    out["closed"] = closure.open_edges == 0;
    if (closure.open_edges) out["open_edges"] = closure.open_edges;
    else out["volume"] = closure.volume * object.scale.x * object.scale.y * object.scale.z;
    if (closure.components != 1) out["parts"] = closure.components;
    return out;
}
