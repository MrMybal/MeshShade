// SPDX-License-Identifier: GPL-3.0-or-later
// Surface booleans. Every crossing is one shared point, every cut one shared segment, and each input
// triangle is retriangulated around them. The result is checked for openings and for volume balance.
// Distances below the tolerance count as zero, which keeps flush faces clean but can contradict itself on
// nearly coincident shapes. The exact arrangement of exact_cut.cpp then takes over.
#include "meshshade/boolean.hpp"
#include "box_tree.hpp"
#include "exact_cut.hpp"
#include "weld.hpp"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace meshshade {
namespace {
using glm::dvec2;
using glm::dvec3;
using Id = std::uint32_t;
constexpr Id none = UINT32_MAX;

std::uint64_t pair_key(Id a, Id b) { return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b); }
std::uint64_t directed(Id a, Id b) { return (std::uint64_t(a) << 32) | b; }

// Sign of the signed area of abc. The expansion is only summed when rounding could change the sign.
int orient(dvec2 a, dvec2 b, dvec2 c) {
    const double left = (a.x - c.x) * (b.y - c.y), right = (a.y - c.y) * (b.x - c.x);
    const double det = left - right;
    if (std::abs(det) > 4e-16 * (std::abs(left) + std::abs(right))) return det > 0 ? 1 : -1;
    std::array<double, 12> expansion{};
    std::size_t count = 0;
    const auto add = [&](double value) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double sum = value + expansion[i], part = sum - value;
            const double error = (value - (sum - part)) + (expansion[i] - part);
            value = sum;
            if (error != 0) expansion[kept++] = error;
        }
        expansion[kept] = value;
        count = kept + 1;
    };
    const auto product = [&](double x, double y) {
        const double high = x * y;
        add(std::fma(x, y, -high));
        add(high);
    };
    product(a.x, b.y); product(-a.y, b.x);
    product(b.x, c.y); product(-b.y, c.x);
    product(c.x, a.y); product(-c.y, a.x);
    const double sign = expansion[count - 1];
    return sign > 0 ? 1 : sign < 0 ? -1 : 0;
}

bool in_circle(dvec2 a, dvec2 b, dvec2 c, dvec2 d) {
    a -= d; b -= d; c -= d;
    const double aa = glm::dot(a, a), bb = glm::dot(b, b), cc = glm::dot(c, c);
    const double x = aa * (b.x * c.y - b.y * c.x), y = bb * (c.x * a.y - c.y * a.x), z = cc * (a.x * b.y - a.y * b.x);
    return x + y + z > 1e-12 * (std::abs(x) + std::abs(y) + std::abs(z));
}

// Constrained triangulation of one convex outline. Outline points come first, in order.
class Triangulation {
    struct Cell { std::array<int, 3> v, near; };
    std::vector<dvec2> points_;
    std::vector<unsigned> sides_; // Outline sides containing each point.
    std::vector<Cell> cells_;
    std::vector<int> cell_of_;
    std::unordered_set<std::uint64_t> fixed_;
    int last_ = 0;

    static int slot(const Cell& cell, int vertex) {
        return cell.v[0] == vertex ? 0 : cell.v[1] == vertex ? 1 : 2;
    }
    void relink(int cell, int from, int to) {
        if (cell < 0) return;
        for (auto& near : cells_[cell].near) if (near == from) { near = to; return; }
    }
    bool flat(const Cell& cell) const { return (sides_[cell.v[0]] & sides_[cell.v[1]] & sides_[cell.v[2]]) != 0; }

    bool convex(int t, int k) const {
        const auto& a = cells_[t];
        const int other = a.near[k];
        if (other < 0) return false;
        const auto& b = cells_[other];
        const int p = a.v[k], q = a.v[(k + 1) % 3], r = a.v[(k + 2) % 3];
        int s = 0;
        for (int i = 0; i < 3; ++i) if (b.near[i] == t) s = b.v[i];
        return orient(points_[p], points_[q], points_[s]) > 0 && orient(points_[p], points_[s], points_[r]) > 0;
    }

    // Replace the edge opposite corner k by the other diagonal.
    void flip(int t, int k) {
        auto a = cells_[t];
        const int o = a.near[k];
        auto b = cells_[o];
        const int p = a.v[k], q = a.v[(k + 1) % 3], r = a.v[(k + 2) % 3];
        int j = 0;
        for (int i = 0; i < 3; ++i) if (b.near[i] == t) j = i;
        const int s = b.v[j];
        const int pq = a.near[(k + 2) % 3], rp = a.near[(k + 1) % 3];
        const int rs = b.near[slot(b, q)], sq = b.near[slot(b, r)];
        cells_[t] = {{p, q, s}, {sq, o, pq}};
        cells_[o] = {{p, s, r}, {rs, rp, t}};
        relink(sq, o, t);
        relink(rp, t, o);
        cell_of_[p] = cell_of_[q] = cell_of_[s] = t;
        cell_of_[r] = o;
    }

    void legalize(std::vector<std::pair<int, int>>& pending) {
        std::size_t budget = 64 * cells_.size() + 1024;
        while (!pending.empty() && budget--) {
            const auto [t, vertex] = pending.back();
            pending.pop_back();
            const auto& cell = cells_[t];
            if (cell.v[0] != vertex && cell.v[1] != vertex && cell.v[2] != vertex) continue;
            const int k = slot(cell, vertex), o = cell.near[k];
            if (o < 0) continue;
            const int q = cell.v[(k + 1) % 3], r = cell.v[(k + 2) % 3];
            if (fixed_.contains(pair_key(q, r))) continue;
            const auto& across = cells_[o];
            int s = 0;
            for (int i = 0; i < 3; ++i) if (across.near[i] == t) s = across.v[i];
            const bool forced = flat(cell) || flat(across);
            if (forced && ((sides_[vertex] & sides_[q] & sides_[s]) || (sides_[vertex] & sides_[s] & sides_[r]))) continue;
            if (!convex(t, k) || (!forced && !in_circle(points_[vertex], points_[q], points_[r], points_[s]))) continue;
            flip(t, k);
            pending.emplace_back(t, vertex);
            pending.emplace_back(o, vertex);
        }
    }

    int locate(dvec2 point) const {
        int t = last_, previous = -1;
        for (std::size_t steps = 0; steps < cells_.size() + 8; ++steps) {
            const auto& cell = cells_[t];
            int next = -1;
            for (int k = 0; k < 3; ++k) {
                if (cell.near[k] == previous && previous >= 0) continue;
                if (orient(points_[cell.v[(k + 1) % 3]], points_[cell.v[(k + 2) % 3]], point) < 0) {
                    next = cell.near[k];
                    if (next < 0) next = -2;
                    break;
                }
            }
            if (next == -1) return t;
            if (next == -2) break;
            previous = t;
            t = next;
        }
        for (int i = 0; i < int(cells_.size()); ++i) {
            const auto& v = cells_[i].v;
            if (orient(points_[v[0]], points_[v[1]], point) >= 0 && orient(points_[v[1]], points_[v[2]], point) >= 0 &&
                orient(points_[v[2]], points_[v[0]], point) >= 0) return i;
        }
        throw std::runtime_error("Cut point left its triangle");
    }

    void insert(int vertex) {
        const auto point = points_[vertex];
        const int t = locate(point);
        const auto old = cells_[t];
        int edge = -1;
        for (int k = 0; k < 3; ++k)
            if (orient(points_[old.v[(k + 1) % 3]], points_[old.v[(k + 2) % 3]], point) == 0) edge = k;
        std::vector<std::pair<int, int>> pending;
        const int fresh = int(cells_.size());
        if (edge < 0) {
            const auto [a, b, c] = old.v;
            cells_[t] = {{vertex, a, b}, {old.near[2], fresh, fresh + 1}};
            cells_.push_back({{vertex, b, c}, {old.near[0], fresh + 1, t}});
            cells_.push_back({{vertex, c, a}, {old.near[1], t, fresh}});
            relink(old.near[0], t, fresh);
            relink(old.near[1], t, fresh + 1);
            cell_of_[vertex] = cell_of_[a] = cell_of_[b] = t;
            cell_of_[c] = fresh;
            for (int cell : {t, fresh, fresh + 1}) pending.emplace_back(cell, vertex);
        } else {
            const int o = old.near[edge];
            if (o < 0) throw std::runtime_error("Cut point reached an outline edge");
            const auto other = cells_[o];
            const int p = old.v[edge], q = old.v[(edge + 1) % 3], r = old.v[(edge + 2) % 3];
            int j = 0;
            for (int i = 0; i < 3; ++i) if (other.near[i] == t) j = i;
            const int s = other.v[j];
            const int pq = old.near[(edge + 2) % 3], rp = old.near[(edge + 1) % 3];
            const int rs = other.near[slot(other, q)], sq = other.near[slot(other, r)];
            cells_[t] = {{vertex, p, q}, {pq, fresh, fresh + 1}};
            cells_[o] = {{vertex, s, r}, {rs, fresh + 1, fresh}};
            // Triangles around the new vertex: p-q, r-p, s-r and q-s.
            cells_[t].near = {pq, fresh + 1, fresh};
            cells_[o].near = {rs, fresh, fresh + 1};
            cells_.push_back({{vertex, r, p}, {rp, t, o}});
            cells_.push_back({{vertex, q, s}, {sq, o, t}});
            relink(rp, t, fresh);
            relink(sq, o, fresh + 1);
            cell_of_[vertex] = cell_of_[p] = cell_of_[q] = t;
            cell_of_[s] = cell_of_[r] = o;
            for (int cell : {t, o, fresh, fresh + 1}) pending.emplace_back(cell, vertex);
        }
        last_ = t;
        legalize(pending);
    }

