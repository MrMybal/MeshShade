// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/character_fit.hpp"
#include "meshshade/surface.hpp"
#include "weld.hpp"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace meshshade {
namespace {
using glm::dvec3;
using glm::vec3;

bool finite(dvec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

double wendland(double r) {
    if (r >= 1) return 0;
    const auto t = 1 - r;
    return t * t * t * t * (4 * r + 1);
}

// Solve [K + lambda I, P; P^T, 0] for three displacement channels at once.
// The affine tail P reproduces translation, rotation and uniform scaling even outside support.
class BodyField {
    std::vector<dvec3> points, coefficients, axes;
    dvec3 origin{};
    double extent{}, radius{};

public:
    BodyField(const Mesh& base, const Mesh& target, const RbfOptions& options) {
        if (!same_topology(base, target) || base.vertices.empty() || base.indices.empty())
            throw std::invalid_argument("Bodies need the same indexed topology");
        if (!options.controls || options.controls > 512 || !std::isfinite(options.radius) || options.radius < 0 ||
            !std::isfinite(options.regularization) || options.regularization < 0 ||
            !std::isfinite(options.push_outside_margin) || options.push_outside_margin < 0)
            throw std::invalid_argument("Invalid RBF parameters");
        dvec3 low(base.vertices.front().position), high(low);
        for (std::size_t i = 0; i < base.vertices.size(); ++i) {
            const dvec3 p(base.vertices[i].position);
            if (!finite(p) || !finite(target.vertices[i].position)) throw std::invalid_argument("Non-finite body");
            low = glm::min(low, p);
            high = glm::max(high, p);
        }
        extent = glm::length(high - low);
        if (extent < 1e-10) throw std::invalid_argument("Collapsed base body");
        origin = base.vertices.front().position;
        // Deterministic farthest-point sampling skips coincident split UV vertices.
        std::vector<double> nearest(base.vertices.size(), std::numeric_limits<double>::infinity());
        std::size_t index = 0;
        while (points.size() < options.controls) {
            const dvec3 p(base.vertices[index].position);
            points.push_back((p - origin) / extent);
            coefficients.push_back(dvec3(target.vertices[index].position) - p);
            double best = 0;
            for (std::size_t i = 0; i < nearest.size(); ++i) {
                const auto d = dvec3(base.vertices[i].position) - p;
                nearest[i] = std::min(nearest[i], glm::dot(d, d));
                if (nearest[i] > best) { best = nearest[i]; index = i; }
            }
            if (best <= extent * extent * 1e-16) break;
        }
        const auto n = points.size();
        radius = options.radius ? options.radius / extent : std::clamp(3. / std::sqrt(double(n)), .15, 1.);
        // Only independent columns enter P, so planes and lines work too.
        while (axes.size() < 3) {
            dvec3 best(0);
            for (auto v : points) {
                for (auto axis : axes) v -= glm::dot(v, axis) * axis;
                if (glm::dot(v, v) > glm::dot(best, best)) best = v;
            }
            if (glm::length(best) < 1e-7) break;
            axes.push_back(glm::normalize(best));
        }
        const auto size = n + 1 + axes.size();
        coefficients.resize(size, dvec3(0));
        std::vector<std::vector<double>> a(size, std::vector<double>(size));
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = 0; j < n; ++j)
                a[i][j] = wendland(glm::length(points[i] - points[j]) / radius);
            a[i][i] += options.regularization;
            a[i][n] = a[n][i] = 1;
            for (std::size_t j = 0; j < axes.size(); ++j)
                a[i][n + j + 1] = a[n + j + 1][i] = glm::dot(points[i], axes[j]);
        }
        for (std::size_t i = 0; i < size; ++i) {
            auto pivot = i;
            for (auto j = i + 1; j < size; ++j)
                if (std::abs(a[j][i]) > std::abs(a[pivot][i])) pivot = j;
            if (std::abs(a[pivot][i]) < 1e-14)
                throw std::invalid_argument("Singular body fit, increase regularization or reduce radius");
            std::swap(a[i], a[pivot]);
            std::swap(coefficients[i], coefficients[pivot]);
            for (auto j = i + 1; j < size; ++j) {
                const auto factor = a[j][i] / a[i][i];
                if (!factor) continue;
                for (auto k = i + 1; k < size; ++k) a[j][k] -= factor * a[i][k];
                coefficients[j] -= factor * coefficients[i];
            }
        }
        for (auto i = size; i-- > 0;) {
            for (auto j = i + 1; j < size; ++j) coefficients[i] -= a[i][j] * coefficients[j];
            coefficients[i] /= a[i][i];
        }
    }

    vec3 warp(vec3 position, vec3* normal = nullptr) const {
        const auto p = (dvec3(position) - origin) / extent;
        const auto n = points.size();
        auto delta = coefficients[n];
        glm::dmat3 jacobian(1);
        for (std::size_t j = 0; j < axes.size(); ++j) {
            delta += glm::dot(p, axes[j]) * coefficients[n + j + 1];
            if (normal) jacobian += glm::outerProduct(coefficients[n + j + 1], axes[j]) / extent;
        }
        for (std::size_t i = 0; i < n; ++i) {
            const auto v = p - points[i];
            const auto r = glm::length(v) / radius;
            if (r >= 1) continue;
            delta += wendland(r) * coefficients[i];
            if (normal) {
                const auto t = 1 - r;
                jacobian -= glm::outerProduct(coefficients[i], v) * (20 * t * t * t / (radius * radius * extent));
            }
        }
        if (normal && std::abs(glm::determinant(jacobian)) > 1e-12) {
            const auto corrected = glm::inverseTranspose(jacobian) * dvec3(*normal);
            if (finite(corrected) && glm::length(corrected) > 1e-12) *normal = vec3(glm::normalize(corrected));
        }
        const vec3 result(dvec3(position) + delta);
        if (!finite(result)) throw std::invalid_argument("Non-finite RBF result");
        return result;
    }
};

