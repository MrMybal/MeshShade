// SPDX-License-Identifier: GPL-3.0-or-later

const Json cage_index_schema{{"type", "integer"}, {"minimum", 0}, {"maximum", retopo_limit - 1}};
const Json cage_offset_schema = numeric(-10, 10);
const Json cage_name_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 128}};

Json describe_cage_point(const Vertex& point) {
    return {{"position", array(point.position)}, {"normal", array(point.normal)}, {"uv", {point.uv.x, point.uv.y}}};
}

Json describe_retopology(const Retopology& draft, bool geometry) {
    Json result{{"target", draft.target}, {"name", draft.name}, {"offset", draft.offset}};
    if (geometry) {
        auto points = Json::array(), faces = Json::array();
        for (const auto& point : draft.points) points.push_back(describe_cage_point(point));
        for (const auto& face : draft.faces)
            faces.push_back(std::vector<std::uint32_t>(face.vertices.begin(), face.vertices.begin() + face.size));
        result["points"] = std::move(points);
        result["faces"] = std::move(faces);
    } else {
        result["points"] = draft.points.size();
        result["faces"] = draft.faces.size();
    }
    return result;
}

MeshFace cage_face(const Json& data) {
    if (!data.is_array() || data.size() < 3 || data.size() > 4)
        throw Error("RetopoFace", "Choose three or four points");
    MeshFace face;
    face.size = static_cast<std::uint8_t>(data.size());
    for (std::size_t i = 0; i < data.size(); ++i) {
        cymcp::validate(data[i], cage_index_schema);
        face.vertices[i] = data[i].get<std::uint32_t>();
    }
    return face;
}

std::shared_ptr<const Retopology> read_retopology(const Json& data, const std::vector<Object>& objects) {
    auto draft = std::make_shared<Retopology>();
    cymcp::validate(data.at("target"), id_schema);
    cymcp::validate(data.at("name"), cage_name_schema);
    draft->target = data.at("target").get<std::uint64_t>();
    draft->name = data.at("name").get<std::string>();
    draft->offset = number(data.at("offset"), -10, 10);
    if (std::ranges::find(objects, draft->target, &Object::id) == objects.end())
        throw Error("RetopoTarget", "The retopology target is missing");
    const auto& points = data.at("points");
    const auto& faces = data.at("faces");
    if (!points.is_array() || !faces.is_array() || points.size() > retopo_limit || faces.size() > retopo_limit)
        throw Error("RetopoLimit", "Invalid retopology cage");
    for (const auto& point : points) {
        auto position = vector(point.at("position"));
        auto normal = vector(point.at("normal"), -1.000001f, 1.000001f);
        if (glm::dot(normal, normal) < 1e-10f) throw Error("RetopoNormal", "Cage point needs a normal");
        const auto& uv = point.at("uv");
        if (!uv.is_array() || uv.size() != 2) throw Error("RetopoUV", "Invalid cage UV");
        draft->points.push_back({position, glm::normalize(normal),
            {number(uv[0], -100000.f, 100000.f), number(uv[1], -100000.f, 100000.f)}});
    }
    for (const auto& face : faces) draft->faces.push_back(cage_face(face));
    check_retopology(*draft);
    return draft;
}