    template<class Visit>
    bool around(int vertex, Visit visit) const {
        const int start = cell_of_[vertex];
        for (int turn = 0; turn < 2; ++turn) {
            int t = start;
            for (std::size_t steps = 0; steps <= cells_.size(); ++steps) {
                const int k = slot(cells_[t], vertex);
                if ((turn == 0 || t != start) && visit(t, k)) return true;
                t = cells_[t].near[(k + 1 + turn) % 3];
                if (t == start) return false;
                if (t < 0) break;
            }
        }
        return false;
    }

    static bool crosses(dvec2 a, dvec2 b, dvec2 c, dvec2 d) {
        return orient(a, b, c) * orient(a, b, d) < 0 && orient(c, d, a) * orient(c, d, b) < 0;
    }

    // Choose the corner whose circle is empty, so points on a chord never give a flat triangle.
    void fill_chain(int a, int b, std::span<const int> chain, std::vector<std::array<int, 3>>& output) const {
        if (chain.empty()) return;
        std::size_t best = 0;
        for (std::size_t i = 1; i < chain.size(); ++i)
            if (in_circle(points_[a], points_[b], points_[chain[best]], points_[chain[i]])) best = i;
        const int c = chain[best];
        output.push_back({a, b, c});
        fill_chain(c, b, chain.first(best), output);
        fill_chain(a, c, chain.subspan(best + 1), output);
    }

    // Remove the triangles crossed by ab, then rebuild the hollow on each side.
    void carve(int a, int b) {
        const auto from = points_[a], to = points_[b];
        int t = -1, k = -1;
        around(a, [&](int cell, int corner) {
            const auto& v = cells_[cell].v;
            if (!crosses(from, to, points_[v[(corner + 1) % 3]], points_[v[(corner + 2) % 3]])) return false;
            t = cell;
            k = corner;
            return true;
        });
        if (t < 0) throw std::runtime_error("A cut segment cannot be followed");
        std::vector<int> crossed{t}, right{cells_[t].v[(k + 1) % 3]}, left{cells_[t].v[(k + 2) % 3]};
        for (;;) {
            const int q = cells_[t].v[(k + 1) % 3], r = cells_[t].v[(k + 2) % 3];
            if (fixed_.contains(pair_key(Id(q), Id(r)))) throw std::runtime_error("Cut segments cross");
            const int o = cells_[t].near[k];
            if (o < 0 || crossed.size() > cells_.size()) throw std::runtime_error("A cut segment leaves its triangle");
            int s = 0;
            for (int i = 0; i < 3; ++i) if (cells_[o].near[i] == t) s = cells_[o].v[i];
            crossed.push_back(o);
            t = o;
            if (s == b) break;
            const int side = orient(from, to, points_[s]);
            if (!side) throw std::runtime_error("A cut segment touches a point");
            // q stays on the right of ab, r on its left.
            if (side < 0) { right.push_back(s); k = slot(cells_[o], q); }
            else { left.push_back(s); k = slot(cells_[o], r); }
        }
        std::unordered_map<std::uint64_t, int> outer;
        const std::unordered_set<int> hollow(crossed.begin(), crossed.end());
        for (const int cell : crossed) for (int i = 0; i < 3; ++i)
            if (!hollow.contains(cells_[cell].near[i]))
                outer[directed(Id(cells_[cell].v[(i + 1) % 3]), Id(cells_[cell].v[(i + 2) % 3]))] = cells_[cell].near[i];
        std::vector<std::array<int, 3>> fresh;
        std::ranges::reverse(left);
        fill_chain(a, b, left, fresh);
        fill_chain(b, a, right, fresh);
        if (fresh.size() != crossed.size()) throw std::runtime_error("A cut segment cannot be inserted");
        std::unordered_map<std::uint64_t, int> owner;
        for (std::size_t i = 0; i < fresh.size(); ++i) for (int c = 0; c < 3; ++c)
            owner[directed(Id(fresh[i][(c + 1) % 3]), Id(fresh[i][(c + 2) % 3]))] = crossed[i];
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            auto& cell = cells_[crossed[i]];
            cell.v = fresh[i];
            for (int c = 0; c < 3; ++c) {
                const auto u = Id(cell.v[(c + 1) % 3]), v = Id(cell.v[(c + 2) % 3]);
                cell_of_[cell.v[c]] = crossed[i];
                if (const auto beyond = outer.find(directed(u, v)); beyond != outer.end()) {
                    cell.near[c] = beyond->second;
                    if (beyond->second >= 0) {
                        auto& next = cells_[beyond->second];
                        for (int e = 0; e < 3; ++e)
                            if (Id(next.v[(e + 1) % 3]) == v && Id(next.v[(e + 2) % 3]) == u) next.near[e] = crossed[i];
                    }
                } else if (const auto inner = owner.find(directed(v, u)); inner != owner.end()) cell.near[c] = inner->second;
                else throw std::runtime_error("A cut segment cannot be linked");
            }
        }
    }

    void constrain(int a, int b) {
        const auto present = [&] {
            return around(a, [&](int t, int k) {
                return cells_[t].v[(k + 1) % 3] == b || cells_[t].v[(k + 2) % 3] == b;
            });
        };
        if (!present()) carve(a, b);
        fixed_.insert(pair_key(a, b));
    }

public:
    Triangulation(std::vector<dvec2> points, std::vector<unsigned> sides, int outline,
                  const std::vector<std::array<int, 2>>& constraints)
        : points_(std::move(points)), sides_(std::move(sides)), cell_of_(points_.size()) {
        std::vector<std::pair<int, int>> pending;
        for (int i = 1; i + 1 < outline; ++i) {
            const int t = int(cells_.size());
            cells_.push_back({{0, i, i + 1}, {-1, i + 2 < outline ? t + 1 : -1, i > 1 ? t - 1 : -1}});
            cell_of_[0] = cell_of_[i] = cell_of_[i + 1] = t;
        }
        const auto all = [&] {
            for (int t = 0; t < int(cells_.size()); ++t) for (int v : cells_[t].v) pending.emplace_back(t, v);
            legalize(pending);
        };
        all();
        for (int i = outline; i < int(points_.size()); ++i) insert(i);
        for (const auto& edge : constraints) constrain(edge[0], edge[1]);
        pending.clear();
        all();
    }
    std::vector<std::array<int, 3>> triangles() const {
        std::vector<std::array<int, 3>> result;
        for (const auto& cell : cells_) result.push_back(cell.v);
        return result;
    }
};

class PointPool {
    double cell_, limit_;
    std::unordered_map<std::uint64_t, std::vector<Id>> bins_;

    static std::uint64_t hash(std::int64_t x, std::int64_t y, std::int64_t z) {
        return std::uint64_t(x) * 73856093u ^ std::uint64_t(y) * 19349663u ^ std::uint64_t(z) * 83492791u;
    }
    std::int64_t key(double v) const { return std::int64_t(std::floor(v / cell_)); }

public:
    std::vector<dvec3> points;
    explicit PointPool(double tolerance) : cell_(tolerance * 4), limit_(tolerance * tolerance) {}

    Id add(dvec3 point) {
        Id best = none;
        double distance = limit_;
        const double reach = cell_ * .25;
        for (auto x = key(point.x - reach); x <= key(point.x + reach); ++x)
            for (auto y = key(point.y - reach); y <= key(point.y + reach); ++y)
                for (auto z = key(point.z - reach); z <= key(point.z + reach); ++z) {
                    const auto bin = bins_.find(hash(x, y, z));
                    if (bin == bins_.end()) continue;
                    for (const auto id : bin->second) {
                        const auto delta = points[id] - point;
                        const auto squared = glm::dot(delta, delta);
                        if (squared <= distance) { distance = squared; best = id; }
                    }
                }
        return best != none ? best : insert(point);
    }
    Id insert(dvec3 point) {
        const auto id = Id(points.size());
        points.push_back(point);
        bins_[hash(key(point.x), key(point.y), key(point.z))].push_back(id);
        return id;
    }
};

struct Face {
    std::array<Id, 3> points, corners; // Shared points and source vertices.
    dvec3 normal;
    Id polygon, slot;
    std::uint8_t side;
    std::vector<Id> segments; // The first three are the outline.
    std::vector<Id> loose;
};

