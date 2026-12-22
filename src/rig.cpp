// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/rig.hpp"
#include "meshshade/surface.hpp"
#include "weld.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

namespace meshshade {
namespace {
using glm::vec3;
using glm::mat4;

mat4 pose_matrix(const ObjectPose& pose) {
    return glm::translate(mat4(1), pose.position) * glm::mat4_cast(object_orientation(pose.rotation)) *
           glm::scale(mat4(1), pose.scale);
}

float segment_distance(vec3 point, const Bone& bone) {
    const auto segment = bone.tail - bone.head;
    const auto along = std::clamp(glm::dot(point - bone.head, segment) / glm::dot(segment, segment), .04f, .96f);
    const auto displacement = point - (bone.head + along * segment);
    return glm::dot(displacement, displacement);
}
}

glm::mat4 bone_rest(const Bone& bone) {
    const auto direction = glm::normalize(bone.tail - bone.head);
    const vec3 up = std::abs(direction.z) < .95f ? vec3(0, 0, 1) : vec3(1, 0, 0);
    const auto right = glm::normalize(glm::cross(direction, up));
    const auto roll = glm::angleAxis(glm::radians(bone.roll), direction);
    return mat4(glm::vec4(roll * right, 0), glm::vec4(direction, 0),
                glm::vec4(roll * glm::cross(right, direction), 0), glm::vec4(bone.head, 1));
}

std::vector<JointTransform> evaluate_rig(const Rig& rig, int frame) {
    std::vector<JointTransform> out(rig.bones.size());
    std::vector<unsigned char> ready(rig.bones.size());
    std::unordered_map<BoneId, std::size_t> slots;
    for (std::size_t i = 0; i < rig.bones.size(); ++i) slots.emplace(rig.bones[i].id, i);
    const auto evaluate = [&](const auto& self, std::size_t index) -> void {
        if (ready[index]) return;
        const auto& bone = rig.bones[index];
        auto& result = out[index];
        result.rest = bone_rest(bone);
        result.pose = result.rest * pose_matrix(evaluate_track(bone.pose,
            bone.keys ? std::span<const TransformKey>(*bone.keys) : std::span<const TransformKey>{}, frame));
        if (bone.parent) {
            const auto parent = slots.at(bone.parent);
            self(self, parent);
            result.pose = out[parent].pose * glm::affineInverse(out[parent].rest) * result.pose;
        }
        ready[index] = 1;
    };
    for (std::size_t i = 0; i < out.size(); ++i) evaluate(evaluate, i);
    return out;
}

IkSolution solve_ik(Rig rig, BoneId tip, vec3 target, int frame, int links, int iterations, float tolerance) {
    for (auto& joint : rig.bones) {
        if (!joint.keys) continue;
        joint.pose = evaluate_track(joint.pose, *joint.keys, frame);
        joint.keys.reset();
    }
    std::vector<std::size_t> chain;
    while (tip && static_cast<int>(chain.size()) < links) {
        const auto joint = std::ranges::find(rig.bones, tip, &Bone::id);
        if (joint == rig.bones.end()) throw std::invalid_argument("Invalid IK chain");
        chain.push_back(static_cast<std::size_t>(joint - rig.bones.begin()));
        tip = joint->parent;
    }
    if (chain.empty()) throw std::invalid_argument("IK requires a tip bone");
    const auto end = chain.front();
    const auto length = glm::length(rig.bones[end].tail - rig.bones[end].head);
    auto matrices = evaluate_rig(rig, 0);
    auto point = vec3(matrices[end].pose * glm::vec4(0, length, 0, 1));
    for (int step = 0; step < iterations && glm::length(point - target) > tolerance; ++step) {
        bool moved = false;
        for (const auto index : chain) {
            auto& joint = rig.bones[index];
            const auto origin = matrices[index].pose * glm::affineInverse(pose_matrix(joint.pose));
            const auto to_joint = glm::affineInverse(origin);
            const auto from = vec3(to_joint * glm::vec4(point, 1)) - joint.pose.position;
            const auto to = vec3(to_joint * glm::vec4(target, 1)) - joint.pose.position;
            if (glm::dot(from, from) < 1e-12f || glm::dot(to, to) < 1e-12f) continue;
            const auto a = glm::normalize(from), b = glm::normalize(to);
            const auto alignment = std::clamp(glm::dot(a, b), -1.f, 1.f);
            auto axis = glm::cross(a, b);
            const auto sine = glm::length(axis);
            if (sine < 1e-7f) {
                if (alignment > 0) continue;
                const auto up = std::abs(a.z) < .95f ? vec3(0, 0, 1) : vec3(1, 0, 0);
                axis = glm::cross(a, up);
            }
            const auto delta = glm::angleAxis(std::atan2(sine, alignment), glm::normalize(axis));
            joint.pose.rotation = glm::degrees(glm::eulerAngles(delta * object_orientation(joint.pose.rotation)));
            matrices = evaluate_rig(rig, 0);
            point = vec3(matrices[end].pose * glm::vec4(0, length, 0, 1));
            moved = true;
            if (glm::length(point - target) <= tolerance) break;
        }
        if (!moved) break;
    }
    IkSolution result;
    result.tip = point;
    result.error = glm::length(point - target);
    for (const auto index : chain) result.poses.emplace_back(rig.bones[index].id, rig.bones[index].pose);
    return result;
}

std::vector<SkinWeights> bind_skin(const Mesh& mesh, const Rig& rig, float falloff) {
    if (rig.max_influences != 4 && rig.max_influences != 8) throw std::invalid_argument("Expected 4 or 8 influences");
    std::vector<SkinWeights> result(mesh.vertices.size());
    if (rig.bones.empty()) return result;
    float length = 0;
    for (const auto& bone : rig.bones) length += glm::length(bone.tail - bone.head);
    const float smoothing = std::max(1e-8f, std::pow(length * .05f / static_cast<float>(rig.bones.size()), 2.f));
    for (std::size_t vertex = 0; vertex < mesh.vertices.size(); ++vertex) {
        auto& weights = result[vertex];
        std::array<float, 8> storage;
        std::span<float> distances(storage.data(), rig.max_influences);
        std::ranges::fill(distances, std::numeric_limits<float>::infinity());
        for (const auto& bone : rig.bones) {
            const float distance = segment_distance(mesh.vertices[vertex].position, bone);
            const auto farther = std::ranges::upper_bound(distances, distance);
            if (farther == distances.end()) continue;
            const auto slot = static_cast<std::size_t>(farther - distances.begin());
            for (std::size_t i = distances.size() - 1; i > slot; --i) {
                distances[i] = distances[i - 1];
                weights[i] = weights[i - 1];
            }
            distances[slot] = distance;
            weights[slot].bone = bone.id;
        }
        float sum = 0;
        for (std::size_t i = 0; i < weights.size() && weights[i].bone; ++i) {
            weights[i].weight = std::pow((distances[0] + smoothing) / (distances[i] + smoothing), falloff);
            if (weights[i].weight < 1e-6f) weights[i] = {};
            sum += weights[i].weight;
        }
        for (std::size_t i = 0; i < distances.size(); ++i) weights[i].weight /= sum;
    }
    return result;
}

std::vector<SkinWeights> transfer_skin(const Mesh& before, const Mesh& after, std::span<const SkinWeights> skin,
                                       const SkinTransferOptions& options) {
    if (skin.size() != before.vertices.size() || before.indices.empty() ||
        (options.max_influences != 4 && options.max_influences != 8) ||
        !(options.max_distance >= 0) || !(std::abs(options.min_normal_dot) <= 1) ||
        !(options.smoothing_strength >= 0 && options.smoothing_strength <= 1))
        throw std::invalid_argument("Invalid skin transfer source or options");

    // The tree is queried synchronously and never outlives the source mesh.
    const MeshSurface surface(std::shared_ptr<const Mesh>(&before, [](const Mesh*) {}));
    std::vector<SkinWeights> result(after.vertices.size());
    std::vector<Influence> combined;
    combined.reserve(24);
    const auto accumulate = [&](const SkinWeights& row, float scale) {
        if (scale <= 0) return;
        for (auto [bone, weight] : row) {
            if (!bone || weight <= 0) continue;
            const auto prior = std::ranges::find(combined, bone, &Influence::bone);
            if (prior == combined.end()) combined.push_back({bone, scale * weight});
            else prior->weight += scale * weight;
        }
    };
    const auto normalize = [&] {
        SkinWeights row{};
        const auto count = std::min<std::size_t>(options.max_influences, combined.size());
        std::partial_sort(combined.begin(), combined.begin() + count, combined.end(), [](Influence a, Influence b) {
            return a.weight == b.weight ? a.bone < b.bone : a.weight > b.weight;
        });
        double total = 0;
        for (std::size_t i = 0; i < count; ++i) total += combined[i].weight;
        float sum = 0;
        for (std::size_t i = 0; i < count && sum < 1.f; ++i) {
            const float weight = i + 1 == count ? 1.f - sum :
                std::min(1.f - sum, static_cast<float>(combined[i].weight / total));
            row[i] = {combined[i].bone, weight};
            sum += weight;
        }
        combined.clear();
        return row; // Preserve explicitly unbound regions of partially painted meshes.
    };
    for (std::size_t i = 0; i < after.vertices.size(); ++i) {
        const auto& vertex = after.vertices[i];
        const auto hit = surface.nearest(vertex.position, options.max_distance, vertex.normal, options.min_normal_dot);
        if (!hit) throw std::invalid_argument("No eligible source triangle for vertex " + std::to_string(i));
        for (int k = 0; k < 3; ++k)
            accumulate(skin[before.indices[3 * hit->triangle + k]], hit->weights[k]);
        result[i] = normalize();
    }
    if (!options.smoothing_iterations || !options.smoothing_strength) return result;
    // Split corners share one ring and one value, so smoothing cannot open a seam.
    const auto points = coincident_vertices(after);
    std::vector<std::vector<std::uint32_t>> neighbors(result.size());
    for (const auto& face : mesh_faces(after)) {
        for (int i = 0; i < face.size; ++i) {
            const auto a = points[face.vertices[i]], b = points[face.vertices[(i + 1) % face.size]];
            if (a == b) continue;
            neighbors[a].push_back(b);
            neighbors[b].push_back(a);
        }
    }
    for (auto& ring : neighbors) {
        std::ranges::sort(ring);
        ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
    }
    auto next = result;
    for (unsigned pass = 0; pass < options.smoothing_iterations; ++pass) {
        for (std::size_t i = 0; i < result.size(); ++i) {
            if (neighbors[i].empty()) continue;
            accumulate(result[i], 1.f - options.smoothing_strength);
            const auto scale = options.smoothing_strength / static_cast<float>(neighbors[i].size());
            for (auto j : neighbors[i]) accumulate(result[j], scale);
            next[i] = normalize();
        }
        result.swap(next);
    }
    // Corners filtered to different surfaces keep their own weights where no smoothing applies.
    for (std::size_t i = 0; i < result.size(); ++i) if (!neighbors[points[i]].empty()) result[i] = result[points[i]];
    return result;
}

namespace {
// Swap the side markers of a bone name: arm.L, l_arm, armL, LArm, LeftArm.
std::string opposite_name(const std::string& name) {
    for (const auto& [left, right] : {std::pair<std::string_view, std::string_view>{"Left", "Right"}, {"left", "right"}, {"LEFT", "RIGHT"}}) {
        std::string result;
        for (std::size_t i = 0; i < name.size();) {
            const auto rest = std::string_view(name).substr(i);
            if (rest.starts_with(left)) { result += right; i += left.size(); }
            else if (rest.starts_with(right)) { result += left; i += right.size(); }
            else result += name[i++];
        }
        if (result != name) return result;
    }
    const auto is = [&](std::size_t i, int (*kind)(int)) { return i < name.size() && kind(static_cast<unsigned char>(name[i])); };
    auto result = name;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const auto found = std::string_view("LRlr").find(name[i]);
        if (found == std::string_view::npos) continue;
        const bool isolated = !is(i - 1, std::isalnum) && !is(i + 1, std::isalnum);
        const bool suffix = found < 2 && i && i + 1 == name.size() && !is(i - 1, std::isupper);
        const bool prefix = found < 2 && !i && is(1, std::isupper);
        if (isolated || suffix || prefix) result[i] = "RLrl"[found];
    }
    return result;
}
} // namespace

