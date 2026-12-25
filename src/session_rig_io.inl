// SPDX-License-Identifier: GPL-3.0-or-later

const Json bone_id_schema{{"type", "integer"}, {"minimum", 1}, {"maximum", 65535}};
const Json bone_parent_schema{{"type", "integer"}, {"minimum", 0}, {"maximum", 65535}};
const Json bone_name_schema{{"type", "string"}, {"minLength", 1}, {"maxLength", 63}};
const Json skin_row_schema{{"type", "array"}, {"maxItems", 16}, {"items", {{"type", "number"}}}};

std::shared_ptr<const std::vector<TransformKey>> read_track(const Json& values) {
    if (!values.is_array() || values.size() > animation_limit)
        throw Error("AnimationKey", "Invalid animation track");
    if (values.empty()) return {};
    auto keys = std::make_shared<std::vector<TransformKey>>();
    keys->reserve(values.size());
    for (const auto& key : values)
        keys->push_back({animation_integer(key.at("frame"), 1, animation_limit),
                         read_pose(key), interpolation(key.at("interpolation")), read_easing(key)});
    std::ranges::sort(*keys, {}, &TransformKey::frame);
    if (std::ranges::adjacent_find(*keys, {}, &TransformKey::frame) != keys->end())
        throw Error("AnimationKey", "Duplicate keyframe");
    return keys;
}

const Bone& find_bone(const Rig& rig, BoneId id) {
    const auto it = std::ranges::find(rig.bones, id, &Bone::id);
    if (it == rig.bones.end()) throw Error("BoneNotFound", "The selected bone does not exist");
    return *it;
}

Bone& find_bone(Rig& rig, BoneId id) {
    return const_cast<Bone&>(find_bone(std::as_const(rig), id));
}

void validate_bones(const Rig& rig) {
    if (rig.bones.empty() || rig.bones.size() > max_bones)
        throw Error("RigBones", "An armature must contain between 1 and 512 bones");
    std::map<BoneId, std::size_t> slots;
    std::map<std::string_view, BoneId> names;
    for (const auto& bone : rig.bones) {
        cymcp::validate(bone.name, bone_name_schema);
        if (bone.name.size() > 63 || bone.name.find('\0') != std::string::npos) throw Error("BoneName", "Invalid bone name");
        if (glm::length(bone.tail - bone.head) < .0001f)
            throw Error("BoneLength", "The head and tail of a bone must be different");
        if (!slots.emplace(bone.id, slots.size()).second || !names.emplace(bone.name, bone.id).second)
            throw Error("BoneName", "Each bone needs a unique ID and name");
    }
    // Visit each chain once, even for long facial hierarchies with shared ancestors.
    std::vector<unsigned char> state(rig.bones.size());
    const auto visit = [&](const auto& self, std::size_t i) -> void {
        if (state[i] == 2) return;
        if (state[i] == 1) throw Error("BoneCycle", "A bone cannot be an ancestor of itself");
        state[i] = 1;
        if (const auto parent = rig.bones[i].parent) {
            const auto it = slots.find(parent);
            if (it == slots.end()) throw Error("BoneNotFound", "The parent bone does not exist");
            self(self, it->second);
        }
        state[i] = 2;
    };
    for (std::size_t i = 0; i < state.size(); ++i) visit(visit, i);
}

Json describe_skin_row(const SkinWeights& row) {
    auto result = Json::array();
    for (const auto& influence : row) if (influence.weight > 0) {
        result.push_back(influence.bone);
        result.push_back(influence.weight);
    }
    return result;
}

