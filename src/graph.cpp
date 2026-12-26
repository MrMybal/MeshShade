// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/graph.hpp"
#include "graph_operators.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <cmath>
#include <map>
#include <set>

namespace meshshade {
namespace {
using cymcp::Error;
using cymcp::Json;
using NodeId = std::uint32_t;

constexpr GraphOperator operators[]{
    {"primitive", "Primitive", 0, R"({"type":"box","dimensions":[1,1,1]})"},
    {"transform", "Transform", 1, R"({"offset":[0,0,0],"rotation":[0,0,0],"scale":[1,1,1]})"},
    {"array", "Linear array", 1, R"({"count":3,"step":[1.5,0,0]})"},
    {"merge", "Merge", 2, "{}"}, {"subdivide", "Subdivide", 1, "{}"},
    {"grid", "Grid", 0, R"({"width":4.0,"height":4.0,"rows":16,"columns":16})"},
    {"radial_array", "Radial array", 1, R"({"count":12,"radius":2.0,"sweep_degrees":360.0,"rotate_copies":true})"},
    {"noise_displace", "Noise displacement", 1, R"({"amplitude":0.24,"frequency":1.5,"octaves":3,"seed":1})"},
    {"twist", "Twist", 1, R"({"axis":"z","degrees_per_metre":70.0})"},
    {"mirror", "Mirror", 1, R"({"axis":"z","offset":0.0,"keep_original":true})"},
    {"scatter", "Surface scatter", 2,
     R"({"count":32,"seed":1,"min_scale":0.8,"max_scale":1.2,"align_normal":true,"random_rotation":true})"},
};

const GraphOperator& operation(std::string_view name) {
    for (const auto& candidate : operators) if (name == candidate.name) return candidate;
    throw Error("InvalidGraph", "Unknown geometry operator " + std::string(name));
}

NodeId node_id(const Json& value) {
    if (!value.is_number_integer() || value.get<std::uint64_t>() > 100000000 || value == 0)
        throw Error("InvalidGraph", "Node IDs must be positive integers");
    return value.get<NodeId>();
}

struct Evaluator {
    std::map<NodeId, const Json*> nodes;
    std::map<NodeId, std::shared_ptr<const Mesh>> cache;
    std::set<NodeId> pending;
    cymcp::Cancellation cancellation;
    std::size_t vertices{}, indices{};

    std::shared_ptr<const Mesh> get(NodeId id) {
        using namespace procedural;
        cancellation.check();
        if (const auto hit = cache.find(id); hit != cache.end()) return hit->second;
        const auto found = nodes.find(id);
        if (found == nodes.end()) throw Error("InvalidGraph", "Node input does not exist");
        if (!pending.insert(id).second) throw Error("GraphCycle", "Procedural graph contains a cycle");
        const auto& node = *found->second;
        const auto kind = node.at("op").get<std::string>();
        const auto inputs = node.value("inputs", Json::array());
        const auto parameters = node.value("params", Json::object());
        if (!inputs.is_array() || !parameters.is_object())
            throw Error("InvalidGraph", "Expected an input list and a parameter object");
        const auto required = operation(kind).inputs;
        if (inputs.size() != required) throw Error("InvalidGraph", "Node has the wrong number of input sockets");
        auto out = std::make_shared<Mesh>();
        if (kind == "grid") {
            *out = grid(parameters);
        } else if (kind == "primitive") {
            const auto dimensions = graph_vector(parameters.value("dimensions", Json::array({1, 1, 1})));
            if (dimensions.x <= 0 || dimensions.y <= 0 || dimensions.z <= 0)
                throw Error("InvalidGraph", "Primitive dimensions must be positive");
            const auto type = parameters.value("type", std::string("box"));
            const auto segments = parameters.value("segments", 0), rings = parameters.value("rings", 0);
            if (segments < 0 || rings < 0) throw Error("InvalidGraph", "Primitive detail must be positive");
            try {
                *out = make_primitive({type, dimensions, static_cast<unsigned>(segments), static_cast<unsigned>(rings)});
            } catch (const std::invalid_argument& e) { throw Error("InvalidGraph", e.what()); }
        } else {
            const auto input = get(node_id(inputs[0]));
            if (kind == "transform") {
                *out = *input;
                const auto offset = graph_vector(parameters.value("offset", Json::array({0, 0, 0})));
                const auto scale = graph_vector(parameters.value("scale", Json::array({1, 1, 1})));
                const auto angles = graph_vector(parameters.value("rotation", Json::array({0, 0, 0})));
                if (scale.x <= 0 || scale.y <= 0 || scale.z <= 0)
                    throw Error("InvalidGraph", "Scale must be positive");
                auto model = glm::translate(glm::mat4{1}, offset);
                model = glm::rotate(model, angles.z, glm::vec3{0, 0, 1});
                model = glm::rotate(model, angles.y, glm::vec3{0, 1, 0});
                model = glm::rotate(model, angles.x, glm::vec3{1, 0, 0});
                model = glm::scale(model, scale);
                for (auto& vertex : out->vertices)
                    vertex.position = glm::vec3(model * glm::vec4(vertex.position, 1));
                update_normals(*out, *input);
            } else if (kind == "subdivide") {
                *out = subdivide(*input);
            } else if (kind == "array") {
                const auto step = graph_vector(parameters.value("step", Json::array({1.5, 0, 0})));
                const auto count = node_id(parameters.value("count", Json(3)));
                if (count > 64) throw Error("InvalidGraph", "Array count must be between 1 and 64");
                reserve_copies(*out, *input, count);
                for (NodeId i = 0; i < count; ++i) append(*out, *input, step * static_cast<float>(i));
            } else if (kind == "merge") {
                append(*out, *input);
                append(*out, *get(node_id(inputs[1])));
            } else if (kind == "radial_array") {
                radial_array(*out, *input, parameters);
            } else if (kind == "noise_displace") {
                *out = *input;
                displace(*out, parameters);
            } else if (kind == "twist") {
                *out = *input;
                twist(*out, parameters);
            } else if (kind == "mirror") {
                mirror(*out, *input, parameters);
            } else if (kind == "scatter") {
                scatter(*out, *input, *get(node_id(inputs[1])), parameters, cancellation);
            }
        }
        for (const auto& vertex : out->vertices) {
            const auto p = vertex.position;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
                std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) > 100000.f)
                throw Error("GraphLimit", "A procedural vertex exceeds the scene coordinate range");
        }
        vertices += out->vertices.size();
        indices += out->indices.size();
        if (!fits_generation(vertices, indices))
            throw Error("GraphLimit", "The graph exceeds its total geometry budget");
        cancellation.check();
        pending.erase(id);
        cache[id] = out;
        return out;
    }
};
} // namespace

