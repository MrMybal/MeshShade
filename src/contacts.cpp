// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/contacts.hpp"
#include "parallel.hpp"
#include "weld.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <numeric>

namespace meshshade {
namespace {
using glm::dvec3;
using Id = std::uint32_t;
using Triangle = std::array<dvec3, 3>;

dvec3 closest_on_segment(dvec3 a, dvec3 b, dvec3 p) {
    const auto edge = b - a;
    const auto length = glm::dot(edge, edge);
    return length > 0 ? a + edge * std::clamp(glm::dot(p - a, edge) / length, 0., 1.) : a;
}

dvec3 closest_on_triangle(const Triangle& t, dvec3 p) {
    const auto normal = glm::cross(t[1] - t[0], t[2] - t[0]);
    const auto area = glm::dot(normal, normal);
    if (area > 0) {
        bool inside = true;
        for (int i = 0; i < 3; ++i) inside = inside && glm::dot(glm::cross(t[(i + 1) % 3] - t[i], p - t[i]), normal) >= 0;
        if (inside) return p - normal * (glm::dot(p - t[0], normal) / area);
    }
    dvec3 best{};
    double distance = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 3; ++i) {
        const auto q = closest_on_segment(t[i], t[(i + 1) % 3], p);
        const auto d = glm::dot(q - p, q - p);
        if (d < distance) { distance = d; best = q; }
    }
    return best;
}

std::pair<dvec3, dvec3> closest_segments(dvec3 a, dvec3 b, dvec3 c, dvec3 d) {
    const auto u = b - a, v = d - c, w = a - c;
    const double uu = glm::dot(u, u), uv = glm::dot(u, v), vv = glm::dot(v, v), uw = glm::dot(u, w), vw = glm::dot(v, w);
    const double determinant = uu * vv - uv * uv;
    double s = determinant > 1e-12 * uu * vv ? std::clamp((uv * vw - vv * uw) / determinant, 0., 1.) : 0;
    const double t = vv > 0 ? std::clamp((uv * s + vw) / vv, 0., 1.) : 0;
    s = uu > 0 ? std::clamp((uv * t - uw) / uu, 0., 1.) : 0;
    return {a + u * s, c + v * t};
}

std::optional<dvec3> pierce(dvec3 a, dvec3 b, const Triangle& t) {
    const auto normal = glm::cross(t[1] - t[0], t[2] - t[0]);
    const auto from = glm::dot(a - t[0], normal), to = glm::dot(b - t[0], normal);
    if (from * to > 0 || from == to) return {};
    const auto p = a + (b - a) * (from / (from - to));
    for (int i = 0; i < 3; ++i) if (glm::dot(glm::cross(t[(i + 1) % 3] - t[i], p - t[i]), normal) < 0) return {};
    return p;
}

double box_distance(dvec3 low, dvec3 high, dvec3 other_low, dvec3 other_high) {
    const auto gap = glm::max(dvec3(0), glm::max(low - other_high, other_low - high));
    return glm::length(gap);
}

struct Sample { dvec3 point, normal; double area; };
} // namespace

struct ContactSearch {
    // Closest pair, descending the larger box first.
    static void pair(const ContactShape& a, const ContactShape& b, dvec3 shift, Id i, Id j, double stop, ContactGap& best,
                     std::size_t& steps, const std::function<void()>& check) {
        const auto& first = a.nodes_[i];
        const auto& second = b.nodes_[j];
        if (best.distance <= stop) return;
        if (!(++steps & 0xFFFF)) check();
        if (first.count && second.count) {
            for (Id m = 0; m < first.count; ++m) for (Id n = 0; n < second.count; ++n) {
                const auto s = a.order_[first.first + m], t = b.order_[second.first + n];
                triangles(a.corners(s), b.corners(t), shift, s, t, best);
            }
            return;
        }
        const auto extent = [](const auto& node) { const auto d = node.high - node.low; return glm::dot(d, d); };
        const auto distance = [&](Id m, Id n) {
            return box_distance(dvec3(a.nodes_[m].low), dvec3(a.nodes_[m].high), dvec3(b.nodes_[n].low) + shift, dvec3(b.nodes_[n].high) + shift);
        };
        std::array<std::pair<Id, Id>, 2> next;
        if (!first.count && (second.count || extent(first) > extent(second))) next = {{{i + 1, j}, {first.right, j}}};
        else next = {{{i, j + 1}, {i, second.right}}};
        auto x = distance(next[0].first, next[0].second), y = distance(next[1].first, next[1].second);
        if (y < x) { std::swap(x, y); std::swap(next[0], next[1]); }
        if (x < best.distance) pair(a, b, shift, next[0].first, next[0].second, stop, best, steps, check);
        if (y < best.distance) pair(a, b, shift, next[1].first, next[1].second, stop, best, steps, check);
    }