SkinWeights read_skin_row(const Json& row, const Rig& rig) {
    if (!row.is_array() || row.size() > 16 || row.size() % 2)
        throw Error("SkinWeights", "Provide up to eight pairs of bone ID and weight");
    SkinWeights output{};
    if (row.empty()) return output;
    float sum = 0;
    for (std::size_t i = 0; i < row.size(); i += 2) {
        const auto id = static_cast<BoneId>(animation_integer(row[i], 1, 65535));
        find_bone(rig, id);
        if (std::ranges::find(output, id, &Influence::bone) != output.end())
            throw Error("SkinWeights", "Each bone may occur only once per vertex");
        const auto weight = number(row[i + 1], 0, 1);
        output[i / 2] = {id, weight};
        sum += weight;
    }
    if (sum < 1e-8f) throw Error("SkinWeights", "At least one weight must be positive");
    for (auto& influence : output) {
        if (influence.weight == 0) influence = {};
        else influence.weight /= sum;
    }
    return output;
}

Json describe_bone(const Bone& bone) {
    return {{"bone", bone.id}, {"parent", bone.parent}, {"name", bone.name}, {"head", array(bone.head)},
            {"tail", array(bone.tail)}, {"roll", bone.roll}, {"pose", describe_pose(bone.pose)}};
}

Json describe_rig(const Rig& rig, bool skin, BinaryWriter* file = nullptr) {
    Json result{{"bones", Json::array()}, {"bound", bool(rig.skin)}};
    if (rig.max_influences == 8) result["max_influences"] = 8;
    for (const auto& bone : rig.bones) {
        auto value = describe_bone(bone);
        if (bone.keys) {
            value["keys"] = Json::array();
            for (const auto& key : *bone.keys) value["keys"].push_back(describe_key(key));
        }
        result["bones"].push_back(std::move(value));
    }
    if (skin && rig.skin && file) result["weights"] = pack(*file, [&] { write_skin(*file, *rig.skin); });
    else if (skin && rig.skin) {
        auto weights = Json::array();
        weights.get_ref<Json::array_t&>().reserve(rig.skin->size());
        for (const auto& row : *rig.skin) weights.push_back(describe_skin_row(row));
        result["weights"] = std::move(weights);
    }
    return result;
}

std::shared_ptr<const Rig> read_rig(const Json& data, std::size_t vertices, BinaryReader* file = nullptr) {
    const auto& bones = data.at("bones");
    if (!bones.is_array() || bones.empty() || bones.size() > max_bones)
        throw Error("RigBones", "Invalid armature");
    auto rig = std::make_shared<Rig>();
    for (const auto& item : bones) {
        Bone bone;
        bone.id = static_cast<BoneId>(animation_integer(item.at("bone"), 1, 65535));
        bone.parent = static_cast<BoneId>(animation_integer(item.at("parent"), 0, 65535));
        bone.name = item.at("name").get<std::string>();
        bone.head = vector(item.at("head"));
        bone.tail = vector(item.at("tail"));
        bone.roll = number(item.value("roll", 0.f), -36000, 36000);
        bone.pose = read_pose(item.value("pose", empty));
        if (item.contains("keys")) bone.keys = read_track(item.at("keys"));
        rig->next_id = std::max(rig->next_id, bone.id + 1);
        rig->bones.push_back(std::move(bone));
    }
    validate_bones(*rig);
    if (data.contains("max_influences")) {
        cymcp::validate(data.at("max_influences"), Json{{"enum", {4, 8}}});
        rig->max_influences = data.at("max_influences").get<unsigned>();
    }
    if (data.contains("weights")) {
        const auto& weights = data.at("weights");
        if (is_packed(weights)) {
            std::vector<BoneId> ids;
            for (const auto& bone : rig->bones) ids.push_back(bone.id);
            rig->skin = std::make_shared<std::vector<SkinWeights>>(read_skin(unpack(weights, file), ids, vertices));
            return rig;
        }
        if (!weights.is_array() || weights.size() != vertices)
            throw Error("SkinWeights", "The weight count must match the rest mesh");
        auto skin = std::make_shared<std::vector<SkinWeights>>();
        skin->reserve(vertices);
        for (const auto& row : weights) {
            skin->push_back(read_skin_row(row, *rig));
            if (row.size() > 8) rig->max_influences = 8;
        }
        rig->skin = std::move(skin);
    }
    return rig;
}
