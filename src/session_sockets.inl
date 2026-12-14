// SPDX-License-Identifier: GPL-3.0-or-later
// A socket's local +Z is the mating normal, +Y is the roll reference.
const Json socket_name{{"type","string"},{"minLength",1},{"maxLength",128}};
const Json socket_fields{{"name",socket_name},{"type",socket_name},{"position",vec_schema()},
    {"normal",vec_schema()},{"up",vec_schema()},{"polarity",{{"enum",{"neutral","plug","socket"}}}}};

glm::mat3 socket_basis(vec3 n, vec3 up) {
    if (glm::length(n)<1e-8f || glm::length(up)<1e-8f)
        throw Error("SocketFrame","Supply a nonzero normal and up vector");
    n=glm::normalize(n);
    auto right=glm::cross(glm::normalize(up),n);
    if (glm::length(right)<1e-5f) throw Error("SocketFrame","Choose an up vector perpendicular to the normal");
    right=glm::normalize(right);
    return {right,glm::cross(n,right),n};
}

// object_orientation() uses Rz * Ry * Rx. At a vertical X axis only
// the combined X/Z rotation is observable. Preserve it in Z and set X to 0.
vec3 socket_angles(const glm::mat3& r) {
    const auto horizontal=std::hypot(r[0].x,r[0].y);
    const auto y=std::atan2(-r[0].z,horizontal);
    if (horizontal<1e-4f) return glm::degrees(vec3(0,y,std::atan2(-r[1].x,r[1].y)));
    return glm::degrees(vec3(std::atan2(r[1].z,r[2].z),y,std::atan2(r[0].y,r[0].x)));
}

ModuleSocket read_socket(const Json& item) {
    cymcp::validate(item,arguments(socket_fields,{"name","type","position","normal","up"}));
    const auto frame=socket_basis(vector(item.at("normal")),vector(item.at("up")));
    return {item.at("name").get<std::string>(),item.at("type").get<std::string>(),
            item.value("polarity","neutral"),vector(item.at("position")),frame[2],frame[1]};
}

const ModuleSocket& socket_at(const Object& object,const Json& name) {
    const auto it=std::ranges::find(object.sockets,name.get<std::string>(),&ModuleSocket::name);
    if (it==object.sockets.end()) throw Error("SocketMissing","Socket not found on "+object.name);
    return *it;
}

glm::mat3 socket_frame(const Object& obj,const ModuleSocket& s) {
    // Surface normals transform with inverse transpose, tangents with scale.
    return glm::mat3_cast(object_orientation(obj.rotation))*socket_basis(s.normal/obj.scale,s.up*obj.scale);
}

Json socket_info(const Object& obj,const ModuleSocket& s,bool world) {
    Json result{{"name",s.name},{"type",s.type},{"polarity",s.polarity},{"position",array(s.position)},
                {"normal",array(s.normal)},{"up",array(s.up)}};
    if (world) {
        const auto basis=socket_frame(obj,s);
        result["world"]={{"position",array(obj.position+local_to_object(obj,s.position))},
                         {"normal",array(basis[2])},{"up",array(basis[1])}};
    }
    return result;
}
