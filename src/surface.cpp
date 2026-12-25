// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/surface.hpp"
#include "parallel.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace meshshade {
namespace {
using glm::vec3;
using Index = std::uint32_t;

std::array<const Vertex*, 3> corners(const Mesh& mesh, Index triangle) {
    const auto* at = mesh.indices.data() + static_cast<std::size_t>(triangle) * 3;
    return {&mesh.vertices[at[0]], &mesh.vertices[at[1]], &mesh.vertices[at[2]]};
}

Vertex interpolate(const std::array<const Vertex*, 3>& triangle, vec3 barycentric) {
    Vertex out{vec3(0), vec3(0), glm::vec2(0), 0};
    for (int i = 0; i < 3; ++i) {
        out.position += triangle[i]->position * barycentric[i];
        out.normal += triangle[i]->normal * barycentric[i];
        out.uv += triangle[i]->uv * barycentric[i];
    }
    if (glm::dot(out.normal, out.normal) < 1e-12f)
        out.normal = glm::cross(triangle[1]->position - triangle[0]->position, triangle[2]->position - triangle[0]->position);
    out.normal = glm::dot(out.normal, out.normal) > 1e-12f ? glm::normalize(out.normal) : vec3(0, 0, 1);
    return out;
}

float ray_box(vec3 origin, vec3 direction, vec3 low, vec3 high, float maximum) {
    float first = 0, last = maximum;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-12f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return std::numeric_limits<float>::infinity();
            continue;
        }
        auto a = (low[axis] - origin[axis]) / direction[axis];
        auto b = (high[axis] - origin[axis]) / direction[axis];
        if (a > b) std::swap(a, b);
        first = std::max(first, a);
        last = std::min(last, b);
        if (last < first) return std::numeric_limits<float>::infinity();
    }
    return first;
}

std::optional<vec3> ray_triangle(const std::array<const Vertex*, 3>& triangle, vec3 origin, vec3 direction, float& limit) {
    const auto a = triangle[0]->position;
    const auto ab = triangle[1]->position - a, ac = triangle[2]->position - a;
    const auto cross = glm::cross(direction, ac);
    const auto det = glm::dot(ab, cross);
    if (std::abs(det) < 1e-12f) return {};
    const auto offset = origin - a;
    const auto u = glm::dot(offset, cross) / det;
    if (u < -.000001f || u > 1.000001f) return {};
    const auto spin = glm::cross(offset, ab);
    const auto v = glm::dot(direction, spin) / det;
    if (v < -.000001f || u + v > 1.000001f) return {};
    const auto distance = glm::dot(ac, spin) / det;
    if (distance < 0.f || distance >= limit) return {};
    limit = distance;
    return vec3(1.f - u - v, u, v);
}

vec3 closest_barycentric(const std::array<const Vertex*, 3>& tri, vec3 point) {
    const auto a = tri[0]->position, b = tri[1]->position, c = tri[2]->position;
    const auto ab = b - a, ac = c - a;
    const auto area = glm::cross(ab, ac);
    if (glm::dot(area, area) < 1e-24f) {
        vec3 closest(1, 0, 0);
        float nearest = std::numeric_limits<float>::infinity();
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            const auto start = tri[i]->position, edge = tri[j]->position - start;
            const float t = std::clamp(glm::dot(point - start, edge) / std::max(1e-24f, glm::dot(edge, edge)), 0.f, 1.f);
            const auto offset = point - (start + edge * t);
            const auto squared = glm::dot(offset, offset);
            if (squared < nearest) {
                nearest = squared;
                closest = vec3(0);
                closest[i] = 1.f - t;
                closest[j] = t;
            }
        }
        return closest;
    }
    const auto ap = point - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return {1, 0, 0};
    const auto bp = point - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return {0, 1, 0};
    const auto vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const auto v = d1 / (d1 - d3);
        return {1 - v, v, 0};
    }
    const auto cp = point - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return {0, 0, 1};
    const auto vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const auto w = d2 / (d2 - d6);
        return {1 - w, 0, w};
    }
    const auto va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 >= d3 && d5 >= d6) {
        const auto w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0, 1 - w, w};
    }
    const auto denominator = 1.f / (va + vb + vc);
    const auto v = vb * denominator, w = vc * denominator;
    return {1 - v - w, v, w};
}
}

