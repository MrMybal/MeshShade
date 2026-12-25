// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "envelope.hpp"
#include "meshshade/geometry.hpp"
#include "meshshade/surface.hpp"
#include <cymcp/core.hpp>
#include <glm/vec3.hpp>
#include <optional>

namespace meshshade {
// Smooth displacement of a surface. A dense mesh is moved by a few thousand nodes spread over the free part.
// Vertices without freedom never move, and the displacement reaches them without a step or a crease.
class SmoothField {
public:
    struct Share {
        std::uint32_t node{};
        float weight{};
    };
    using Shares = std::vector<Share>;

    // One freedom a vertex, from 0 to 1. Lower values follow less.
    SmoothField(const Mesh& mesh, std::span<const float> freedom, const cymcp::Cancellation& cancellation, std::size_t node_limit = 6000);

    // Energy of a displacement in centimetres: stiffness on its bending, stretch on its slope, hold on its size.
    // A larger hold keeps the displacement around the places that ask for it.
    void prepare(double stiffness, double stretch, double hold = 1e-4);
    void solve(std::span<double> x) const { factor_.solve(x); }

    std::size_t size() const { return nodes_.size(); }           // Free nodes.
    std::uint32_t vertex(std::size_t node) const { return nodes_[node]; }
    double spacing() const { return spacing_; }                  // Metres. Zero when every vertex is a node.
    // Free nodes that carry a point of a triangle.
    Shares shares(std::uint32_t triangle, glm::dvec3 weights) const;
    std::span<const Share> vertex_shares(std::uint32_t vertex) const { return row(vertex); }
    // Something to reach at one place, along one direction.
    struct Pull {
        std::size_t place{};
        glm::dvec3 gradient{};  // Change of the measure for one centimetre.
        double missing{};       // In the unit of the measure, from the present displacement.
        double weight{};
    };
    // Smoothest displacement of the nodes, in centimetres, that answers the pulls. Now is the one they were measured with.
    std::vector<glm::dvec3> pull(std::span<const Shares> places, std::span<const Pull> pulls, std::span<const glm::dvec3> now,
                                 const cymcp::Cancellation& cancellation) const;
    // Displacement of each vertex, from that of the free nodes. Separate parts follow the skin next to them.
    std::vector<glm::vec3> spread(std::span<const glm::dvec3> nodes) const;

private:
    std::span<const Share> row(std::uint32_t vertex) const {
        const auto slot = slot_[points_[vertex]];
        if (slot == UINT32_MAX) return {};
        return {shares_.data() + start_[slot], start_[slot + 1] - start_[slot]};
    }
    void follow(const Mesh& mesh, std::span<const float> freedom, const std::vector<std::uint32_t>& component, std::uint32_t skin);

    const Mesh& mesh_;
    std::vector<std::uint32_t> points_, slot_;
    std::vector<std::uint32_t> nodes_;            // Vertex of each free node.
    std::vector<std::uint32_t> index_;            // Free number of every node, fixed ones have none.
    double spacing_{};
    std::vector<std::size_t> start_;
    std::vector<Share> shares_;
    // Laplacian of every node over the free ones.
    std::vector<std::vector<Share>> laplacian_;
    std::vector<double> area_, freedom_;          // Square centimetres of every node, freedom of the free ones.
    EnvelopeCholesky factor_;
    // Separate parts.
    struct Follower {
        std::uint32_t vertex, part;
        std::array<std::uint32_t, 3> skin;
        glm::vec3 weights;
        float amount;
    };
    std::vector<Follower> followers_;
    std::vector<unsigned char> rigid_;
};
} // namespace meshshade