struct Segment {
    Id a, b;
    std::vector<Id> inner;
    std::vector<Id> faces;
    bool cut = false;
};

struct Piece {
    std::array<Id, 3> points;
    Id face;
};

class Solver {
    const std::array<const Mesh*, 2> sources_;
    const std::function<void()>& check_;
    double tolerance_;
    PointPool pool_;
    std::vector<Face> faces_;
    std::vector<Segment> segments_;
    std::unordered_map<std::uint64_t, Id> segment_ids_;
    std::array<std::size_t, 2> source_points_{};
    std::vector<Piece> pieces_;

    dvec3 at(Id id) const { return pool_.points[id]; }

    Id segment(Id a, Id b) {
        const auto [entry, added] = segment_ids_.try_emplace(pair_key(a, b), Id(segments_.size()));
        if (added) segments_.push_back({std::min(a, b), std::max(a, b), {}, {}, false});
        return entry->second;
    }
    void attach(Id face, Id id) {
        auto& list = faces_[face].segments;
        if (std::ranges::find(list, id) == list.end()) {
            list.push_back(id);
            segments_[id].faces.push_back(face);
        }
    }
    void cut(Id first, Id second, Id a, Id b) {
        if (a == b) {
            faces_[first].loose.push_back(a);
            faces_[second].loose.push_back(a);
            return;
        }
        const auto id = segment(a, b);
        segments_[id].cut = true;
        attach(first, id);
        attach(second, id);
    }

    void load() {
        for (int side = 0; side < 2; ++side) {
            const auto& mesh = *sources_[side];
            const auto groups = coincident_vertices(mesh);
            std::vector<Id> ids(mesh.vertices.size(), none);
            std::size_t cursor = 0;
            for (Id polygon = 0; polygon < mesh.face_count(); ++polygon) {
                for (std::size_t k = 0; k < mesh.face_width(polygon) / 3; ++k, cursor += 3) {
                    Face face{};
                    for (int c = 0; c < 3; ++c) {
                        const auto vertex = mesh.indices[cursor + c];
                        auto& id = ids[groups[vertex]];
                        if (id == none) id = pool_.add(dvec3(mesh.vertices[vertex].position));
                        face.points[c] = id;
                        face.corners[c] = vertex;
                    }
                    if (face.points[0] == face.points[1] || face.points[1] == face.points[2] || face.points[0] == face.points[2])
                        continue;
                    const auto normal = glm::cross(at(face.points[1]) - at(face.points[0]), at(face.points[2]) - at(face.points[0]));
                    const auto length = glm::length(normal);
                    face.normal = length > 0 ? normal / length : dvec3(0);
                    face.polygon = polygon;
                    face.slot = mesh.slot(polygon);
                    face.side = std::uint8_t(side);
                    faces_.push_back(std::move(face));
                }
            }
            source_points_[side] = pool_.points.size();
        }
        for (Id i = 0; i < faces_.size(); ++i) {
            const auto points = faces_[i].points;
            for (int k = 0; k < 3; ++k) attach(i, segment(points[k], points[(k + 1) % 3]));
        }
    }

    // Clip one segment against a coplanar triangle and record the shared part.
    void clip(Id edge_face, Id a, Id b, Id into) {
        const auto& face = faces_[into];
        const auto from = at(a), to = at(b);
        double low = 0, high = 1;
        for (int k = 0; k < 3; ++k) {
            const auto p = at(face.points[k]), q = at(face.points[(k + 1) % 3]);
            const auto inward = glm::normalize(glm::cross(face.normal, q - p));
            double x = glm::dot(from - p, inward), y = glm::dot(to - p, inward);
            if (std::abs(x) <= tolerance_) x = 0;
            if (std::abs(y) <= tolerance_) y = 0;
            if (x < 0 && y < 0) return;
            if (x == 0 && y == 0) continue;
            if (x <= 0 && y <= 0) { // Only one endpoint touches this side.
                if (x == 0) high = std::min(high, 0.);
                else low = std::max(low, 1.);
                continue;
            }
            if (x < 0) low = std::max(low, x / (x - y));
            else if (y < 0) high = std::min(high, x / (x - y));
        }
        if (low > high) return;
        const auto point = [&](double t) { return t <= 0 ? a : t >= 1 ? b : pool_.add(from + (to - from) * t); };
        cut(edge_face, into, point(low), point(high));
    }

    void intersect(Id i, Id j) {
        const std::array ids{i, j};
        std::array<std::array<double, 3>, 2> distance;
        for (int s = 0; s < 2; ++s) {
            const auto& plane = faces_[ids[1 - s]];
            const auto& face = faces_[ids[s]];
            if (plane.normal == dvec3(0)) return;
            int above = 0, below = 0;
            for (int k = 0; k < 3; ++k) {
                double d = 0;
                if (std::ranges::find(plane.points, face.points[k]) == plane.points.end())
                    d = glm::dot(plane.normal, at(face.points[k]) - at(plane.points[0]));
                if (std::abs(d) <= tolerance_) d = 0;
                above += d > 0;
                below += d < 0;
                distance[s][k] = d;
            }
            if (above == 3 || below == 3) return;
        }
        for (int s = 0; s < 2; ++s) if (distance[s] == std::array{0., 0., 0.}) {
            const auto a = faces_[i].points, b = faces_[j].points;
            for (int k = 0; k < 3; ++k) {
                clip(i, a[k], a[(k + 1) % 3], j);
                clip(j, b[k], b[(k + 1) % 3], i);
            }
            return;
        }
        // Each triangle meets the other plane along one interval of the common line.
        std::array<std::vector<Id>, 2> ends;
        for (int s = 0; s < 2; ++s) {
            const auto points = faces_[ids[s]].points;
            for (int k = 0; k < 3; ++k) {
                if (distance[s][k] == 0) ends[s].push_back(points[k]);
                const int n = (k + 1) % 3;
                if (distance[s][k] * distance[s][n] >= 0) continue;
                Id a = points[k], b = points[n];
                double x = distance[s][k], y = distance[s][n];
                if (a > b) { std::swap(a, b); std::swap(x, y); }
                ends[s].push_back(pool_.add(at(a) + (at(b) - at(a)) * (x / (x - y))));
            }
            if (ends[s].empty()) return;
            if (ends[s].size() == 1) ends[s].push_back(ends[s][0]);
        }
        auto line = glm::cross(faces_[i].normal, faces_[j].normal);
        if (glm::length(line) < 1e-9) return;
        line = glm::normalize(line);
        const auto origin = at(ends[0][0]);
        const auto along = [&](Id id) { return glm::dot(at(id) - origin, line); };
        for (auto& pair : ends) if (along(pair[0]) > along(pair[1])) std::swap(pair[0], pair[1]);
        const Id low = along(ends[0][0]) >= along(ends[1][0]) ? ends[0][0] : ends[1][0];
        const Id high = along(ends[0][1]) <= along(ends[1][1]) ? ends[0][1] : ends[1][1];
        if (low != high && along(low) > along(high)) return;
        cut(i, j, low, high);
    }

    bool on_segment(Id point, const Segment& s) const {
        if (point == s.a || point == s.b) return false;
        const auto a = at(s.a), d = at(s.b) - a, p = at(point) - a;
        const auto t = glm::dot(p, d) / glm::dot(d, d);
        if (t <= 0 || t >= 1) return false;
        const auto offset = p - d * t;
        // Wider than the merge distance, so a point merged beside an edge is still found on it.
        return glm::dot(offset, offset) <= 6.25 * tolerance_ * tolerance_;
    }

    struct Frame { dvec3 origin, x, y; double scale; };
    Frame frame(const Face& face) const {
        const auto a = at(face.points[0]), b = at(face.points[1]), c = at(face.points[2]);
        const auto size = std::max({glm::distance(a, b), glm::distance(b, c), glm::distance(c, a)});
        const auto x = glm::normalize(b - a);
        return {a, x / size, glm::cross(face.normal, x) / size, 1 / size};
    }
    static dvec2 flatten(const Frame& f, dvec3 p) { return {glm::dot(p - f.origin, f.x), glm::dot(p - f.origin, f.y)}; }