    static void triangles(const Triangle& s, Triangle t, dvec3 shift, Id si, Id ti, ContactGap& best) {
        for (auto& p : t) p += shift;
        const auto low = [](const Triangle& x) { return glm::min(x[0], glm::min(x[1], x[2])); };
        const auto high = [](const Triangle& x) { return glm::max(x[0], glm::max(x[1], x[2])); };
        if (box_distance(low(s), high(s), low(t), high(t)) >= best.distance) return;
        const auto offer = [&](dvec3 p, dvec3 q) {
            const auto d = glm::distance(p, q);
            if (d < best.distance) best = {d, p, q, si, ti};
        };
        for (int i = 0; i < 3; ++i) {
            if (const auto p = pierce(s[i], s[(i + 1) % 3], t)) return offer(*p, *p);
            if (const auto p = pierce(t[i], t[(i + 1) % 3], s)) return offer(*p, *p);
        }
        for (int i = 0; i < 3; ++i) {
            offer(s[i], closest_on_triangle(t, s[i]));
            offer(closest_on_triangle(s, t[i]), t[i]);
            for (int j = 0; j < 3; ++j) {
                const auto [p, q] = closest_segments(s[i], s[(i + 1) % 3], t[j], t[(j + 1) % 3]);
                offer(p, q);
            }
        }
    }

    static std::vector<Id> triangles_in(const ContactShape& shape, dvec3 low, dvec3 high) {
        std::vector<Id> found;
        const auto collect = [&](auto& self, Id i) -> void {
            const auto& node = shape.nodes_[i];
            if (box_distance(dvec3(node.low), dvec3(node.high), low, high) > 0) return;
            if (!node.count) { self(self, i + 1); self(self, node.right); return; }
            for (Id k = 0; k < node.count; ++k) found.push_back(shape.order_[node.first + k]);
        };
        collect(collect, 0);
        return found;
    }

    // Cut some of the triangles into pieces of about one spacing.
    static std::vector<Sample> samples(const ContactShape& shape, const std::vector<Id>& found, dvec3 low, dvec3 high,
                                       double spacing, std::size_t limit) {
        std::vector<Sample> result;
        const auto stride = std::max<std::size_t>(1, found.size() / limit);
        const auto split = [&](auto& self, const Triangle& t, dvec3 normal, int depth) -> void {
            const auto lo = glm::min(t[0], glm::min(t[1], t[2])), hi = glm::max(t[0], glm::max(t[1], t[2]));
            if (box_distance(lo, hi, low, high) > 0 || result.size() >= limit * 8) return;
            int longest = 0;
            double length = 0;
            for (int i = 0; i < 3; ++i) {
                const auto d = glm::distance(t[i], t[(i + 1) % 3]);
                if (d > length) { length = d; longest = i; }
            }
            if (length > spacing && depth < 40) {
                const auto a = t[longest], b = t[(longest + 1) % 3], c = t[(longest + 2) % 3], middle = (a + b) * .5;
                self(self, {a, middle, c}, normal, depth + 1);
                self(self, {middle, b, c}, normal, depth + 1);
                return;
            }
            const auto centre = (t[0] + t[1] + t[2]) / 3.;
            const auto within = [&](dvec3 p) { return box_distance(p, p, low, high) == 0; };
            if (within(centre)) result.push_back({centre, normal, glm::length(glm::cross(t[1] - t[0], t[2] - t[0])) * .5 * double(stride)});
        };
        for (std::size_t k = 0; k < found.size(); k += stride) {
            const auto t = shape.corners(found[k]);
            const auto cross = glm::cross(t[1] - t[0], t[2] - t[0]);
            const auto length = glm::length(cross);
            if (!(length > 0)) continue;
            const auto normal = cross / length;
            // Extremes sit on corners. Dense surfaces are covered by their centres.
            if (std::max(glm::distance(t[0], t[1]), glm::distance(t[0], t[2])) > spacing * .25)
                for (const auto& p : t) if (box_distance(p, p, low, high) == 0) result.push_back({p, normal, 0});
            split(split, t, normal, 0);
        }
        return result;
    }

