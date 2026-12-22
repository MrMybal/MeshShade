// SPDX-License-Identifier: GPL-3.0-or-later
// Local-space polygon queries avoid transporting the mesh for a selection or reassignment.
const Json box_region = arguments({{"min", vec_schema()}, {"max", vec_schema()}}, {"min", "max"});
const Json sphere_region = arguments({{"center", vec_schema()}, {"radius", numeric(0, 100000)}}, {"center", "radius"});

struct Region {
    vec3 low{}, high{}, center{};
    float radius = 0;
    bool box, sphere;
    explicit Region(const Json& filter) : box(filter.contains("box")), sphere(filter.contains("sphere")) {
        if (box) {
            low = vector(filter.at("box").at("min"));
            high = vector(filter.at("box").at("max"));
            if (glm::any(glm::greaterThan(low, high))) throw Error("InvalidSelection", "Box min must not exceed max");
        }
        if (sphere) {
            center = vector(filter.at("sphere").at("center"));
            radius = filter.at("sphere").at("radius").get<float>();
        }
    }
    bool contains(vec3 p) const {
        // Points on the border count, with single-precision slack.
        const auto slack = 1e-5f * std::max({1e-3f, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
        return (!box || (glm::all(glm::greaterThanEqual(p, low - slack)) && glm::all(glm::lessThanEqual(p, high + slack)))) &&
            (!sphere || glm::distance(p, center) <= radius + slack);
    }
};

std::vector<std::uint32_t> select_vertices(const Object& obj, const Json& filter) {
    const auto& m = *obj.mesh;
    if (filter.empty()) throw Error("InvalidSelection", "Choose a box, a sphere, a normal or a slot");
    if (filter.contains("angle") && !filter.contains("normal"))
        throw Error("InvalidSelection", "Choose a nonzero normal before specifying an angle");
    const Region region(filter);
    std::vector<bool> allowed(m.vertices.size(), !filter.contains("slot"));
    if (filter.contains("slot")) {
        const auto slot = filter.at("slot").get<std::uint32_t>();
        if (slot >= obj.material_count()) throw Error("InvalidSelection", "Unknown source material slot");
        std::size_t cursor = 0;
        for (std::size_t face = 0; face < m.face_count(); ++face) {
            const auto end = cursor + m.face_width(face);
            for (; cursor < end; ++cursor) if (m.slot(face) == slot) allowed[m.indices[cursor]] = true;
        }
    }
    vec3 axis{};
    if (filter.contains("normal")) {
        axis = vector(filter.at("normal"));
        if (glm::length(axis) < 1e-8f) throw Error("InvalidSelection", "Choose a nonzero normal");
        axis = glm::normalize(axis);
    }
    const auto limit = std::cos(glm::radians(filter.value("angle", 15.f))) - 1e-6f;
    std::vector<std::uint32_t> result;
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const auto& v = m.vertices[i];
        if (allowed[i] && region.contains(v.position) && (axis == vec3(0) || glm::dot(v.normal, axis) >= limit))
            result.push_back(static_cast<std::uint32_t>(i));
    }
    return result;
}

std::vector<std::uint32_t> select_faces(const Object& obj,const Json& filter) {
    const auto& m=*obj.mesh;
    const auto slot=filter.value("slot",0u);
    const bool match_slot=filter.contains("slot"), directional=filter.contains("normal");
    if (match_slot && slot>=obj.material_count()) throw Error("InvalidSelection","Unknown source material slot");
    const auto axis=vector(filter.value("normal",array(vec3(0,0,1))));
    if (glm::length(axis)<1e-8f || (!directional && filter.contains("angle")))
        throw Error("InvalidSelection","Choose a nonzero normal before specifying an angle");
    const auto n=glm::normalize(axis);
    const float limit=std::cos(glm::radians(filter.value("angle",15.f)));
    const float low=filter.value("min_area",0.f), high=filter.value("max_area",std::numeric_limits<float>::max());
    if (low>high) throw Error("InvalidSelection","Check the area range");
    const Region region(filter);
    std::vector<std::uint32_t> result;
    std::size_t cursor=0;
    for (std::size_t i=0;i<m.face_count();++i) {
        const auto start=cursor;
        cursor+=m.face_width(i);
        if (match_slot && m.slot(i)!=slot) continue;
        if (region.box || region.sphere) {
            vec3 centre{};
            for (auto k=start;k<cursor;++k) centre+=m.vertices[m.indices[k]].position;
            // A quad repeats its diagonal, so average the two opposite corners instead.
            centre=cursor-start==6 ? (m.vertices[m.indices[start]].position+m.vertices[m.indices[start+1]].position+
                m.vertices[m.indices[start+2]].position+m.vertices[m.indices[start+5]].position)*.25f : centre/3.f;
            if (!region.contains(centre)) continue;
        }
        if (directional || low>0 || filter.contains("max_area")) {
            vec3 normal{};
            float area=0;
            for (auto k=start;k<cursor;k+=3) {
                const auto a=m.vertices[m.indices[k]].position, b=m.vertices[m.indices[k+1]].position,
                           c=m.vertices[m.indices[k+2]].position;
                const auto cross=glm::cross(b-a,c-a);
                normal+=cross;
                area+=.5f*glm::length(cross);
            }
            if (area<low || area>high) continue;
            const float length=glm::length(normal);
            if (directional && (length<1.e-16f || glm::dot(normal,n)<(limit-1.e-6f)*length)) continue;
        }
        result.push_back(static_cast<std::uint32_t>(i));
    }
    return result;
}