    // Split segments wherever another point or segment of the same triangle meets them.
    bool refine(Id index, std::vector<Id>& changed) {
        const auto& face = faces_[index];
        if (face.segments.size() == 3 && face.loose.empty() &&
            std::ranges::all_of(face.segments, [&](Id id) { return segments_[id].inner.empty(); })) return false;
        std::vector<Id> points(face.loose);
        for (const auto id : face.segments) {
            points.insert(points.end(), {segments_[id].a, segments_[id].b});
            points.insert(points.end(), segments_[id].inner.begin(), segments_[id].inner.end());
        }
        std::ranges::sort(points);
        points.erase(std::unique(points.begin(), points.end()), points.end());
        const auto plane = frame(face);
        const auto margin = 2.5 * tolerance_ * plane.scale;
        std::vector<std::pair<double, Id>> ordered;
        for (const auto id : points) ordered.emplace_back(flatten(plane, at(id)).x, id);
        std::ranges::sort(ordered);
        bool any = false;
        const auto split = [&](Id id, Id point) {
            auto& inner = segments_[id].inner;
            if (point == segments_[id].a || point == segments_[id].b || std::ranges::find(inner, point) != inner.end()) return;
            inner.push_back(point);
            changed.push_back(id);
            any = true;
        };
        struct Span { double low, high; dvec2 a, b; Id id; };
        std::vector<Span> spans;
        for (const auto id : face.segments) {
            const auto a = flatten(plane, at(segments_[id].a)), b = flatten(plane, at(segments_[id].b));
            const auto low = std::min(a.x, b.x) - margin, high = std::max(a.x, b.x) + margin;
            for (auto it = std::lower_bound(ordered.begin(), ordered.end(), std::pair{low, Id(0)});
                 it != ordered.end() && it->first <= high; ++it)
                if (on_segment(it->second, segments_[id])) split(id, it->second);
            spans.push_back({low, high, a, b, id});
        }
        std::ranges::sort(spans, {}, &Span::low);
        for (std::size_t i = 0; i < spans.size(); ++i) for (std::size_t j = i + 1; j < spans.size() && spans[j].low <= spans[i].high; ++j) {
            const auto& s = spans[i];
            const auto& t = spans[j];
            if (std::max(s.a.y, s.b.y) < std::min(t.a.y, t.b.y) || std::max(t.a.y, t.b.y) < std::min(s.a.y, s.b.y)) continue;
            const auto& u = segments_[s.id];
            const auto& v = segments_[t.id];
            if (u.a == v.a || u.a == v.b || u.b == v.a || u.b == v.b) continue;
            if (orient(s.a, s.b, t.a) * orient(s.a, s.b, t.b) >= 0 || orient(t.a, t.b, s.a) * orient(t.a, t.b, s.b) >= 0) continue;
            // Nearly collinear overlaps are split at their ends, never at an ill-conditioned crossing.
            if (on_segment(v.a, u) || on_segment(v.b, u) || on_segment(u.a, v) || on_segment(u.b, v)) continue;
            // Already met at a shared inner point.
            if (std::ranges::any_of(u.inner, [&](Id id) { return std::ranges::find(v.inner, id) != v.inner.end(); })) continue;
            const auto d = s.b - s.a, e = t.b - t.a;
            const auto x = ((t.a.x - s.a.x) * e.y - (t.a.y - s.a.y) * e.x) / (d.x * e.y - d.y * e.x);
            const auto point = pool_.add(at(u.a) + (at(u.b) - at(u.a)) * x);
            split(s.id, point);
            split(t.id, point);
        }
        return any;
    }

    void refine_all() {
        std::vector<Id> active(faces_.size());
        std::iota(active.begin(), active.end(), 0u);
        for (int round = 0; !active.empty(); ++round) {
            if (round == 24) throw std::runtime_error("The cut lines did not settle");
            if (check_) check_();
            std::vector<Id> changed, next;
            for (const auto face : active) refine(face, changed);
            for (const auto id : changed) next.insert(next.end(), segments_[id].faces.begin(), segments_[id].faces.end());
            std::ranges::sort(next);
            next.erase(std::unique(next.begin(), next.end()), next.end());
            active = std::move(next);
        }
        for (auto& s : segments_) {
            const auto a = at(s.a), d = at(s.b) - a;
            std::ranges::sort(s.inner, {}, [&](Id id) { return glm::dot(at(id) - a, d); });
        }
    }

    void retriangulate() {
        for (Id index = 0; index < faces_.size(); ++index) {
            if (check_ && index % 4096 == 0) check_();
            const auto& face = faces_[index];
            const bool whole = face.segments.size() == 3 && face.loose.empty() &&
                std::ranges::all_of(face.segments, [&](Id id) { return segments_[id].inner.empty(); });
            if (whole) {
                pieces_.push_back({face.points, index});
                continue;
            }
            if (face.normal == dvec3(0)) throw std::runtime_error("A degenerate triangle meets the cut");
            const auto plane = frame(face);
            std::vector<Id> ids;
            std::vector<unsigned> sides;
            std::vector<dvec2> points;
            std::unordered_map<Id, int> local;
            const auto add = [&](Id id, dvec2 point, unsigned side) {
                const auto [entry, added] = local.try_emplace(id, int(ids.size()));
                if (!added) throw std::runtime_error("A cut folds onto its triangle outline");
                ids.push_back(id);
                sides.push_back(side);
                points.push_back(point);
            };
            const std::array corners{flatten(plane, at(face.points[0])), flatten(plane, at(face.points[1])),
                                     flatten(plane, at(face.points[2]))};
            for (int k = 0; k < 3; ++k) {
                const auto a = face.points[k], b = face.points[(k + 1) % 3];
                add(a, corners[k], (1u << k) | (1u << ((k + 2) % 3)));
                const auto direction = corners[(k + 1) % 3] - corners[k];
                const auto length = glm::length(direction);
                const dvec2 outward{direction.y / length, -direction.x / length};
                auto inner = segments_[segment_ids_.at(pair_key(a, b))].inner;
                if (a > b) std::ranges::reverse(inner);
                for (const auto id : inner) {
                    // A bow far below the tolerance keeps collinear outline points strictly convex.
                    const auto t = std::clamp(glm::dot(flatten(plane, at(id)) - corners[k], direction) / (length * length), 0., 1.);
                    add(id, corners[k] + direction * t + outward * (2 * tolerance_ * plane.scale * t * (1 - t)), 1u << k);
                }
            }
            const int outline = int(ids.size());
            std::vector<Id> interior(face.loose);
            for (std::size_t s = 3; s < face.segments.size(); ++s) {
                const auto& seg = segments_[face.segments[s]];
                interior.insert(interior.end(), {seg.a, seg.b});
                interior.insert(interior.end(), seg.inner.begin(), seg.inner.end());
            }
            std::ranges::sort(interior);
            interior.erase(std::unique(interior.begin(), interior.end()), interior.end());
            for (const auto id : interior) if (!local.contains(id)) add(id, flatten(plane, at(id)), 0);
            std::set<std::array<int, 2>> constraints;
            for (std::size_t s = 3; s < face.segments.size(); ++s) {
                const auto& seg = segments_[face.segments[s]];
                std::vector<Id> chain{seg.a};
                chain.insert(chain.end(), seg.inner.begin(), seg.inner.end());
                chain.push_back(seg.b);
                for (std::size_t k = 1; k < chain.size(); ++k) {
                    const int a = local.at(chain[k - 1]), b = local.at(chain[k]);
                    if (sides[a] & sides[b]) continue; // Already an outline edge.
                    constraints.insert({std::min(a, b), std::max(a, b)});
                }
            }
            const Triangulation mesh(points, sides, outline, {constraints.begin(), constraints.end()});
            for (const auto& t : mesh.triangles()) pieces_.push_back({{ids[t[0]], ids[t[1]], ids[t[2]]}, index});
        }
    }

    dvec3 center(const Piece& piece) const { return (at(piece.points[0]) + at(piece.points[1]) + at(piece.points[2])) / 3.; }
    double signed_volume(const Piece& piece) const {
        return glm::dot(at(piece.points[0]) - at(0), glm::cross(at(piece.points[1]) - at(0), at(piece.points[2]) - at(0))) / 6;
    }
    double area(const Piece& piece) const {
        return glm::length(glm::cross(at(piece.points[1]) - at(piece.points[0]), at(piece.points[2]) - at(piece.points[0]))) / 2;
    }

    enum Place : std::uint8_t { outside, inside, same, opposite };