std::vector<SkinWeights> transfer_skin_copies(const Mesh& before, std::span<const glm::vec4> origins, const Rig& rig) {
    Mesh rest;
    rest.vertices.reserve(origins.size());
    for (const auto& origin : origins) rest.vertices.push_back({vec3(origin)});
    auto result = transfer_skin(before, rest, *rig.skin, {rig.max_influences});
    std::unordered_map<std::string_view, BoneId> names;
    for (const auto& bone : rig.bones) names.emplace(bone.name, bone.id);
    std::unordered_map<BoneId, BoneId> opposite;
    for (const auto& bone : rig.bones) {
        const auto found = names.find(opposite_name(bone.name));
        if (found != names.end() && found->second != bone.id) opposite.emplace(bone.id, found->second);
    }
    if (opposite.empty()) return result;
    for (std::size_t i = 0; i < origins.size(); ++i) {
        const float reflected = std::clamp(origins[i].w, 0.f, 1.f);
        if (reflected < 1e-4f) continue;
        // The border belongs to both halves and blends their bones evenly.
        std::array<Influence, 16> blend{};
        std::size_t count = 0;
        const auto add = [&](BoneId bone, float weight) {
            if (!bone || weight <= 0) return;
            const auto prior = std::find_if(blend.begin(), blend.begin() + count, [&](const Influence& v) { return v.bone == bone; });
            if (prior == blend.begin() + count) blend[count++] = {bone, weight};
            else prior->weight += weight;
        };
        for (const auto [bone, weight] : result[i]) {
            const auto other = opposite.find(bone);
            add(bone, weight * (1.f - reflected));
            add(other == opposite.end() ? bone : other->second, weight * reflected);
        }
        std::sort(blend.begin(), blend.begin() + count, [](Influence a, Influence b) {
            return a.weight == b.weight ? a.bone < b.bone : a.weight > b.weight;
        });
        count = std::min<std::size_t>(count, rig.max_influences);
        float sum = 0;
        for (std::size_t k = 0; k < count; ++k) sum += blend[k].weight;
        SkinWeights row{};
        for (std::size_t k = 0; k < count; ++k) row[k] = {blend[k].bone, blend[k].weight / sum};
        result[i] = row;
    }
    return result;
}