namespace {
constexpr Index leaf_triangles = 8;
// The halves of a node are fixed by its size, so every subtree knows its place before it is built.
Index tree_nodes(Index count) {
    if (count <= leaf_triangles) return 1;
    const auto split = count / 2;
    const auto left = tree_nodes(split);
    return 1 + left + (count - split == split ? left : tree_nodes(count - split));
}
}

MeshSurface::MeshSurface(std::shared_ptr<const Mesh> mesh) : mesh_(std::move(mesh)) {
    order_.resize(mesh_->indices.size() / 3);
    if (order_.empty()) return;
    std::iota(order_.begin(), order_.end(), 0u);
    struct Bounds { vec3 low, high, center; };
    std::vector<Bounds> triangles(order_.size());
    parallel_blocks(order_.size(), 65536, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            const auto tri = corners(*mesh_, static_cast<Index>(i));
            const auto a = tri[0]->position, b = tri[1]->position, c = tri[2]->position;
            triangles[i] = {glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c)), (a + b + c) / 3.f};
        }
    });
    nodes_.resize(tree_nodes(static_cast<Index>(order_.size())));
    struct Range { Index node, first, count; };
    // Measure and split one node. A leaf returns no children.
    const auto divide = [&](Range range) -> std::optional<std::array<Range, 2>> {
        const auto [index, first, count] = range;
        auto low = triangles[order_[first]].low, high = triangles[order_[first]].high;
        auto min_center = triangles[order_[first]].center, max_center = min_center;
        for (Index i = first + 1; i < first + count; ++i) {
            const auto& b = triangles[order_[i]];
            low = glm::min(low, b.low);
            high = glm::max(high, b.high);
            min_center = glm::min(min_center, b.center);
            max_center = glm::max(max_center, b.center);
        }
        nodes_[index] = {low, high, first, count};
        if (count <= leaf_triangles) return {};
        const auto extent = max_center - min_center;
        const int axis = extent.x >= extent.y && extent.x >= extent.z ? 0 : extent.y >= extent.z ? 1 : 2;
        auto begin = order_.begin() + first;
        const auto split = count / 2;
        std::nth_element(begin, begin + split, begin + count, [&](Index a, Index b) {
            const auto ca = triangles[a].center[axis], cb = triangles[b].center[axis];
            return ca < cb || (ca == cb && a < b);
        });
        const auto right = index + 1 + tree_nodes(split);
        nodes_[index].count = 0;
        nodes_[index].right = right;
        return std::array{Range{index + 1, first, split}, Range{right, first + split, count - split}};
    };
    const auto build = [&](const auto& self, Range range) -> void {
        if (const auto halves = divide(range)) for (const auto& half : *halves) self(self, half);
    };
    // The top of the tree is split level by level, then the subtrees are built side by side.
    std::vector<Range> ranges{{0, 0, static_cast<Index>(order_.size())}};
    while (ranges.size() < 32 && ranges.front().count > 16384) {
        std::vector<Range> next(ranges.size() * 2);
        parallel_blocks(ranges.size(), 1, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                const auto halves = *divide(ranges[i]);
                next[2 * i] = halves[0];
                next[2 * i + 1] = halves[1];
            }
        });
        ranges = std::move(next);
    }
    parallel_blocks(ranges.size(), 1, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) build(build, ranges[i]);
    });
}

MeshSurface::MeshSurface(std::shared_ptr<const Mesh> mesh, const MeshSurface& previous)
    : mesh_(std::move(mesh)), nodes_(previous.nodes_), order_(previous.order_) {
    if (mesh_->indices.size() / 3 != order_.size()) throw std::invalid_argument("A search tree needs the same triangles");
    parallel_blocks(nodes_.size(), 16384, [&](std::size_t begin, std::size_t end) {
        for (auto n = begin; n < end; ++n) {
            auto& node = nodes_[n];
            if (!node.count) continue;
            node.low = vec3(std::numeric_limits<float>::max());
            node.high = -node.low;
            for (Index i = 0; i < node.count; ++i)
                for (const auto* corner : corners(*mesh_, order_[node.first + i])) {
                    node.low = glm::min(node.low, corner->position);
                    node.high = glm::max(node.high, corner->position);
                }
        }
    });
    // Children always follow their parent.
    for (auto n = nodes_.size(); n--;) if (auto& node = nodes_[n]; !node.count) {
        node.low = glm::min(nodes_[n + 1].low, nodes_[node.right].low);
        node.high = glm::max(nodes_[n + 1].high, nodes_[node.right].high);
    }
}

