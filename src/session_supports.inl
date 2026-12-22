// SPDX-License-Identifier: GPL-3.0-or-later
// A support remembers where a part sits on another object, so it can follow the surface after an edit.
const Json support_schema = arguments({{"target", id_schema}, {"anchor", vec_schema()}, {"normal", vec_schema(-1, 1)},
    {"seat", vec_schema()}, {"axis", vec_schema(-1, 1)}, {"offset", numeric(-10000, 10000)},
    {"turn", {{"type", "array"}, {"minItems", 4}, {"maxItems", 4}, {"items", numeric(-1, 1)}}}, {"align", {{"type", "boolean"}}}},
    {"target", "anchor", "normal", "seat", "axis", "offset", "turn"});

Json describe_support(const Support& s) {
    return {{"target", s.target}, {"anchor", array(s.anchor)}, {"normal", array(s.normal)}, {"seat", array(s.seat)},
            {"axis", array(s.axis)}, {"offset", s.offset}, {"align", s.align}, {"turn", {s.turn.w, s.turn.x, s.turn.y, s.turn.z}}};
}

Support read_support(const Json& data) {
    cymcp::validate(data, support_schema);
    Support s;
    s.target = data.at("target").get<std::uint64_t>();
    s.anchor = vector(data.at("anchor"));
    s.normal = vector(data.at("normal"));
    s.seat = vector(data.at("seat"));
    s.axis = vector(data.at("axis"));
    s.offset = number(data.at("offset"), -10000, 10000);
    s.align = data.value("align", true);
    const auto& q = data.at("turn");
    s.turn = {q[0].get<float>(), q[1].get<float>(), q[2].get<float>(), q[3].get<float>()};
    if (glm::length(s.normal) < .5f || glm::length(s.axis) < .5f || glm::length(s.turn) < .5f)
        throw Error("Support", "Expected unit directions");
    return s;
}

// World frame of a support, from the pose of its target only.
struct SupportFrame { vec3 anchor, normal, seat, axis; };
SupportFrame support_frame(const Object& object, const Support& s, const Object& target) {
    return {target.position + local_to_object(target, s.anchor),
            glm::normalize(object_orientation(target.rotation) * (s.normal / target.scale)),
            object.position + local_to_object(object, s.seat),
            glm::normalize(object_orientation(object.rotation) * (s.axis / object.scale))};
}

// Look along the insertion direction first, which keeps the lateral placement.
std::optional<SurfacePoint> support_surface(const MeshSurface& surface, vec3 anchor, vec3 normal, float reach) {
    std::optional<SurfacePoint> best;
    const auto geometric = [&](const SurfacePoint& p) {
        const auto& mesh = *surface.mesh();
        const auto* at = mesh.indices.data() + std::size_t(p.triangle) * 3;
        const auto a = mesh.vertices[at[0]].position;
        return glm::cross(mesh.vertices[at[1]].position - a, mesh.vertices[at[2]].position - a);
    };
    for (const float sign : {1.f, -1.f}) {
        const float step = std::max(1e-5f, reach * 1e-3f);
        const auto hit = surface.ray(anchor - normal * (sign * step), normal * sign);
        if (!hit || hit->distance > reach + step || glm::dot(geometric(*hit), normal) <= 0) continue;
        auto point = *hit;
        point.distance = std::abs(point.distance - step);
        if (!best || point.distance < best->distance) best = point;
    }
    if (best) return best;
    return surface.nearest(anchor, reach, normal, .5f);
}

float support_reach(const Object& target) {
    return std::max(1e-3f, glm::length(mesh_bounds(effective_mesh(target)).size()) * .05f);
}

void place_on_support(Object& object, const Object& target, Support& s, const SurfacePoint& hit) {
    const auto normal = glm::normalize(hit.vertex.normal);
    if (s.align) {
        const auto axis = glm::normalize(object_orientation(object.rotation) * (s.axis / object.scale));
        const auto rest = glm::normalize(object_orientation(target.rotation) * s.turn);
        const auto before = glm::normalize(rest * (s.axis / object.scale));
        const auto rotation = glm::normalize(glm::quat(before, normal) * rest);
        // Leave an unchanged orientation untouched, its Euler angles may be written another way.
        if (glm::dot(axis, normal) < .9999999f || std::abs(glm::dot(rotation, object_orientation(object.rotation))) < .9999999f) {
            if (object.design) throw Error("Support", "Bake " + object.name + " to a mesh, or use align=false");
            object.rotation = socket_angles(glm::mat3_cast(rotation));
        }
    }
    const auto seat = target.position + hit.vertex.position + normal * s.offset;
    object.position = vector(array(seat - local_to_object(object, s.seat)));
    s.anchor = object_to_local(target, hit.vertex.position);
    s.normal = glm::normalize((glm::conjugate(object_orientation(target.rotation)) * normal) * target.scale);
    s.turn = glm::normalize(glm::conjugate(object_orientation(target.rotation)) * object_orientation(object.rotation));
}

// Compares a part with the present surface of its support, without moving it.
Json check_support(const Scene& scene, const Object& object, const MeshSurface* surface, double tolerance) {
    const auto& s = *object.support;
    Json out{{"id", object.id}, {"name", object.name}, {"target", s.target}, {"ok", false}};
    const auto target = std::ranges::find(scene.objects, s.target, &Object::id);
    if (target == scene.objects.end() || !surface) { out["reason"] = "missing_target"; return out; }
    const auto frame = support_frame(object, s, *target);
    out["position"] = array(frame.seat);
    const auto hit = support_surface(*surface, frame.seat - target->position - (s.align ? frame.axis : frame.normal) * s.offset, frame.normal, support_reach(*target));
    if (!hit) { out["reason"] = "no_surface"; return out; }
    const auto normal = glm::normalize(hit->vertex.normal);
    // Positive above the recorded seat, negative when sunk too deep.
    const auto gap = glm::dot(frame.seat - target->position - hit->vertex.position, normal) - s.offset;
    const auto drift = glm::distance(target->position + hit->vertex.position, frame.anchor);
    const auto angle = glm::degrees(std::acos(std::clamp(glm::dot(frame.axis, normal), -1.f, 1.f)));
    out["gap_m"] = gap;
    out["drift_m"] = drift;
    if (s.align) out["angle_deg"] = angle;
    if (std::abs(gap) > tolerance) out["reason"] = gap > 0 ? "gap" : "sunk";
    else if (s.align && angle > 1.f) out["reason"] = "tilted";
    else if (drift > std::max(tolerance, 1e-4)) out["reason"] = "moved";
    else out["ok"] = true;
    return out;
}

std::map<std::uint64_t, std::unique_ptr<MeshSurface>> support_surfaces(const Scene& scene, const std::set<std::uint64_t>& targets) {
    std::map<std::uint64_t, std::unique_ptr<MeshSurface>> result;
    for (const auto& object : scene.objects)
        if (targets.contains(object.id) && !effective_mesh(object)->indices.empty())
            result[object.id] = std::make_unique<MeshSurface>(effective_mesh(object));
    return result;
}