// The normal of a single triangle misjudges the side of a point nearest to an edge or a corner.
// Angle-weighted normals there decide it for every closed surface, however acute.
class OutwardField {
    struct Edge { vec3 normal{}; unsigned faces{}; };
    const Mesh& body;
    std::vector<std::uint32_t> points;
    std::vector<vec3> corners;
    std::unordered_map<std::uint64_t, Edge> edges;

    std::array<std::uint32_t, 3> triangle(std::size_t i) const {
        return {points[body.indices[3 * i]], points[body.indices[3 * i + 1]], points[body.indices[3 * i + 2]]};
    }
    vec3 face(const std::array<std::uint32_t, 3>& ids) const {
        const auto a = body.vertices[ids[0]].position;
        const auto normal = glm::cross(body.vertices[ids[1]].position - a, body.vertices[ids[2]].position - a);
        const auto length = glm::length(normal);
        return length < 1e-14f ? vec3(0) : normal / length;
    }
    static std::uint64_t key(std::uint32_t a, std::uint32_t b) {
        return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
    }

public:
    explicit OutwardField(const Mesh& mesh) : body(mesh), points(coincident_vertices(mesh)), corners(points.size(), vec3(0)) {
        edges.reserve(body.indices.size() / 2);
        for (std::size_t i = 0; i < body.indices.size() / 3; ++i) {
            const auto ids = triangle(i);
            const auto normal = face(ids);
            if (normal == vec3(0)) continue;
            for (int k = 0; k < 3; ++k) {
                const auto p = body.vertices[ids[k]].position;
                const auto u = body.vertices[ids[(k + 1) % 3]].position - p, v = body.vertices[ids[(k + 2) % 3]].position - p;
                corners[ids[k]] += normal * std::atan2(glm::length(glm::cross(u, v)), glm::dot(u, v));
                auto& edge = edges[key(ids[k], ids[(k + 1) % 3])];
                edge.normal += normal;
                ++edge.faces;
            }
        }
    }

    // border reports a hit on the rim of an open body, where no side is defined.
    vec3 at(const SurfacePoint& hit, bool& border) const {
        const auto ids = triangle(hit.triangle);
        int used = 0, corner = 0, missing = 0;
        for (int k = 0; k < 3; ++k) {
            if (hit.weights[k] > 1e-5f) { ++used; corner = k; }
            else missing = k;
        }
        border = false;
        auto normal = face(ids);
        if (used == 2) {
            const auto edge = edges.find(key(ids[(missing + 1) % 3], ids[(missing + 2) % 3]));
            if (edge != edges.end()) {
                normal = edge->second.normal;
                border = edge->second.faces == 1;
            }
        } else if (used == 1) {
            normal = corners[ids[corner]];
            for (int k = 1; k < 3; ++k) {
                const auto edge = edges.find(key(ids[corner], ids[(corner + k) % 3]));
                border |= edge != edges.end() && edge->second.faces == 1;
            }
        }
        if (glm::length(normal) < 1e-6f) normal = face(ids);
        if (normal == vec3(0)) throw std::invalid_argument("Degenerate target triangle");
        return glm::normalize(normal);
    }
};

void push_outside(const Mesh& body, Mesh& asset, float margin) {
    const MeshSurface surface(std::shared_ptr<const Mesh>(&body, [](const Mesh*) {}));
    const OutwardField field(body);
    for (auto& vertex : asset.vertices) {
        for (int pass = 0; ; ++pass) {
            const auto hit = surface.nearest(vertex.position, std::numeric_limits<float>::infinity());
            if (!hit) throw std::invalid_argument("Missing target surface");
            bool border;
            auto outward = field.at(*hit, border);
            const auto d = vertex.position - hit->vertex.position;
            const bool outside = glm::dot(d, outward) >= 0;
            if ((outside || border) && hit->distance >= margin) break;
            // Past an edge, the shortest way out of the margin continues along the offset itself.
            if (outside && hit->distance > margin * 1e-3f) outward = d / glm::length(d);
            if (pass == 16) throw std::invalid_argument("Unresolved clearance, check target winding or reduce margin");
            vertex.position = hit->vertex.position + outward * (margin + std::max(1e-6f, margin * 1e-4f));
        }
    }
}
} // namespace

Mesh rbf_transfer_mesh(const Mesh& base, const Mesh& target, const Mesh& asset, const RbfOptions& options) {
    const BodyField field(base, target, options);
    Mesh result = asset;
    for (auto& v : result.vertices) v.position = field.warp(v.position, result.custom_normals ? &v.normal : nullptr);
    if (options.push_outside_margin > 0) push_outside(target, result, options.push_outside_margin);
    if (!result.custom_normals) update_normals(result, asset);
    return result;
}

Rig refit_armature(const Mesh& base, const Mesh& target, const Rig& rig, const RbfOptions& options) {
    // Each endpoint is a linear combination of the corresponding vertices' displacements.
    // Evaluate the same field for shared endpoints so connected bones stay connected.
    const BodyField field(base, target, options);
    Rig result = rig;
    for (auto& bone : result.bones) {
        bone.head = field.warp(bone.head);
        bone.tail = field.warp(bone.tail);
        if (glm::length(bone.head - bone.tail) < .0001f) throw std::invalid_argument("Collapsed bone " + bone.name);
    }
    return result;
}

} // namespace meshshade