std::shared_ptr<const Mesh> deform_skin(const Mesh& mesh, const Rig& rig, int frame) {
    if (!rig.skin || rig.skin->size() != mesh.vertices.size()) return {};
    const bool edited = std::ranges::any_of(rig.bones, [frame](const Bone& bone) {
        return bone.pose != ObjectPose{} || (frame > 0 && bone.keys);
    });
    if (!edited) return {};
    const auto joints = evaluate_rig(rig, frame);
    struct PaletteEntry { mat4 transform; glm::mat3 normal; };
    std::vector<PaletteEntry> palette;
    std::unordered_map<BoneId, std::size_t> slots;
    palette.reserve(joints.size());
    for (std::size_t i = 0; i < joints.size(); ++i) {
        const auto transform = joints[i].pose * glm::affineInverse(joints[i].rest);
        slots.emplace(rig.bones[i].id, i);
        palette.push_back({transform, glm::inverseTranspose(glm::mat3(transform))});
    }
    auto output = std::make_shared<Mesh>(mesh);
    for (std::size_t i = 0; i < output->vertices.size(); ++i) {
        const auto& source = mesh.vertices[i];
        const auto& row = (*rig.skin)[i];
        const std::span<const Influence> active(row.data(), rig.max_influences == 8 ? 8 : 4);
        if (std::ranges::none_of(active, [](const Influence& item) { return item.weight > 0; })) continue;
        const glm::vec4 point(source.position, 1);
        vec3 position(0), normal(0);
        for (const auto& influence : active) {
            if (influence.weight <= 0) continue;
            const auto& entry = palette[slots.at(influence.bone)];
            position += vec3(entry.transform * point) * influence.weight;
            normal += entry.normal * source.normal * influence.weight;
        }
        output->vertices[i].position = position;
        output->vertices[i].normal = glm::dot(normal, normal) > 1e-12f ? glm::normalize(normal) : source.normal;
    }
    return output;
}