    static void side(const PlacedShape& from, const PlacedShape& to, dvec3 low, dvec3 high, double search, double tolerance,
                     ContactDetail& out, const std::function<void()>& check) {
        constexpr std::size_t limit = 1500;
        const auto found = triangles_in(*from.shape, low - from.offset, high - from.offset);
        const auto points = samples(*from.shape, found, low - from.offset, high - from.offset, out.spacing, limit);
        const auto shift = from.offset - to.offset;
        std::size_t steps = 0;
        double opening = 0, duplicate = 0;
        for (const auto& s : points) {
            if (!(++steps & 255)) check();
            const auto p = s.point + shift;
            const auto world = s.point + from.offset;
            const bool within = to.shape->inside(p);
            const auto hit = to.shape->nearest(p, within ? std::numeric_limits<double>::infinity() : search);
            if (!hit) continue;
            const auto facing = glm::dot(s.normal, hit->normal);
            if (within && hit->distance > out.depth) { out.depth = hit->distance; out.depth_at = world; }
            if (hit->distance <= tolerance) {
                if (facing > .995) { duplicate += s.area; out.duplicate_at = world; }
            } else if (!within && facing < -.7 && glm::dot(hit->point - p, s.normal) > .7 * hit->distance) {
                opening += s.area;
                if (hit->distance > out.opening) { out.opening = hit->distance; out.opening_at = world; }
            }
        }
        // The samples skip triangles of a dense surface. A thin spike between two of them would go unnoticed.
        if (found.size() > limit && to.shape->closed) {
            std::vector<Id> corners;
            corners.reserve(found.size() * 3);
            for (const auto t : found) for (int k = 0; k < 3; ++k) corners.push_back(from.shape->mesh_->indices[std::size_t(t) * 3 + k]);
            std::ranges::sort(corners);
            corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
            struct Deepest { std::size_t first; double depth; dvec3 at; };
            std::vector<Deepest> blocks;
            std::mutex lock;
            check();
            parallel_blocks(corners.size(), 2048, [&](std::size_t begin, std::size_t end) {
                Deepest block{begin, 0, {}};
                for (auto i = begin; i < end; ++i) {
                    const dvec3 point(from.shape->mesh_->vertices[corners[i]].position);
                    if (!to.shape->inside(point + shift)) continue;
                    const auto hit = to.shape->nearest(point + shift, std::numeric_limits<double>::infinity());
                    if (hit && hit->distance > block.depth) block = {begin, hit->distance, point + from.offset};
                }
                std::lock_guard guard(lock);
                blocks.push_back(block);
            });
            check();
            std::ranges::sort(blocks, {}, &Deepest::first);
            for (const auto& block : blocks) if (block.depth > out.depth) { out.depth = block.depth; out.depth_at = block.at; }
        }
        out.opening_area = std::max(out.opening_area, opening);
        out.duplicate_area = std::max(out.duplicate_area, duplicate);
    }
};