    std::vector<Place> classify() {
        std::unordered_set<std::uint64_t> barriers;
        for (const auto& s : segments_) if (s.cut) {
            auto previous = s.a;
            for (const auto id : s.inner) { barriers.insert(pair_key(previous, id)); previous = id; }
            barriers.insert(pair_key(previous, s.b));
        }
        cut_edges = barriers.size();
        std::vector<Id> parent(pieces_.size());
        std::iota(parent.begin(), parent.end(), 0u);
        const auto root = [&](Id i) {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        std::array<std::unordered_map<std::uint64_t, Id>, 2> edges;
        for (Id i = 0; i < pieces_.size(); ++i) for (int k = 0; k < 3; ++k) {
            const auto key = pair_key(pieces_[i].points[k], pieces_[i].points[(k + 1) % 3]);
            if (barriers.contains(key)) continue;
            const auto [entry, added] = edges[faces_[pieces_[i].face].side].try_emplace(key, i);
            if (!added) parent[root(i)] = root(entry->second);
        }
        std::vector<Id> sample(pieces_.size(), none);
        std::vector<double> largest(pieces_.size());
        for (Id i = 0; i < pieces_.size(); ++i) {
            const auto r = root(i);
            const auto size = area(pieces_[i]);
            if (sample[r] == none || size > largest[r]) { sample[r] = i; largest[r] = size; }
        }
        std::array<std::vector<Box>, 2> boxes;
        std::array<std::vector<Id>, 2> members;
        for (Id i = 0; i < faces_.size(); ++i) {
            Box box;
            for (const auto id : faces_[i].points) box.add(at(id));
            boxes[faces_[i].side].push_back(box);
            members[faces_[i].side].push_back(i);
        }
        const std::array trees{BoxTree(boxes[0]), BoxTree(boxes[1])};
        std::vector<Place> place(pieces_.size());
        std::size_t visited = 0;
        for (Id i = 0; i < pieces_.size(); ++i) {
            if (parent[i] != i) continue;
            if (check_ && ++visited % 64 == 0) check_();
            const auto& piece = pieces_[sample[i]];
            const auto& own = faces_[piece.face];
            const auto point = center(piece);
            const int other = 1 - own.side;
            // Coincident surfaces are separated from the rest by their own outlines.
            std::optional<Place> on;
            Box probe{point - dvec3(tolerance_ * 2), point + dvec3(tolerance_ * 2)};
            trees[other].query(probe, [&](Id n) {
                const auto& face = faces_[members[other][n]];
                if (on || std::abs(glm::dot(face.normal, point - at(face.points[0]))) > tolerance_ * 2 ||
                    std::abs(glm::dot(face.normal, own.normal)) < .99) return;
                for (int k = 0; k < 3; ++k) {
                    const auto a = at(face.points[k]), b = at(face.points[(k + 1) % 3]);
                    if (glm::dot(glm::normalize(glm::cross(face.normal, b - a)), point - a) < -tolerance_) return;
                }
                on = glm::dot(face.normal, own.normal) > 0 ? same : opposite;
            });
            if (on) { place[i] = *on; continue; }
            // Solid angle seen from the sample. Unlike a ray, it cannot graze an edge.
            double angle = 0;
            for (const auto n : members[other]) {
                const auto& face = faces_[n];
                const auto a = at(face.points[0]) - point, b = at(face.points[1]) - point, c = at(face.points[2]) - point;
                const double x = glm::length(a), y = glm::length(b), z = glm::length(c);
                angle += 2 * std::atan2(glm::dot(a, glm::cross(b, c)),
                    x * y * z + glm::dot(a, b) * z + glm::dot(b, c) * x + glm::dot(c, a) * y);
            }
            const double winding = angle / (4 * 3.14159265358979323846);
            if (std::abs(winding - std::round(winding)) > .2) throw std::runtime_error("A region cannot be classified");
            place[i] = winding > .5 ? inside : outside;
        }
        for (Id i = 0; i < pieces_.size(); ++i) place[i] = place[root(i)];
        return place;
    }

public:
    std::size_t cut_edges{}, removed{};
    Solver(const Mesh& first, const Mesh& second, double tolerance, const std::function<void()>& check)
        : sources_{&first, &second}, check_(check), tolerance_(tolerance), pool_(tolerance) {}

    BooleanResult run(BooleanMode mode, std::span<const std::uint32_t> second_slots) {
        load();
        if (faces_.empty()) throw std::runtime_error("No usable triangles");
        {
            std::vector<Box> boxes;
            std::vector<Id> members;
            for (Id i = 0; i < faces_.size(); ++i) if (faces_[i].side == 1) {
                Box box;
                for (const auto id : faces_[i].points) box.add(at(id));
                boxes.push_back(box);
                members.push_back(i);
            }
            const BoxTree tree(boxes);
            for (Id i = 0; i < faces_.size() && faces_[i].side == 0; ++i) {
                if (check_ && i % 1024 == 0) check_();
                Box box;
                for (const auto id : faces_[i].points) box.add(at(id));
                box.low -= dvec3(tolerance_ * 2);
                box.high += dvec3(tolerance_ * 2);
                std::vector<Id> near;
                tree.query(box, [&](Id n) { near.push_back(members[n]); });
                std::ranges::sort(near);
                for (const auto j : near) intersect(i, j);
            }
        }
        refine_all();
        retriangulate();
        const auto place = classify();
        std::array<double, 2> total{};
        double united = 0, shared = 0;
        std::vector<Piece> kept;
        for (Id i = 0; i < pieces_.size(); ++i) {
            const auto side = faces_[pieces_[i].face].side;
            const auto volume = signed_volume(pieces_[i]);
            total[side] += volume;
            const bool from_first = side == 0 && place[i] == same;
            if (place[i] == outside || from_first) united += volume;
            if (place[i] == inside || from_first) shared += volume;
            bool keep = false, flip = false;
            if (mode == BooleanMode::unite) keep = place[i] == outside || from_first;
            else if (mode == BooleanMode::intersection) keep = place[i] == inside || from_first;
            else if (side == 0) keep = place[i] == outside || place[i] == opposite;
            else keep = flip = place[i] == inside;
            if (!keep) continue;
            auto piece = pieces_[i];
            if (flip) std::swap(piece.points[1], piece.points[2]);
            kept.push_back(piece);
        }
        // Inclusion and exclusion must agree, which catches a misclassified region.
        if (std::abs(united + shared - total[0] - total[1]) > 1e-5 * (std::abs(total[0]) + std::abs(total[1])))
            throw std::runtime_error("The volumes do not balance");
        return finish(kept, mode, second_slots, total);
    }

    BooleanResult run_exact(BooleanMode mode, std::span<const std::uint32_t> second_slots, bool overlapping) {
        load();
        if (faces_.empty()) throw std::runtime_error("No usable triangles");
        std::vector<std::array<Id, 3>> faces;
        std::vector<std::uint8_t> sides;
        std::array<double, 2> total{};
        for (const auto& face : faces_) {
            faces.push_back(face.points);
            sides.push_back(face.side);
            total[face.side] += signed_volume({face.points, 0});
        }
        // Flush faces would leave films as thin as their rounding. The operand is moved clear of them, outward
        // to merge or cut through, inward to intersect. The weld below brings the cut back within the tolerance.
        const auto count = Id(pool_.points.size());
        auto points = pool_.points;
        std::vector<Id> origin;
        {
            const auto push = clearance(mode == BooleanMode::intersection ? -1 : 1);
            std::unordered_map<Id, Id> moved;
            for (std::size_t i = 0; i < faces.size(); ++i) if (sides[i]) for (auto& id : faces[i]) {
                const auto shift = push.find(id);
                if (shift == push.end()) continue;
                const auto [entry, added] = moved.try_emplace(id, Id(points.size()));
                if (added) {
                    points.push_back(points[id] + shift->second);
                    origin.push_back(id);
                }
                id = entry->second;
            }
        }
        auto cut = exact_cut(points, faces, sides, mode, overlapping, check_);
        cut_edges = cut.cut_edges;
        pool_.points = std::move(cut.points);
        std::vector<Id> place(pool_.points.size(), none);
        PointPool weld(4 * tolerance_);
        std::vector<Id> owner;
        const auto each = [&](auto visit) { for (auto& piece : cut.pieces) for (auto& id : piece.points) visit(id); };
        each([&](Id& id) {
            if (id >= count && id < count + origin.size()) id = origin[id - count];
            if (id < count && place[id] == none) { place[id] = id; weld.insert(at(id)); owner.push_back(id); }
        });
        each([&](Id& id) {
            if (place[id] == none) {
                const auto found = weld.add(at(id));
                if (found == owner.size()) owner.push_back(id);
                place[id] = owner[found];
            }
            id = place[id];
        });
        std::vector<Piece> kept;
        for (const auto& piece : cut.pieces) {
            const auto& p = piece.points;
            if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
            kept.push_back({p, piece.face});
            if (mode == BooleanMode::difference && sides[piece.face]) std::swap(kept.back().points[1], kept.back().points[2]);
        }
        settle(kept);
        drop_films(kept);
        auto result = finish(kept, mode, second_slots, total);
        result.exact = true;
        result.overlaps = cut.overlaps;
        return result;
    }

private:
    BooleanResult finish(std::vector<Piece>& kept, BooleanMode mode, std::span<const std::uint32_t> second_slots,
                         const std::array<double, 2>& total) {
        settle(kept);
        simplify(kept, mode);
        settle(kept);
        std::unordered_map<std::uint64_t, int> open;
        double volume = 0;
        for (const auto& piece : kept) {
            volume += signed_volume(piece);
            for (int k = 0; k < 3; ++k) {
                const auto a = piece.points[k], b = piece.points[(k + 1) % 3];
                open[pair_key(a, b)] += a < b ? 1 : -1;
            }
        }
        if (std::ranges::any_of(open, [](const auto& edge) { return edge.second != 0; }))
            throw std::runtime_error("The result has openings");
        BooleanResult result;
        result.mesh = build(kept, mode, second_slots);
        result.volume = volume;
        result.first_volume = total[0];
        result.second_volume = total[1];
        result.tolerance = tolerance_;
        result.cut_edges = cut_edges;
        result.removed_vertices = removed;
        return result;
    }

    // Moves along the normals for the points of operand faces lying flush with the first mesh.
    std::unordered_map<Id, dvec3> clearance(double way) const {
        std::vector<Box> boxes;
        const auto bounds = [&](const Face& face) {
            Box box;
            for (const auto id : face.points) box.add(at(id));
            box.low -= dvec3(tolerance_ * 2);
            box.high += dvec3(tolerance_ * 2);
            return box;
        };
        Id first = 0;
        for (; first < faces_.size() && faces_[first].side == 0; ++first) boxes.push_back(bounds(faces_[first]));
        const BoxTree tree(boxes);
        std::unordered_map<Id, std::vector<dvec3>> normals;
        for (Id i = first; i < faces_.size(); ++i) {
            const auto& face = faces_[i];
            if (face.normal == dvec3(0)) continue;
            bool flush = false;
            tree.query(bounds(face), [&](Id n) {
                const auto& other = faces_[n];
                if (flush || std::abs(glm::dot(face.normal, other.normal)) < .999) return;
                const auto within = [&](const Face& plane, const Face& points) {
                    return std::ranges::all_of(points.points, [&](Id id) {
                        return std::abs(glm::dot(plane.normal, at(id) - at(plane.points[0]))) <= 2 * tolerance_;
                    });
                };
                flush = within(face, other) || within(other, face);
            });
            if (!flush) continue;
            for (const auto id : face.points) {
                auto& list = normals[id];
                if (std::ranges::none_of(list, [&](dvec3 n) { return glm::dot(n, face.normal) > .9999; })) list.push_back(face.normal);
            }
        }
        std::unordered_map<Id, dvec3> result;
        const double distance = 1.5 * tolerance_;
        for (const auto& [id, list] : normals) {
            dvec3 move(0);
            for (int pass = 0; pass < 8; ++pass) for (const auto& n : list)
                move += n * std::max(0., distance - glm::dot(n, move));
            const auto length = glm::length(move);
            result.emplace(id, move * way * (length > 2 * distance ? 2 * distance / length : 1));
        }
        return result;
    }

    // Cancel folded sheets, then turn triangles flatter than the tolerance into a split of their neighbour.
    void settle(std::vector<Piece>& pieces) const {
        const auto limit = 4 * tolerance_;
        const auto cancel = [&] {
            std::map<std::array<Id, 3>, std::vector<Id>> same;
            for (Id i = 0; i < pieces.size(); ++i) {
                auto key = pieces[i].points;
                if (std::ranges::none_of(key, [&](Id id) { return id >= source_points_[1]; }) && !faces_cut(pieces[i])) continue;
                std::ranges::sort(key);
                same[key].push_back(i);
            }
            std::vector<bool> dead(pieces.size());
            const auto turn = [&](const Piece& p) {
                const auto low = std::ranges::min_element(p.points) - p.points.begin();
                return p.points[(low + 1) % 3] < p.points[(low + 2) % 3];
            };
            for (const auto& [key, list] : same) for (std::size_t i = 0; i < list.size(); ++i) for (auto j = i + 1; j < list.size(); ++j)
                if (!dead[list[i]] && !dead[list[j]] && turn(pieces[list[i]]) != turn(pieces[list[j]])) dead[list[i]] = dead[list[j]] = true;
            std::size_t out = 0;
            for (std::size_t i = 0; i < pieces.size(); ++i) if (!dead[i]) pieces[out++] = pieces[i];
            pieces.resize(out);
        };
        cancel();
        const auto thickness = [&](Id x, Id y, Id z) {
            const auto size = std::max({glm::distance(at(x), at(y)), glm::distance(at(y), at(z)), glm::distance(at(z), at(x))});
            return size > 0 ? glm::length(glm::cross(at(y) - at(x), at(z) - at(x))) / size : 0;
        };
        double reach = 0;
        for (const auto& p : pieces) for (const auto id : p.points) reach = std::max({reach, std::abs(at(id).x), std::abs(at(id).y), std::abs(at(id).z)});
        const auto resolution = reach * 2.4e-7;
        std::vector<Id> pending;
        const auto needle = [&](Id i) {
            const auto& p = pieces[i].points;
            const auto height = thickness(p[0], p[1], p[2]);
            // Single precision can reverse a thinner triangle, even one that comes from an earlier cut.
            return height <= limit && (faces_cut(pieces[i]) || height <= resolution);
        };
        for (Id i = 0; i < pieces.size(); ++i) if (needle(i)) pending.push_back(i);
        if (pending.empty()) return;
        std::unordered_multimap<std::uint64_t, Id> edges;
        edges.reserve(pieces.size() * 3);
        for (Id i = 0; i < pieces.size(); ++i) for (int k = 0; k < 3; ++k)
            edges.emplace(directed(pieces[i].points[k], pieces[i].points[(k + 1) % 3]), i);
        const auto drop = [&](Id a, Id b, Id piece) {
            for (auto [i, end] = edges.equal_range(directed(a, b)); i != end; ++i) if (i->second == piece) { edges.erase(i); return; }
        };
        for (std::size_t budget = pending.size() * 32; !pending.empty() && budget; --budget) {
            const auto i = pending.back();
            pending.pop_back();
            const auto p = pieces[i].points;
            int longest = 0;
            for (int k = 1; k < 3; ++k)
                if (glm::distance(at(p[k]), at(p[(k + 1) % 3])) > glm::distance(at(p[longest]), at(p[(longest + 1) % 3]))) longest = k;
            const auto a = p[longest], b = p[(longest + 1) % 3], c = p[(longest + 2) % 3];
            const auto along = at(b) - at(a);
            const auto length = glm::length(along);
            if (length <= 0 || glm::length(glm::cross(along, at(c) - at(a))) > limit * length) continue;
            if (edges.count(directed(b, a)) != 1 || edges.count(directed(a, b)) != 1) continue;
            const auto j = edges.find(directed(b, a))->second;
            const auto& q = pieces[j].points;
            const auto d = q[0] != a && q[0] != b ? q[0] : q[1] != a && q[1] != b ? q[1] : q[2];
            if (d == c || edges.contains(directed(c, d)) || edges.contains(directed(d, c))) continue;
            // A thick neighbour absorbs the needle. Among needles, comparing heights would only follow rounding noise:
            // wait for the neighbour, except back to back, where a shorter common edge gives each its own thick side.
            if (thickness(a, d, b) > limit) {
                if (std::min(thickness(a, d, c), thickness(d, b, c)) <= thickness(a, b, c)) continue;
            } else if (const auto place = glm::dot(at(d) - at(a), along) / (length * length);
                       place <= 1e-9 || place >= 1 - 1e-9 || glm::distance(at(c), at(d)) >= length * (1 - 1e-9)) continue;
            for (int k = 0; k < 3; ++k) {
                drop(p[k], p[(k + 1) % 3], i);
                drop(pieces[j].points[k], pieces[j].points[(k + 1) % 3], j);
            }
            pieces[i] = {{a, d, c}, pieces[j].face};
            pieces[j] = {{d, b, c}, pieces[j].face};
            for (const auto n : {i, j}) {
                for (int k = 0; k < 3; ++k) edges.emplace(directed(pieces[n].points[k], pieces[n].points[(k + 1) % 3]), n);
                pending.push_back(n);
            }
            // Points along one line give a row of needles. The next one can now reach a thick neighbour.
            for (const auto n : {i, j}) for (int k = 0; k < 3; ++k)
                if (const auto next = edges.find(directed(pieces[n].points[(k + 1) % 3], pieces[n].points[k])); next != edges.end() && needle(next->second))
                    pending.push_back(next->second);
        }
        cancel();
    }
    // Separate parts thinner than the tolerance are what is left of two surfaces that only touched.
    void drop_films(std::vector<Piece>& pieces) const {
        std::vector<Id> parent(pool_.points.size());
        std::iota(parent.begin(), parent.end(), 0u);
        const auto root = [&](Id i) {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        for (const auto& p : pieces) for (int k = 1; k < 3; ++k) parent[root(p.points[0])] = root(p.points[k]);
        std::unordered_map<Id, dvec2> parts; // Volume and area.
        for (const auto& p : pieces) parts[root(p.points[0])] += dvec2(signed_volume(p), area(p));
        std::erase_if(pieces, [&](const Piece& p) {
            const auto part = parts.at(root(p.points[0]));
            return std::abs(part.x) <= part.y * 2 * tolerance_;
        });
    }
    bool faces_cut(const Piece& piece) const {
        const auto& own = faces_[piece.face].points;
        return std::ranges::any_of(piece.points, [&](Id id) { return std::ranges::find(own, id) == own.end(); });
    }

    // UVs may bend along a quad's diagonal. Only flat, affine polygons can be remeshed as one region.
    std::vector<Id> regions() const {
        std::vector<Id> result(faces_.size());
        for (Id i = 0; i < faces_.size(); ++i) {
            result[i] = i;
            if (!i || faces_[i - 1].side != faces_[i].side || faces_[i - 1].polygon != faces_[i].polygon) continue;
            const auto& a = faces_[i - 1];
            const auto& b = faces_[i];
            if (glm::dot(a.normal, b.normal) < 1 - 1e-12) continue;
            const auto& mesh = *sources_[a.side];
            const auto extra = b.corners[2];
            const auto w = weights(a, dvec3(mesh.vertices[extra].position));
            const auto near = [&](auto pick, double limit) {
                const auto value = pick(a.corners[0]) * float(w.x) + pick(a.corners[1]) * float(w.y) + pick(a.corners[2]) * float(w.z);
                const auto delta = value - pick(extra);
                return glm::dot(delta, delta) <= limit * limit;
            };
            if (!near([&](Id v) { return mesh.vertices[v].uv; }, 1e-4) ||
                !near([&](Id v) { return mesh.vertices[v].normal; }, 1e-3) ||
                !near([&](Id v) { return glm::vec2(mesh.vertices[v].mask, 0); }, 1e-3)) continue;
            if (!std::ranges::all_of(Mesh::extra_uvs(), [&](auto layer) {
                    return (mesh.*layer).empty() || near([&](Id v) { return (mesh.*layer)[v]; }, 1e-4); })) continue;
            if (!mesh.colors.empty() && !near([&](Id v) { return mesh.colors[v]; }, 1e-3)) continue;
            result[i] = result[i - 1];
        }
        return result;
    }

    dvec3 weights(const Face& face, dvec3 point) const {
        const auto a = at(face.points[0]), u = at(face.points[1]) - a, v = at(face.points[2]) - a, p = point - a;
        const double uu = glm::dot(u, u), uv = glm::dot(u, v), vv = glm::dot(v, v), pu = glm::dot(p, u), pv = glm::dot(p, v);
        const double det = uu * vv - uv * uv;
        if (det <= 0) return {1, 0, 0};
        const double y = (vv * pu - uv * pv) / det, z = (uu * pv - uv * pu) / det;
        return {1 - y - z, y, z};
    }

    // Drop points that only exist because the other operand's triangulation or a diagonal crossed here.
    void simplify(std::vector<Piece>& pieces, BooleanMode) {
        const auto region = regions();
        region_ = region;
        std::unordered_map<Id, std::vector<Id>> fans;
        std::unordered_set<std::uint64_t> links;
        const auto original = source_points_[1];
        for (Id i = 0; i < pieces.size(); ++i) for (int k = 0; k < 3; ++k) {
            if (pieces[i].points[k] >= original) fans[pieces[i].points[k]].push_back(i);
            links.insert(pair_key(pieces[i].points[k], pieces[i].points[(k + 1) % 3]));
        }
        std::vector<bool> dead(pieces.size());
        std::vector<Id> order;
        for (const auto& [id, list] : fans) order.push_back(id);
        std::ranges::sort(order);
        for (int pass = 0; pass < 3; ++pass) {
            std::size_t before = removed;
            for (const auto vertex : order) {
                auto& list = fans[vertex];
                std::erase_if(list, [&](Id i) {
                    return dead[i] || std::ranges::find(pieces[i].points, vertex) == pieces[i].points.end();
                });
                if (list.empty() || list.size() > 64) continue;
                std::map<Id, std::vector<Id>> groups;
                for (const auto i : list) groups[region[pieces[i].face]].push_back(i);
                if (groups.size() > 2) continue;
                struct Patch { std::vector<Id> loop; Id face; };
                std::vector<Patch> patches;
                bool valid = true;
                for (const auto& [id, members] : groups) {
                    std::unordered_map<Id, Id> next;
                    std::unordered_set<Id> ends;
                    for (const auto i : members) {
                        const auto& p = pieces[i].points;
                        const int k = p[0] == vertex ? 0 : p[1] == vertex ? 1 : 2;
                        valid &= next.emplace(p[(k + 1) % 3], p[(k + 2) % 3]).second;
                        ends.insert(p[(k + 2) % 3]);
                    }
                    auto start = next.begin()->first;
                    if (groups.size() == 2) {
                        std::size_t starts = 0;
                        for (const auto& [from, to] : next) if (!ends.contains(from)) { start = from; ++starts; }
                        valid &= starts == 1;
                    }
                    Patch patch{{start}, pieces[members.front()].face};
                    auto cursor = start;
                    while (valid && next.contains(cursor)) {
                        cursor = next.at(cursor);
                        if (cursor == start) break;
                        patch.loop.push_back(cursor);
                        if (patch.loop.size() > members.size() + 1) valid = false;
                    }
                    valid &= patch.loop.size() == members.size() + (groups.size() == 2 ? 1 : 0);
                    patches.push_back(std::move(patch));
                }
                if (!valid) continue;
                if (patches.size() == 2) {
                    const auto a = patches[0].loop.front(), b = patches[0].loop.back();
                    if (patches[1].loop.front() != b || patches[1].loop.back() != a || a == b ||
                        links.contains(pair_key(a, b))) continue;
                    if (!on_segment(vertex, {std::min(a, b), std::max(a, b), {}, {}, false})) continue;
                }
                std::vector<Piece> fresh;
                for (const auto& patch : patches) if (!fill(patch.loop, patch.face, fresh, links)) { valid = false; break; }
                if (!valid || fresh.size() > list.size()) continue;
                for (const auto i : list) {
                    dead[i] = true;
                    for (int k = 0; k < 3; ++k) if (pieces[i].points[k] != vertex) links.erase(pair_key(vertex, pieces[i].points[k]));
                }
                for (const auto& piece : fresh) {
                    const auto id = Id(pieces.size());
                    pieces.push_back(piece);
                    dead.push_back(false);
                    for (int k = 0; k < 3; ++k) {
                        links.insert(pair_key(piece.points[k], piece.points[(k + 1) % 3]));
                        if (piece.points[k] >= original) fans[piece.points[k]].push_back(id);
                    }
                }
                ++removed;
            }
            if (before == removed) break;
        }
        std::size_t out = 0;
        for (std::size_t i = 0; i < pieces.size(); ++i) if (!dead[i]) pieces[out++] = pieces[i];
        pieces.resize(out);
    }

    // Ear clipping, best angle first. New diagonals must not duplicate an existing edge.
    bool fill(std::vector<Id> loop, Id face, std::vector<Piece>& output, const std::unordered_set<std::uint64_t>& links) const {
        const auto plane = frame(faces_[face]);
        double turn = 0;
        for (std::size_t i = 1; i + 1 < loop.size(); ++i) {
            const auto a = flatten(plane, at(loop[0])), b = flatten(plane, at(loop[i])), c = flatten(plane, at(loop[i + 1]));
            turn += (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        }
        const int winding = turn > 0 ? 1 : -1; // Difference cutters are stored reversed.
        while (loop.size() > 3) {
            const auto n = loop.size();
            std::size_t best = n;
            double quality = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const auto a = loop[(i + n - 1) % n], b = loop[i], c = loop[(i + 1) % n];
                if (links.contains(pair_key(a, c))) continue;
                const auto x = flatten(plane, at(a)), y = flatten(plane, at(b)), z = flatten(plane, at(c));
                const double height = winding * ((y.x - x.x) * (z.y - x.y) - (y.y - x.y) * (z.x - x.x)) /
                    std::max({glm::distance(x, y), glm::distance(y, z), glm::distance(z, x)});
                if (height <= 2 * tolerance_ * plane.scale) continue;
                bool blocked = false;
                for (std::size_t j = 0; j < n && !blocked; ++j) {
                    const auto id = loop[j];
                    if (id == a || id == b || id == c) continue;
                    const auto p = flatten(plane, at(id));
                    blocked = orient(x, y, p) * winding >= 0 && orient(y, z, p) * winding >= 0 && orient(z, x, p) * winding >= 0;
                }
                const double score = height / std::max({glm::distance(x, y), glm::distance(y, z), glm::distance(z, x)});
                if (!blocked && score > quality) { quality = score; best = i; }
            }
            if (best == n) return false;
            output.push_back({{loop[(best + n - 1) % n], loop[best], loop[(best + 1) % n]}, face});
            loop.erase(loop.begin() + std::ptrdiff_t(best));
        }
        const auto x = flatten(plane, at(loop[0])), y = flatten(plane, at(loop[1])), z = flatten(plane, at(loop[2]));
        if (winding * ((y.x - x.x) * (z.y - x.y) - (y.y - x.y) * (z.x - x.x)) <= 2 * tolerance_ * plane.scale *
            std::max({glm::distance(x, y), glm::distance(y, z), glm::distance(z, x)})) return false;
        output.push_back({{loop[0], loop[1], loop[2]}, face});
        return true;
    }

    std::vector<Id> region_;

    Mesh build(const std::vector<Piece>& pieces, BooleanMode mode, std::span<const std::uint32_t> second_slots) const {
        Mesh out;
        const auto& first = *sources_[0];
        const auto& second = *sources_[1];
        const bool colors = !first.colors.empty() || !second.colors.empty();
        constexpr auto layers = Mesh::extra_uvs();
        out.uv_present = first.uv_present || second.uv_present;
        out.custom_normals = true;
        struct Corner {
            glm::vec3 normal;
            glm::vec2 uv, uv1, uv2, uv3;
            glm::vec4 color;
            float mask;
        };
        const auto read = [&](const Mesh& mesh, Id v) {
            const auto& vertex = mesh.vertices[v];
            const auto layer = [&](const auto& values) { return values.empty() ? vertex.uv : values[v]; };
            return Corner{vertex.normal, vertex.uv, layer(mesh.uv1), layer(mesh.uv2), layer(mesh.uv3),
                          mesh.colors.empty() ? glm::vec4(1) : mesh.colors[v], vertex.mask};
        };
        const auto blend = [](const Corner& a, const Corner& b, float t) {
            return Corner{glm::mix(a.normal, b.normal, t), glm::mix(a.uv, b.uv, t), glm::mix(a.uv1, b.uv1, t),
                          glm::mix(a.uv2, b.uv2, t), glm::mix(a.uv3, b.uv3, t),
                          glm::mix(a.color, b.color, t), glm::mix(a.mask, b.mask, t)};
        };
        std::map<std::array<std::uint32_t, 17>, Id> vertices;
        for (const auto& piece : pieces) {
            const auto& face = faces_[piece.face];
            const auto& mesh = *sources_[face.side];
            const bool flip = mode == BooleanMode::difference && face.side == 1;
            for (const auto id : piece.points) {
                Corner corner{};
                int known = -1, edge = -1;
                for (int k = 0; k < 3; ++k) if (face.points[k] == id) known = k;
                if (known >= 0) corner = read(mesh, face.corners[known]);
                else {
                    double nearest = 16 * tolerance_ * tolerance_;
                    for (int k = 0; k < 3; ++k) {
                        const auto from = at(face.points[k]), along = at(face.points[(k + 1) % 3]) - from, offset = at(id) - from;
                        const auto t = std::clamp(glm::dot(offset, along) / glm::dot(along, along), 0., 1.);
                        const auto gap = offset - along * t;
                        if (glm::dot(gap, gap) <= nearest) { nearest = glm::dot(gap, gap); edge = k; }
                    }
                    if (edge >= 0) { // Same rounding from both triangles along a shared edge.
                        auto a = edge, b = (edge + 1) % 3;
                        if (face.corners[a] > face.corners[b]) std::swap(a, b);
                        const auto from = at(face.points[a]), along = at(face.points[b]) - from;
                        corner = blend(read(mesh, face.corners[a]), read(mesh, face.corners[b]),
                                       float(glm::dot(at(id) - from, along) / glm::dot(along, along)));
                    } else {
                        const auto w = weights(face, at(id));
                        const auto a = read(mesh, face.corners[0]), b = read(mesh, face.corners[1]), c = read(mesh, face.corners[2]);
                        const auto mix = [&](auto member) {
                            return a.*member * float(w.x) + b.*member * float(w.y) + c.*member * float(w.z);
                        };
                        corner = {mix(&Corner::normal), mix(&Corner::uv), mix(&Corner::uv1), mix(&Corner::uv2), mix(&Corner::uv3), mix(&Corner::color), mix(&Corner::mask)};
                    }
                    const auto length = glm::length(corner.normal);
                    corner.normal = length > 1e-6f ? corner.normal / length : glm::vec3(face.normal);
                    corner.color = glm::clamp(corner.color, 0.f, 1.f);
                    corner.mask = glm::clamp(corner.mask, 0.f, 1.f);
                }
                if (flip) corner.normal = -corner.normal;
                corner.normal += glm::vec3(0);
                std::array<std::uint32_t, 17> key{id};
                std::array<float, 16> values{corner.normal.x, corner.normal.y, corner.normal.z, corner.uv.x, corner.uv.y,
                    corner.uv1.x, corner.uv1.y, corner.uv2.x, corner.uv2.y, corner.uv3.x, corner.uv3.y, corner.color.x, corner.color.y, corner.color.z, corner.color.w, corner.mask};
                std::memcpy(key.data() + 1, values.data(), sizeof values);
                const auto [entry, added] = vertices.try_emplace(key, Id(out.vertices.size()));
                if (added) {
                    if (out.vertices.size() >= mesh_vertex_limit) throw std::runtime_error("Too many vertices");
                    out.vertices.push_back({glm::vec3(at(id)), corner.normal, corner.uv, corner.mask});
                    if (colors) out.colors.push_back(corner.color);
                    const std::array coordinates{corner.uv1, corner.uv2, corner.uv3};
                    for (std::size_t k = 0; k < layers.size(); ++k)
                        if (!(first.*layers[k]).empty() || !(second.*layers[k]).empty()) (out.*layers[k]).push_back(coordinates[k]);
                }
                out.indices.push_back(entry->second);
            }
            const auto slot = face.side == 1 && !second_slots.empty() ? second_slots[face.slot] : face.slot;
            out.face_materials.push_back(slot);
        }
        if (std::ranges::all_of(out.face_materials, [](auto slot) { return slot == 0; })) out.face_materials.clear();
        return out;
    }
};

bool closed(const Mesh& mesh) { return measure_closed(mesh).open_edges == 0; }

} // namespace

ClosedReport measure_closed(const Mesh& mesh) {
    ClosedReport report;
    if (mesh.indices.empty()) return report;
    const auto ids = coincident_vertices(mesh);
    std::vector<Id> parent(ids.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Id i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    std::vector<std::uint64_t> edges;
    edges.reserve(mesh.indices.size());
    const dvec3 origin(mesh.vertices[mesh.indices[0]].position);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const std::array p{ids[mesh.indices[i]], ids[mesh.indices[i + 1]], ids[mesh.indices[i + 2]]};
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
        const auto a = dvec3(mesh.vertices[p[0]].position) - origin, b = dvec3(mesh.vertices[p[1]].position) - origin,
                   c = dvec3(mesh.vertices[p[2]].position) - origin;
        report.volume += glm::dot(a, glm::cross(b, c)) / 6;
        report.area += glm::length(glm::cross(b - a, c - a)) / 2;
        for (int k = 0; k < 3; ++k) {
            const auto from = p[k], to = p[(k + 1) % 3];
            // The low bit stores the direction, so opposite uses sort side by side.
            edges.push_back(pair_key(from, to) << 1 | std::uint64_t(from < to));
            parent[root(from)] = root(to);
        }
    }
    std::ranges::sort(edges);
    for (std::size_t i = 0; i < edges.size();) {
        const auto key = edges[i] >> 1;
        int balance = 0;
        for (; i < edges.size() && edges[i] >> 1 == key; ++i) balance += edges[i] & 1 ? 1 : -1;
        if (balance && report.samples.size() < 8)
            report.samples.push_back((mesh.vertices[key >> 32].position + mesh.vertices[Id(key)].position) * .5f);
        report.open_edges += std::size_t(std::abs(balance));
    }
    std::vector<bool> used(ids.size());
    for (const auto index : mesh.indices) {
        const auto r = root(ids[index]);
        if (!used[r]) { used[r] = true; ++report.components; }
    }
    return report;
}

BooleanResult mesh_boolean(const Mesh& first, const Mesh& second, BooleanMode mode,
                           std::span<const std::uint32_t> second_slots, const std::function<void()>& check,
                           double tolerance) {
    if (first.indices.empty() || second.indices.empty()) throw std::invalid_argument("Both meshes need triangles");
    for (const auto* mesh : {&first, &second}) {
        auto report = measure_closed(*mesh);
        const std::string name = mesh == &first ? "The base" : "The operand";
        if (report.open_edges)
            throw BooleanInputError(name + " mesh has " + std::to_string(report.open_edges) + " open edges. Close it first",
                                    mesh == &second, std::move(report.samples));
        if (report.volume <= 0)
            throw BooleanInputError(name + " mesh is inside out. Reverse its polygons first", mesh == &second, {});
    }
    Box box;
    for (const auto* mesh : {&first, &second}) for (const auto& v : mesh->vertices) box.add(dvec3(v.position));
    // Float inputs carry about 1e-7 of relative error once transformed.
    const double size = glm::length(box.high - box.low);
    const double distance = tolerance > 0 ? std::clamp(tolerance, size * 1e-7, size * .01) : size * 1e-6;
    const bool overlapping = [&] {
        std::vector<dvec3> points;
        std::vector<std::array<Id, 3>> faces;
        for (const auto& v : second.vertices) points.emplace_back(v.position);
        for (std::size_t i = 0; i < second.indices.size(); i += 3) faces.push_back({second.indices[i], second.indices[i + 1], second.indices[i + 2]});
        return overlaps_itself(points, faces, check);
    }();
    if (!overlapping) try {
        return Solver(first, second, distance, check).run(mode, second_slots);
    } catch (const std::runtime_error&) {
    }
    return Solver(first, second, distance, check).run_exact(mode, second_slots, overlapping);
}

} // namespace meshshade
