// SPDX-License-Identifier: GPL-3.0-or-later
// Local-space polygon queries avoid transporting the mesh for a selection or reassignment.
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
    std::vector<std::uint32_t> result;
    std::size_t cursor=0;
    for (std::size_t i=0;i<m.face_count();++i) {
        const auto start=cursor;
        cursor+=m.face_width(i);
        if (match_slot && m.slot(i)!=slot) continue;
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