ContactShape::ContactShape(std::shared_ptr<const Mesh> mesh, std::vector<Id> triangles, bool sealed)
    : closed(sealed), mesh_(std::move(mesh)), order_(std::move(triangles)) {
    if (order_.empty()) return;
    first_triangle = order_.front();
    struct Bounds { glm::vec3 low, high; };
    std::vector<Bounds> boxes(mesh_->indices.size() / 3 == order_.size() ? order_.size() : 0);
    const auto bounds = [&](Id t) -> Bounds {
        const auto* at = mesh_->indices.data() + std::size_t(t) * 3;
        const auto a = mesh_->vertices[at[0]].position, b = mesh_->vertices[at[1]].position, c = mesh_->vertices[at[2]].position;
        return {glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c))};
    };
    for (const auto t : order_) {
        if (!boxes.empty()) boxes[t] = bounds(t);
        const auto p = corners(t);
        area += glm::length(glm::cross(p[1] - p[0], p[2] - p[0])) * .5;
    }
    const auto box = [&](Id t) { return boxes.empty() ? bounds(t) : boxes[t]; };
    nodes_.reserve(order_.size() / 2 + 1);
    const auto build = [&](auto& self, Id first, Id count) -> Id {
        const auto index = static_cast<Id>(nodes_.size());
        auto total = box(order_[first]);
        for (Id i = first + 1; i < first + count; ++i) {
            const auto b = box(order_[i]);
            total = {glm::min(total.low, b.low), glm::max(total.high, b.high)};
        }
        nodes_.push_back({total.low, total.high, first, count});
        if (count <= 4) return index;
        const auto extent = total.high - total.low;
        const int axis = extent.x >= extent.y && extent.x >= extent.z ? 0 : extent.y >= extent.z ? 1 : 2;
        const auto begin = order_.begin() + first;
        const auto half = count / 2;
        std::nth_element(begin, begin + half, begin + count, [&](Id a, Id b) {
            const auto x = box(a), y = box(b);
            const auto ca = x.low[axis] + x.high[axis], cb = y.low[axis] + y.high[axis];
            return ca < cb || (ca == cb && a < b);
        });
        self(self, first, half);
        const auto right = self(self, first + half, count - half);
        nodes_[index].count = 0;
        nodes_[index].right = right;
        return index;
    };
    build(build, 0, static_cast<Id>(order_.size()));
    low = nodes_.front().low;
    high = nodes_.front().high;
}

std::array<dvec3, 3> ContactShape::corners(Id triangle) const {
    const auto* at = mesh_->indices.data() + std::size_t(triangle) * 3;
    return {dvec3(mesh_->vertices[at[0]].position), dvec3(mesh_->vertices[at[1]].position), dvec3(mesh_->vertices[at[2]].position)};
}

std::optional<ContactShape::Hit> ContactShape::nearest(dvec3 point, double limit) const {
    if (nodes_.empty()) return {};
    std::optional<Hit> hit;
    double best = limit;
    const auto distance = [&](Id i) { return box_distance(point, point, dvec3(nodes_[i].low), dvec3(nodes_[i].high)); };
    const auto search = [&](auto& self, Id i, double near) -> void {
        if (near > best || (hit && near >= best)) return;
        const auto& node = nodes_[i];
        if (node.count) {
            for (Id k = 0; k < node.count; ++k) {
                const auto triangle = order_[node.first + k];
                const auto t = corners(triangle);
                const auto q = closest_on_triangle(t, point);
                const auto d = glm::distance(q, point);
                if (d > best || (hit && d >= best)) continue;
                const auto normal = glm::cross(t[1] - t[0], t[2] - t[0]);
                if (!(glm::dot(normal, normal) > 0)) continue;
                best = d;
                hit = Hit{d, q, glm::normalize(normal), triangle};
            }
            return;
        }
        const auto a = distance(i + 1), b = distance(node.right);
        if (a <= b) { self(self, i + 1, a); self(self, node.right, b); }
        else { self(self, node.right, b); self(self, i + 1, a); }
    };
    search(search, 0, distance(0));
    return hit;
}

bool ContactShape::inside(dvec3 point) const {
    if (!closed || nodes_.empty() || box_distance(point, point, low, high) > 0) return false;
    // Signed crossings along unrelated directions. A ray may graze an edge, so two of three must agree.
    static const std::array directions{glm::normalize(dvec3(.5377, .8339, .1258)), glm::normalize(dvec3(-.7621, .2154, .6137)),
                                       glm::normalize(dvec3(.1873, -.4419, -.8769))};
    const auto winding = [&](dvec3 direction) {
        int total = 0;
        const auto inverse = 1. / direction;
        const auto cast = [&](auto& self, Id i) -> void {
            const auto& node = nodes_[i];
            const auto a = (dvec3(node.low) - point) * inverse, b = (dvec3(node.high) - point) * inverse;
            const auto enter = glm::min(a, b), leave = glm::max(a, b);
            const auto stop = std::min({leave.x, leave.y, leave.z});
            if (stop < 0 || std::max({enter.x, enter.y, enter.z}) > stop * (1 + 1e-12)) return;
            if (!node.count) { self(self, i + 1); self(self, node.right); return; }
            for (Id k = 0; k < node.count; ++k) {
                const auto t = corners(order_[node.first + k]);
                const auto e = t[1] - t[0], f = t[2] - t[0], h = glm::cross(direction, f);
                const auto determinant = glm::dot(e, h);
                if (determinant == 0) continue;
                const auto s = point - t[0], q = glm::cross(s, e);
                const auto u = glm::dot(s, h) / determinant, v = glm::dot(direction, q) / determinant;
                if (u < 0 || v < 0 || u + v > 1 || glm::dot(f, q) / determinant <= 0) continue;
                total += determinant < 0 ? 1 : -1;
            }
        };
        cast(cast, 0);
        return total != 0;
    };
    const bool first = winding(directions[0]), second = winding(directions[1]);
    return first == second ? first : winding(directions[2]);
}