std::span<const GraphOperator> graph_operators() { return operators; }

glm::vec3 graph_vector(const Json& value) {
    if (!value.is_array() || value.size() != 3) throw Error("InvalidGraph", "Expected three coordinates");
    glm::vec3 result{};
    for (int i = 0; i < 3; ++i) {
        if (!value[i].is_number()) throw Error("InvalidGraph", "Expected numeric coordinates");
        const double number = value[i].get<double>();
        if (!std::isfinite(number) || std::abs(number) > 100000)
            throw Error("InvalidGraph", "Coordinate exceeds the graph limit");
        result[i] = static_cast<float>(number);
    }
    return result;
}

Json sample_graph() {
    return {{"output", 2}, {"nodes", Json::array({
        {{"id", 1}, {"op", "primitive"}, {"inputs", Json::array()},
         {"params", {{"type", "box"}, {"dimensions", {0.34, 0.75, 1.6}}}}, {"ui", {50, 60}}},
        {{"id", 2}, {"op", "array"}, {"inputs", {1}},
         {"params", {{"count", 9}, {"step", {0.54, 0, 0}}}}, {"ui", {300, 60}}},
    })}};
}

std::shared_ptr<const Mesh> evaluate_graph(const Json& graph, NodeId output,
                                           const cymcp::Cancellation& cancellation) {
    const auto& nodes = graph.at("nodes");
    if (!nodes.is_array() || nodes.empty() || nodes.size() > 64)
        throw Error("GraphLimit", "The graph must contain 1 to 64 nodes");
    Evaluator evaluator;
    evaluator.cancellation = cancellation;
    for (const auto& node : nodes) {
        const auto id = node_id(node.at("id"));
        const auto kind = node.at("op").get<std::string>();
        const auto values = node.value("inputs", Json::array());
        const auto arity = operation(kind).inputs;
        if (!values.is_array() || values.size() != arity || !node.value("params", Json::object()).is_object())
            throw Error("InvalidGraph", "Invalid sockets or parameters");
        for (const auto& input : values) if (input != 0) node_id(input);
        if (node.contains("ui")) {
            const auto& position = node.at("ui");
            if (!position.is_array() || position.size() != 2)
                throw Error("InvalidGraph", "Invalid node layout");
            graph_vector(Json::array({position[0], position[1], 0}));
        }
        if (!evaluator.nodes.emplace(id, &node).second)
            throw Error("InvalidGraph", "Duplicate node ID");
    }
    return evaluator.get(output ? output : node_id(graph.at("output")));
}

} // namespace meshshade