std::optional<SurfacePoint> MeshSurface::ray(vec3 origin, vec3 direction) const {
    if (nodes_.empty() || glm::dot(direction, direction) < 1e-24f) return {};
    direction = glm::normalize(direction);
    std::optional<SurfacePoint> hit;
    auto best = std::numeric_limits<float>::max();
    const auto distance = [&](Index node) { return ray_box(origin, direction, nodes_[node].low, nodes_[node].high, best); };
    const auto search = [&](const auto& self, Index node, float near) -> void {
        if (near > best) return;
        const auto& b = nodes_[node];
        if (b.count) {
            for (Index i = 0; i < b.count; ++i) {
                const auto triangle = order_[b.first + i];
                const auto tri = corners(*mesh_, triangle);
                if (const auto barycentric = ray_triangle(tri, origin, direction, best))
                    hit = SurfacePoint{interpolate(tri, *barycentric), triangle, best, *barycentric};
            }
            return;
        }
        const auto left = node + 1, right = b.right;
        const auto da = distance(left), db = distance(right);
        if (da < db) { self(self, left, da); self(self, right, db); }
        else { self(self, right, db); self(self, left, da); }
    };
    search(search, 0, distance(0));
    return hit;
}

std::optional<SurfacePoint> MeshSurface::nearest(vec3 point, float max_distance, vec3 normal, float min_dot) const {
    if (nodes_.empty()) return {};
    float best = max_distance * max_distance;
    std::optional<SurfacePoint> hit;
    const auto distance = [&](Index node) {
        const auto& box = nodes_[node];
        const auto offset = glm::clamp(point, box.low, box.high) - point;
        return glm::dot(offset, offset);
    };
    const auto search = [&](const auto& self, Index node, float near) -> void {
        if (near > best) return;
        const auto& b = nodes_[node];
        if (b.count) {
            for (Index i = 0; i < b.count; ++i) {
                const auto triangle = order_[b.first + i];
                const auto tri = corners(*mesh_, triangle);
                const auto barycentric = closest_barycentric(tri, point);
                const auto vertex = interpolate(tri, barycentric);
                const auto offset = vertex.position - point;
                const auto squared = glm::dot(offset, offset);
                if (squared <= best && (min_dot <= -1.f || glm::dot(normal, vertex.normal) >= min_dot)) {
                    if (squared == best && hit && triangle >= hit->triangle) continue;
                    best = squared;
                    hit = SurfacePoint{vertex, triangle, std::sqrt(squared), barycentric};
                }
            }
            return;
        }
        const auto left = node + 1, right = b.right;
        const auto da = distance(left), db = distance(right);
        if (da < db) { self(self, left, da); self(self, right, db); }
        else { self(self, right, db); self(self, left, da); }
    };
    search(search, 0, distance(0));
    return hit;
}


// The bevel cuts new rings and end caps. Sample the old split surface for
// auxiliary layers while keeping the bevel generator's own UV0 and normals.
void project_channels(std::shared_ptr<const Mesh> source, Mesh& target) {
    if (source->colors.empty() && source->uv1.empty()) return; // Later layers require UV1.
    const MeshSurface surface(source);
    if (!source->colors.empty()) target.colors.resize(target.vertices.size());
    for (const auto layer:Mesh::extra_uvs()) if (!((*source).*layer).empty()) (target.*layer).resize(target.vertices.size());
    for (std::size_t i=0;i<target.vertices.size();++i) {
        const auto hit=surface.nearest(target.vertices[i].position,1e6f);
        if (!hit) throw std::invalid_argument("Cannot reproject vertex attributes");
        const auto* v=source->indices.data()+std::size_t(hit->triangle)*3;
        const auto w=hit->weights;
        const auto sample=[&](const auto& layer) {
            return layer[v[0]]*w.x + layer[v[1]]*w.y + layer[v[2]]*w.z;
        };
        if (!source->colors.empty()) target.colors[i]=glm::clamp(sample(source->colors),0.f,1.f);
        for (const auto layer:Mesh::extra_uvs()) if (!((*source).*layer).empty()) (target.*layer)[i]=sample((*source).*layer);
    }
}
} // namespace meshshade