std::vector<std::shared_ptr<const ContactShape>> contact_shapes(const std::shared_ptr<const Mesh>& mesh, bool parts) {
    std::vector<std::shared_ptr<const ContactShape>> result;
    const auto count = static_cast<Id>(mesh->indices.size() / 3);
    if (!count) return result;
    const auto points = coincident_vertices(*mesh);
    std::vector<Id> parent(points.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Id i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    std::vector<std::uint64_t> edges;
    edges.reserve(mesh->indices.size());
    for (Id t = 0; t < count; ++t) {
        const std::array p{points[mesh->indices[3 * t]], points[mesh->indices[3 * t + 1]], points[mesh->indices[3 * t + 2]]};
        parent[root(p[0])] = root(p[1]);
        parent[root(p[1])] = root(p[2]);
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
        for (int k = 0; k < 3; ++k) {
            const auto from = p[k], to = p[(k + 1) % 3];
            edges.push_back((std::uint64_t(std::min(from, to)) << 32 | std::max(from, to)) << 1 | std::uint64_t(from < to));
        }
    }
    std::vector<Id> part(points.size(), UINT32_MAX);
    std::vector<std::vector<Id>> triangles;
    for (Id t = 0; t < count; ++t) {
        auto& index = part[parts ? root(points[mesh->indices[3 * t]]) : 0];
        if (index == UINT32_MAX) { index = static_cast<Id>(triangles.size()); triangles.emplace_back(); }
        triangles[index].push_back(t);
    }
    std::vector<bool> open(triangles.size());
    std::ranges::sort(edges);
    for (std::size_t i = 0; i < edges.size();) {
        // Two vertex IDs of 32 bits and one direction bit. The top bit is lost beyond 2^31 vertices only.
        const auto key = edges[i] >> 1;
        int balance = 0;
        for (; i < edges.size() && edges[i] >> 1 == key; ++i) balance += edges[i] & 1 ? 1 : -1;
        if (balance) open[part[parts ? root(static_cast<Id>(key & UINT32_MAX)) : 0]] = true;
    }
    for (std::size_t i = 0; i < triangles.size(); ++i)
        result.push_back(std::make_shared<ContactShape>(mesh, std::move(triangles[i]), !open[i]));
    return result;
}

std::optional<ContactGap> contact_gap(const PlacedShape& first, const PlacedShape& second, double limit, double stop,
                                      const std::function<void()>& check) {
    if (box_distance(first.low(), first.high(), second.low(), second.high()) > limit) return {};
    // The search keeps strictly closer pairs, so widen the limit by one step.
    ContactGap best{std::nextafter(limit, std::numeric_limits<double>::infinity()), {}, {}, UINT32_MAX, UINT32_MAX};
    std::size_t steps = 0;
    ContactSearch::pair(*first.shape, *second.shape, second.offset - first.offset, 0, 0, stop, best, steps, check);
    if (best.first_triangle == UINT32_MAX) return {};
    best.first += first.offset;
    best.second += first.offset;
    return best;
}

ContactDetail contact_detail(const PlacedShape& first, const PlacedShape& second, double search, double tolerance,
                             const std::function<void()>& check) {
    ContactDetail result;
    const auto low = glm::max(first.low(), second.low()) - search, high = glm::min(first.high(), second.high()) + search;
    if (low.x > high.x || low.y > high.y || low.z > high.z) return result;
    result.spacing = std::max(glm::length(high - low) / 24, tolerance);
    ContactSearch::side(first, second, low, high, search, tolerance, result, check);
    ContactSearch::side(second, first, low, high, search, tolerance, result, check);
    return result;
}

} // namespace meshshade