float skin_weight(const SkinWeights& vertex, BoneId bone) {
    const auto found = std::ranges::find(vertex, bone, &Influence::bone);
    return found == vertex.end() ? 0.f : found->weight;
}

void set_skin_weight(SkinWeights& vertex, BoneId bone, float target, BoneId fallback, unsigned max_influences) {
    auto selected = std::ranges::find(vertex, bone, &Influence::bone);
    if (selected == vertex.end()) {
        if (target == 0) return;
        selected = std::ranges::min_element(vertex.begin(), vertex.begin() + (max_influences == 8 ? 8 : 4),
                                            {}, &Influence::weight);
    }
    float remainder = 0;
    for (auto it = vertex.begin(); it != vertex.end(); ++it)
        if (it != selected) remainder += it->weight;
    if (remainder < 1e-8f) {
        vertex = {{{bone, fallback ? target : 1.f}, {fallback, fallback ? 1.f - target : 0.f}}};
    } else {
        for (auto it = vertex.begin(); it != vertex.end(); ++it)
            if (it != selected) it->weight = it->weight / remainder * (1.f - target);
        *selected = {bone, target};
    }
    for (auto& influence : vertex) if (influence.weight == 0) influence.bone = 0;
}

bool paint_skin(const Mesh& mesh, std::vector<SkinWeights>& skin, BoneId bone, BoneId fallback,
                std::span<const BrushDab> dabs, float radius, float strength, unsigned max_influences) {
    // A dab sequence is accumulated per vertex, yielding one consistent normalized edit.
    const float radius2 = radius * radius;
    bool changed = false;
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        float amount = 0;
        for (const auto& dab : dabs) {
            const auto delta = mesh.vertices[i].position - dab.center;
            const float influence = std::max(0.f, 1.f - glm::dot(delta, delta) / radius2);
            amount += influence * influence * dab.pressure;
        }
        if (amount == 0) continue;
        const auto before = skin_weight(skin[i], bone);
        const auto target = std::clamp(before + strength * amount, 0.f, 1.f);
        if (before == target) continue;
        if (target < before && !fallback) continue;
        set_skin_weight(skin[i], bone, target, fallback, max_influences);
        changed = true;
    }
    return changed;
}

} // namespace meshshade
