// SPDX-License-Identifier: GPL-3.0-or-later
// Raw files that the MeshShadeUpdate plugin writes back into a skeletal mesh. Same vertices, same order, centimetres.

namespace {
constexpr const char* unreal_update_format = "meshshade.unreal_update.v1";

struct UnrealBone {
    std::int32_t parent;
    float q[4], t[3], s[3];    // From the parent.
    float cq[4], ct[3], cs[3]; // From the root of the mesh.
};
struct UnrealMorphRow { std::int32_t vertex; vec3 move; };
struct UnrealHeadRow { vec3 before, after, normal; float valid; };
struct UnrealRestRow { float index, q[4], t[3]; };
static_assert(sizeof(UnrealBone) == 84 && sizeof(UnrealMorphRow) == 16 && sizeof(UnrealHeadRow) == 40 && sizeof(UnrealRestRow) == 32);

template<class Row>
std::vector<Row> read_rows(const std::filesystem::path& path) {
    BinaryReader file(path);
    if (file.size() % sizeof(Row)) file.fail();
    return file.rows<Row>(file.size() / sizeof(Row));
}

// A bone that moved keeps its axes. Its translation is written again in the axes of its parent.
std::vector<UnrealRestRow> moved_bones(const Rig& rig, const std::filesystem::path& source, std::size_t& missing) {
    const auto bones = read_rows<UnrealBone>(source / "bones.bin");
    std::ifstream file(source / "bones.txt");
    std::vector<std::string> names;
    for (std::string line; std::getline(file, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (!line.empty()) names.push_back(line);
    }
    if (names.size() != bones.size()) throw Error("UnrealUpdate", "bones.txt and bones.bin do not match");
    std::vector<glm::dvec3> place(bones.size());
    for (std::size_t i = 0; i < bones.size(); ++i) {
        place[i] = glm::dvec3(bones[i].ct[0], bones[i].ct[1], bones[i].ct[2]);
        const auto it = std::ranges::find(rig.bones, names[i].substr(0, 63), &Bone::name);
        if (it == rig.bones.end()) {
            ++missing;
            continue;
        }
        if (const auto head = 100. * glm::dvec3(it->head); glm::distance(head, place[i]) > 1e-3) place[i] = head;
    }
    if (missing == bones.size()) throw Error("UnrealUpdate", "The armature has none of the bones read from Unreal");
    std::vector<UnrealRestRow> rows;
    for (std::size_t i = 0; i < bones.size(); ++i) {
        const auto& bone = bones[i];
        auto local = place[i];
        if (bone.parent >= 0) {
            if (std::size_t(bone.parent) >= i) throw Error("UnrealUpdate", "bones.bin is not ordered from the root");
            const auto& up = bones[std::size_t(bone.parent)];
            local = glm::inverse(glm::normalize(glm::dquat(up.cq[3], up.cq[0], up.cq[1], up.cq[2]))) * (local - place[std::size_t(bone.parent)]);
            local /= glm::dvec3(up.cs[0], up.cs[1], up.cs[2]);
        }
        if (glm::distance(local, glm::dvec3(bone.t[0], bone.t[1], bone.t[2])) <= 1e-3) continue;
        rows.push_back({float(i), {bone.q[0], bone.q[1], bone.q[2], bone.q[3]}, {float(local.x), float(local.y), float(local.z)}});
    }
    return rows;
}

// Targets that Unreal holds. Any other target is part of the shape.
bool is_unreal_target(const MorphTarget& morph) { return morph.category == "FacsExpression" || morph.category == "FacsCorrective"; }
FacePoses unreal_poses(const Object& object) {
    auto names = Json::array();
    for (const auto& morph : object.morphs) if (is_unreal_target(morph)) names.push_back(morph.name);
    return FacePoses(object, &names);
}
} // namespace

void Session::register_unreal_update() {
    const Json flag{{"type","boolean"}};
    tools_.add({"mesh.export_unreal_update", "Write the shape and the expressions of id for a skeletal mesh that already exists in Unreal, with the MeshShadeUpdate plugin. "
        "Vertices keep their number and order. Skin weights, materials and hair are never written. Give source, the folder read from Unreal, or reference, the head as it was read. "
        "Unreal refuses the update when its mesh is not at the before position.",
        arguments({{"id",id_schema},{"path",path_schema},
            {"source",path_schema},{"reference",id_schema},
            {"names",{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",morph_name_schema},{"description","Default every FacsExpression and FacsCorrective target."}}},
            {"max_move_cm",numeric(.001f,10000)},{"max_morph_cm",numeric(.001f,10000)},
            {"replace",{{"type","boolean"},{"description","Write again in a folder made by this tool."}}}}, {"id","path"}),
        {{"type","object"}}, false, [this](const Json& p, const cymcp::CallContext& context) {
            const auto scene = snapshot();
            const auto& object = find_object(scene, p);
            const auto& cancellation = context.cancellation;
            if (object.instance_of || object.decal || object.design || object.modifiers) throw Error("UnrealUpdate", "Use an independent, baked mesh");
            if (p.contains("source") == p.contains("reference")) throw Error("UnrealUpdate", "Give either source or reference");
            const auto& mesh = *object.mesh;
            const auto n = mesh.vertices.size();
            const double move_limit = p.value("max_move_cm", 12.), morph_limit = p.value("max_morph_cm", 8.);

            // Where Unreal has its vertices, and what its targets move.
            std::vector<vec3> before(n);
            std::vector<unsigned char> zone(n);
            bool known = false;
            const Object* reference = nullptr;
            std::filesystem::path source;
            if (p.contains("source")) {
                source = path_of(p.at("source"));
                before = read_rows<vec3>(source / "xyz.f32");
                if (before.size() != n) throw Error("UnrealUpdate", "The mesh read from Unreal has " + std::to_string(before.size()) + " vertices and this one " + std::to_string(n));
                if (std::filesystem::exists(source / "tri.i32") && read_rows<std::uint32_t>(source / "tri.i32") != mesh.indices)
                    throw Error("UnrealUpdate", "The triangles are not those of the mesh read from Unreal");
                if (std::filesystem::is_directory(source / "Morphs")) for (const auto& entry : std::filesystem::directory_iterator(source / "Morphs"))
                    if (entry.path().extension() == ".morph") {
                        known = true;
                        for (const auto& row : read_rows<UnrealMorphRow>(entry.path())) {
                            if (row.vertex < 0 || std::size_t(row.vertex) >= n) throw Error("UnrealUpdate", "A target read from Unreal has other vertices");
                            zone[std::size_t(row.vertex)] = 1;
                        }
                    }
            } else {
                reference = &find_object(scene, Json{{"id",p.at("reference")}});
                if (!same_topology(mesh, *reference->mesh)) throw Error("UnrealUpdate", "The reference needs the same vertex and polygon order");
                const auto start = unreal_poses(*reference);
                for (std::size_t i = 0; i < n; ++i) before[i] = 100.f * start.rest[i];
                for (const auto* expression : start.expressions) {
                    known = true;
                    for (const auto& d : *expression->deltas) if (d.position != vec3(0)) zone[d.vertex] = 1;
                }
            }

            const auto poses = unreal_poses(object);
            std::vector<UnrealHeadRow> rows(n);
            Mesh old = poses.mesh, now = poses.mesh;
            double most = 0;
            std::size_t moved = 0;
            for (std::size_t i = 0; i < n; ++i) {
                auto& row = rows[i];
                row.before = row.after = before[i];
                const vec3 after = 100.f * poses.rest[i];
                // Metres and centimetres round differently. What did not move keeps its exact place.
                const auto place = glm::abs(before[i]);
                if (glm::any(glm::greaterThan(glm::abs(after - before[i]), glm::max(vec3(2e-5f), 3e-7f * place)))) {
                    row.after = after;
                    ++moved;
                    most = std::max(most, glm::distance(glm::dvec3(after), glm::dvec3(before[i])));
                }
                old.vertices[i].position = row.before * .01f;
                now.vertices[i].position = row.after * .01f;
            }
            if (!(most <= move_limit)) throw Error("UnrealUpdate", "A vertex moves by " + std::to_string(most) + " cm. Check that the source is this head, or raise max_move_cm");
            calculate_normals(old);
            calculate_normals(now);
            // Unreal turns its triangles the other way. Its own normals tell when they are there.
            float way = -1;
            if (!source.empty() && std::filesystem::exists(source / "norm.f32")) {
                const auto normals = read_rows<vec3>(source / "norm.f32");
                double agree = 0;
                if (normals.size() == n) for (std::size_t i = 0; i < n; ++i) agree += glm::dot(old.vertices[i].normal, normals[i]);
                if (agree > 0) way = 1;
            }
            std::size_t shaded = 0;
            for (std::size_t i = 0; i < n; ++i) {
                if (rows[i].before == rows[i].after && glm::distance(old.vertices[i].normal, now.vertices[i].normal) < 1e-4f) continue;
                rows[i].normal = way * now.vertices[i].normal;
                rows[i].valid = 1;
                ++shaded;
            }
            cancellation.check();

            std::vector<const MorphTarget*> targets;
            if (p.contains("names")) for (const auto& name : p.at("names")) {
                const auto it = std::ranges::find(object.morphs, name.get_ref<const std::string&>(), &MorphTarget::name);
                if (it == object.morphs.end()) throw Error("Morph", "Unknown target: " + name.get<std::string>());
                targets.push_back(&*it);
            } else for (const auto& morph : object.morphs) if (is_unreal_target(morph)) targets.push_back(&morph);
            auto written = Json::array();
            double most_morph = 0;
            for (const auto* target : targets) {
                if (target->name.find_first_of("<>:\"/\\|?*") != std::string::npos) throw Error("UnrealUpdate", "This target name cannot be a file: " + target->name);
                double own = 0;
                for (const auto& d : *target->deltas) if (d.position != vec3(0)) {
                    zone[d.vertex] = 1;
                    own = std::max(own, 100. * glm::length(glm::dvec3(d.position)));
                }
                if (!(own <= morph_limit)) throw Error("UnrealUpdate", target->name + " moves a vertex by " + std::to_string(own) + " cm. Correct it, or raise max_morph_cm");
                most_morph = std::max(most_morph, own);
                written.push_back(target->name);
            }
            std::vector<UnrealRestRow> pose;
            std::size_t missing = 0;
            if (!source.empty() && object.rig && std::filesystem::exists(source / "bones.bin")) pose = moved_bones(*object.rig, source, missing);
            else if (reference && object.rig && reference->rig) for (const auto& bone : object.rig->bones) {
                const auto it = std::ranges::find(reference->rig->bones, bone.name, &Bone::name);
                if (it != reference->rig->bones.end() && glm::distance(it->head, bone.head) > 1e-5f)
                    throw Error("UnrealUpdate", "The bones moved. Give source, the folder read from Unreal, which holds their axes");
            }

            const auto folder = std::filesystem::absolute(path_of(p.at("path")));
            if (std::filesystem::exists(folder) && !std::filesystem::is_empty(folder)) {
                const auto mark = folder / "update.json";
                std::ifstream file(mark);
                const std::string text(std::istreambuf_iterator<char>(file), {});
                file.close();
                if (!p.value("replace",false) || text.find(unreal_update_format) == text.npos)
                    throw Error("UnrealUpdate", "Choose an empty folder, or pass replace=true for a folder made by this tool");
                std::filesystem::remove(mark);
                std::filesystem::remove(folder / "bones.f32");
                std::vector<std::filesystem::path> stale;
                for (const auto& entry : std::filesystem::directory_iterator(folder)) if (entry.path().extension() == ".morph") stale.push_back(entry.path());
                for (const auto& path : stale) std::filesystem::remove(path);
            }
            std::filesystem::create_directories(folder);
            const auto store = [&](const std::filesystem::path& name, const auto& data) {
                cancellation.check();
                BinaryWriter file(folder / name);
                file.bytes(data.data(), data.size() * sizeof(data[0]));
                file.commit();
            };
            store("head.f32", rows);
            store("zone.u8", zone);
            if (!pose.empty()) store("bones.f32", pose);
            for (const auto* target : targets) {
                std::vector<UnrealMorphRow> own;
                for (const auto& d : *target->deltas) if (d.position != vec3(0)) own.push_back({std::int32_t(d.vertex), 100.f * d.position});
                store(path_of(Json(target->name + ".morph")), own);
            }
            Json report{{"format",unreal_update_format},{"vertices",n},{"moved",moved},{"max_move_cm",most},{"normals",shaded},{"zone",std::ranges::count(zone, 1)},
                {"expressions",std::move(written)},{"max_morph_cm",most_morph},{"moved_bones",pose.size()}};
            // Displacements of Unreal outside this zone would stay.
            if (!known) report["old_expressions"] = "unknown";
            // They stay where Unreal has them.
            if (missing) report["missing_bones"] = missing;
            // Written last: Unreal refuses a folder without it.
            const auto text = report.dump(1);
            store("update.json", text);
            report["path"] = cymcp::path_utf8(folder);
            return report;
        }, {}});
}
