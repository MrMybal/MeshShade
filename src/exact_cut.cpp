// SPDX-License-Identifier: GPL-3.0-or-later
// Exact arrangement of two triangle sets. Input points sit on an integer grid of 2^28 steps from the
// centre, cut points are homogeneous integers, and rounding only picks the fast path of each predicate.
// Neighbouring triangles therefore always agree on a cut, and the pieces kept by winding always close.
//
// Bits needed: normals 59, plane offsets 89, edge-plane points 120/90, three-plane points 210/180.
#include "exact_cut.hpp"
#include "box_tree.hpp"
#include "parallel.hpp"
#include "wide_int.hpp"

#include <glm/geometric.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace meshshade {
namespace {
using glm::dvec2;
using glm::dvec3;
using Id = std::uint32_t;
using Grid = std::array<std::int64_t, 3>;
constexpr Id none = UINT32_MAX;
constexpr double grid_limit = 268435455; // 2^28 - 1.
constexpr double cut_error = 2.4e-7;     // Rounding of a homogeneous point below 2^28.

std::uint64_t pair_key(Id a, Id b) { return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b); }

// Residues modulo 2^61 - 1 identify a rational point whatever its common factor.
constexpr std::uint64_t prime = (std::uint64_t(1) << 61) - 1;
std::uint64_t fold(std::uint64_t x) { x = (x & prime) + (x >> 61); return x >= prime ? x - prime : x; }
std::uint64_t times(std::uint64_t a, std::uint64_t b) {
    std::uint64_t high = 0;
    const auto low = multiply_wide(a, b, high);
    return fold((low & prime) + ((low >> 61) | (high << 3)));
}
template<int N>
std::uint64_t residue(const Wide<N>& value) {
    const auto size = value.negative() ? -value : value;
    std::uint64_t result = 0;
    for (int i = N - 1; i >= 0; --i) result = fold(times(result, 8) + fold(size.v[i])); // 2^64 = 8.
    return value.negative() && result ? prime - result : result;
}
std::uint64_t inverse(std::uint64_t value) {
    std::uint64_t result = 1;
    for (auto power = prime - 2; power; power >>= 1, value = times(value, value))
        if (power & 1) result = times(result, value);
    return result;
}

struct Rational {
    std::array<Wide<4>, 3> x;
    Wide<3> w;
};

struct Plane {
    Grid normal{};
    Wide<2> offset;
    int axis = -1; // Largest normal component, or -1 for a flat triangle.
    int u = 0, v = 1; // Projection keeping the triangle counter-clockwise.
};

// Line carrying a cut: another triangle's plane, or one of its edges when both are coplanar.
struct Support { Id a = none, b = none, plane = none; };

struct Cut {
    Id a, b;
    Support support;
};

class Arrangement {
public:
    std::vector<dvec3> near;       // Grid coordinates, rounded for cut points.
    std::vector<Grid> grid;        // Input points.
    std::vector<Rational> exact;   // Cut points, after the input points.
    std::vector<std::array<Id, 3>> faces;
    std::vector<Plane> planes;

    double error(Id id) const { return id < grid.size() ? 0 : cut_error; }
    Wide<4> coordinate(Id id, int axis) const { return id < grid.size() ? Wide<4>(grid[id][axis]) : exact[id - grid.size()].x[axis]; }
    Wide<3> weight(Id id) const { return id < grid.size() ? Wide<3>(1) : exact[id - grid.size()].w; }

    // Input points first. Equal grid points share the first index.
    Id add_input(const Grid& point) {
        std::uint64_t hash = 0;
        for (const auto x : point) hash = mix(hash, residue(Wide<1>(x)));
        for (auto [i, end] = lookup_.equal_range(hash); i != end; ++i) if (grid[i->second] == point) {
            grid.push_back(point);
            near.emplace_back(point[0], point[1], point[2]);
            return i->second;
        }
        const auto id = Id(grid.size());
        grid.push_back(point);
        near.emplace_back(point[0], point[1], point[2]);
        lookup_.emplace(hash, id);
        return id;
    }
    Id add(Rational point) {
        if (point.w.negative()) {
            for (auto& x : point.x) x = -x;
            point.w = -point.w;
        }
        const auto scale = inverse(residue(point.w));
        std::uint64_t hash = 0;
        for (const auto& x : point.x) hash = mix(hash, times(residue(x), scale));
        for (auto [i, end] = lookup_.equal_range(hash); i != end; ++i) {
            const auto id = i->second;
            bool same = true;
            for (int k = 0; k < 3 && same; ++k)
                same = multiply<7>(coordinate(id, k), point.w) == multiply<7>(point.x[k], weight(id));
            if (same) return id;
        }
        const auto id = Id(near.size());
        const auto w = point.w.approximate();
        near.emplace_back(point.x[0].approximate() / w, point.x[1].approximate() / w, point.x[2].approximate() / w);
        exact.push_back(point);
        lookup_.emplace(hash, id);
        return id;
    }

    Plane plane(const std::array<Id, 3>& face) const {
        const auto &a = grid[face[0]], &b = grid[face[1]], &c = grid[face[2]];
        Plane result;
        double largest = 0;
        for (int k = 0; k < 3; ++k) {
            const int i = (k + 1) % 3, j = (k + 2) % 3;
            result.normal[k] = (b[i] - a[i]) * (c[j] - a[j]) - (b[j] - a[j]) * (c[i] - a[i]);
            result.offset = result.offset + multiply<2>(Wide<1>(result.normal[k]), Wide<1>(a[k]));
            if (std::abs(double(result.normal[k])) > largest) {
                largest = std::abs(double(result.normal[k]));
                result.axis = k;
            }
        }
        if (result.axis >= 0) {
            result.u = (result.axis + 1) % 3;
            result.v = (result.axis + 2) % 3;
            if (result.normal[result.axis] < 0) std::swap(result.u, result.v);
        }
        return result;
    }

    // Side of an input point relative to the plane of a face.
    int side(Id face, Id point) const {
        const auto& p = planes[face];
        const auto& from = grid[faces[face][0]];
        const auto& at = grid[point];
        double sum = 0, size = 0;
        for (int k = 0; k < 3; ++k) {
            const auto term = double(p.normal[k]) * double(at[k] - from[k]);
            sum += term;
            size += std::abs(term);
        }
        if (std::abs(sum) > size * 1e-14) return sum > 0 ? 1 : -1;
        Wide<2> total;
        for (int k = 0; k < 3; ++k) total = total + multiply<2>(Wide<1>(p.normal[k]), Wide<1>(at[k] - from[k]));
        return total.sign();
    }

    int orient(Id a, Id b, Id c, int u, int v) const {
        if (a == b || b == c || a == c) return 0;
        const auto &p = near[a], &q = near[b], &r = near[c];
        const double x1 = p[u] - r[u], y1 = p[v] - r[v], x2 = q[u] - r[u], y2 = q[v] - r[v];
        const double left = x1 * y2, right = y1 * x2, value = left - right;
        const double slack = error(a) + error(b) + error(c);
        const double bound = slack * (std::abs(x1) + std::abs(y1) + std::abs(x2) + std::abs(y2) + slack) +
            1e-15 * (std::abs(left) + std::abs(right));
        if (std::abs(value) > bound) return value > 0 ? 1 : -1;
        if (a < grid.size() && b < grid.size() && c < grid.size()) {
            const auto &i = grid[a], &j = grid[b], &k = grid[c];
            const auto area = (i[u] - k[u]) * (j[v] - k[v]) - (i[v] - k[v]) * (j[u] - k[u]);
            return area > 0 ? 1 : area < 0 ? -1 : 0;
        }
        const auto minor = [&](Id m, Id n) {
            return multiply<7>(coordinate(m, u), coordinate(n, v)) - multiply<7>(coordinate(m, v), coordinate(n, u));
        };
        return (multiply<10>(minor(b, c), weight(a)) - multiply<10>(minor(a, c), weight(b)) + multiply<10>(minor(a, b), weight(c))).sign();
    }

    // Order along any common line.
    int compare(Id a, Id b) const {
        if (a == b) return 0;
        for (int k = 0; k < 3; ++k) {
            const auto delta = near[a][k] - near[b][k];
            if (std::abs(delta) > error(a) + error(b)) return delta > 0 ? 1 : -1;
            if (a < grid.size() && b < grid.size()) continue;
            if (const auto sign = (multiply<7>(coordinate(a, k), weight(b)) - multiply<7>(coordinate(b, k), weight(a))).sign()) return sign;
        }
        return 0;
    }

    Id edge_plane(Id a, Id b, Id face) {
        if (a > b) std::swap(a, b);
        const auto& p = planes[face];
        const auto &from = grid[a], &to = grid[b], &origin = grid[faces[face][0]];
        Wide<2> part, whole;
        for (int k = 0; k < 3; ++k) {
            part = part + multiply<2>(Wide<1>(p.normal[k]), Wide<1>(origin[k] - from[k]));
            whole = whole + multiply<2>(Wide<1>(p.normal[k]), Wide<1>(to[k] - from[k]));
        }
        return on_edge(from, to, part, whole);
    }
    // Two coplanar edges, seen in the projection of their plane.
    Id edge_edge(Id a, Id b, Id c, Id d, const Plane& plane) {
        const auto cross = [&](const Grid& p, const Grid& q, const Grid& r, const Grid& s) {
            return Wide<2>((q[plane.u] - p[plane.u]) * (s[plane.v] - r[plane.v]) - (q[plane.v] - p[plane.v]) * (s[plane.u] - r[plane.u]));
        };
        return on_edge(grid[a], grid[b], cross(grid[a], grid[c], grid[c], grid[d]), cross(grid[a], grid[b], grid[c], grid[d]));
    }
    Id three_planes(Id a, Id b, Id c) {
        const std::array<const Plane*, 3> p{&planes[a], &planes[b], &planes[c]};
        Rational result;
        for (int i = 0; i < 3; ++i) {
            const auto &m = p[(i + 1) % 3]->normal, &n = p[(i + 2) % 3]->normal;
            for (int k = 0; k < 3; ++k) {
                const int x = (k + 1) % 3, y = (k + 2) % 3;
                const auto cross = multiply<2>(Wide<1>(m[x]), Wide<1>(n[y])) - multiply<2>(Wide<1>(m[y]), Wide<1>(n[x]));
                result.x[k] = result.x[k] + multiply<4>(cross, p[i]->offset);
                if (!i) result.w = result.w + multiply<3>(cross, Wide<1>(p[0]->normal[k]));
            }
        }
        if (!result.w.sign()) throw std::runtime_error("Parallel cuts were expected to cross");
        return add(result);
    }
    Id crossing(Id face, const Support& s, const Support& t) {
        if (s.plane != none && t.plane != none) return three_planes(face, s.plane, t.plane);
        if (s.plane != none) return edge_plane(t.a, t.b, s.plane);
        if (t.plane != none) return edge_plane(s.a, s.b, t.plane);
        return edge_edge(s.a, s.b, t.a, t.b, planes[face]);
    }

private:
    std::unordered_multimap<std::uint64_t, Id> lookup_;

    static std::uint64_t mix(std::uint64_t hash, std::uint64_t value) { return times(hash + 0x51ed270b0a1f39c1ull % prime, 0x9e3779b97f4a7c15ull % prime) ^ value; }
    Id on_edge(const Grid& from, const Grid& to, const Wide<2>& part, const Wide<2>& whole) {
        if (!whole.sign()) throw std::runtime_error("Parallel edges were expected to cross");
        Rational point;
        for (int k = 0; k < 3; ++k)
            point.x[k] = Wide<4>(multiply<2>(whole, Wide<1>(from[k])) + multiply<2>(part, Wide<1>(to[k] - from[k])));
        point.w = Wide<3>(whole);
        return add(point);
    }
};

// Constrained triangulation of the cuts of one face. Crossing cuts create their shared point on the way.
class Sheet {
    struct Cell { std::array<int, 3> v, near; };
    Arrangement& world_;
    const Id face_;
    const int u_, v_;
    std::vector<Id> ids_;
    std::vector<Cell> cells_;
    std::vector<int> cell_of_;
    std::unordered_map<Id, int> local_;
    std::unordered_map<std::uint64_t, Support> fixed_;
    int last_ = 0;

    int orient(int a, int b, int c) const { return world_.orient(ids_[a], ids_[b], ids_[c], u_, v_); }
    static int slot(const Cell& cell, int vertex) { return cell.v[0] == vertex ? 0 : cell.v[1] == vertex ? 1 : 2; }
    int across(int t, int k) const { // Corner facing edge k from the other side.
        const auto& other = cells_[cells_[t].near[k]];
        for (int i = 0; i < 3; ++i) if (other.near[i] == t && other.v[(i + 1) % 3] == cells_[t].v[(k + 2) % 3]) return i;
        throw std::runtime_error("Broken cut topology");
    }
    void relink(int cell, int from, int to, int a, int b) {
        if (cell < 0) return;
        auto& c = cells_[cell];
        for (int i = 0; i < 3; ++i)
            if (c.near[i] == from && c.v[(i + 1) % 3] == b && c.v[(i + 2) % 3] == a) { c.near[i] = to; return; }
    }

    bool convex(int t, int k) const {
        if (cells_[t].near[k] < 0) return false;
        const auto& a = cells_[t];
        const int p = a.v[k], q = a.v[(k + 1) % 3], r = a.v[(k + 2) % 3], s = cells_[a.near[k]].v[across(t, k)];
        return orient(p, q, s) > 0 && orient(p, s, r) > 0;
    }
    void flip(int t, int k) {
        const auto a = cells_[t];
        const int o = a.near[k], j = across(t, k);
        const auto b = cells_[o];
        const int p = a.v[k], q = a.v[(k + 1) % 3], r = a.v[(k + 2) % 3], s = b.v[j];
        const int pq = a.near[(k + 2) % 3], rp = a.near[(k + 1) % 3];
        const int sq = b.near[(j + 1) % 3], rs = b.near[(j + 2) % 3]; // b is (s, r, q).
        cells_[t] = {{p, q, s}, {sq, o, pq}};
        cells_[o] = {{p, s, r}, {rs, rp, t}};
        relink(sq, o, t, q, s);
        relink(rp, t, o, r, p);
        cell_of_[p] = cell_of_[q] = cell_of_[s] = t;
        cell_of_[r] = o;
    }

    bool rounder(int p, int q, int r, int s) const { // Rough Delaunay test: only the triangle shapes depend on it.
        const auto at = [&](int i) { const auto& x = world_.near[ids_[i]]; return dvec2(x[u_], x[v_]); };
        const auto d = at(s), a = at(p) - d, b = at(q) - d, c = at(r) - d;
        const double aa = glm::dot(a, a), bb = glm::dot(b, b), cc = glm::dot(c, c);
        const double x = aa * (b.x * c.y - b.y * c.x), y = bb * (c.x * a.y - c.y * a.x), z = cc * (a.x * b.y - a.y * b.x);
        return x + y + z > 1e-12 * (std::abs(x) + std::abs(y) + std::abs(z));
    }
    void legalize(std::vector<std::pair<int, int>>& pending) {
        std::size_t budget = 64 * cells_.size() + 1024;
        while (!pending.empty() && budget--) {
            const auto [t, vertex] = pending.back();
            pending.pop_back();
            const auto& cell = cells_[t];
            if (std::ranges::find(cell.v, vertex) == cell.v.end()) continue;
            const int k = slot(cell, vertex), o = cell.near[k];
            if (o < 0) continue;
            const int q = cell.v[(k + 1) % 3], r = cell.v[(k + 2) % 3];
            if (fixed_.contains(pair_key(q, r)) || !rounder(vertex, q, r, cells_[o].v[across(t, k)]) || !convex(t, k)) continue;
            flip(t, k);
            pending.emplace_back(t, vertex);
            pending.emplace_back(o, vertex);
        }
        pending.clear();
    }

    // Cell containing a point and the edge it lies on, or -1.
    std::pair<int, int> locate(int point) const {
        const auto test = [&](int t, int& edge) {
            edge = -1;
            for (int k = 0; k < 3; ++k) {
                const int side = orient(cells_[t].v[(k + 1) % 3], cells_[t].v[(k + 2) % 3], point);
                if (side < 0) { edge = k; return false; }
                if (!side) edge = k;
            }
            return true;
        };
        int t = last_, edge = -1;
        for (std::size_t steps = 0; steps < cells_.size() + 8; ++steps) {
            if (test(t, edge)) return {t, edge};
            t = cells_[t].near[edge];
            if (t < 0) break;
        }
        for (t = 0; t < int(cells_.size()); ++t) if (test(t, edge)) return {t, edge};
        throw std::runtime_error("A cut point left its triangle");
    }

    int insert(Id id) {
        const auto [entry, added] = local_.try_emplace(id, int(ids_.size()));
        if (!added) return entry->second;
        const int m = entry->second;
        ids_.push_back(id);
        cell_of_.push_back(0);
        const auto [t, edge] = locate(m);
        const auto old = cells_[t];
        std::vector<std::pair<int, int>> pending;
        const int f = int(cells_.size()), g = f + 1;
        if (edge < 0) {
            const auto [a, b, c] = old.v;
            cells_[t] = {{m, a, b}, {old.near[2], f, g}};
            cells_.push_back({{m, b, c}, {old.near[0], g, t}});
            cells_.push_back({{m, c, a}, {old.near[1], t, f}});
            relink(old.near[0], t, f, b, c);
            relink(old.near[1], t, g, c, a);
            cell_of_[m] = cell_of_[a] = cell_of_[b] = t;
            cell_of_[c] = f;
            for (const int cell : {t, f, g}) pending.emplace_back(cell, m);
        } else {
            const int p = old.v[edge], q = old.v[(edge + 1) % 3], r = old.v[(edge + 2) % 3], o = old.near[edge];
            const int pq = old.near[(edge + 2) % 3], rp = old.near[(edge + 1) % 3];
            const int j = o < 0 ? -1 : across(t, edge);
            cells_[t] = {{m, p, q}, {pq, o < 0 ? -1 : g, f}};
            cells_.push_back({{m, r, p}, {rp, t, o}});
            relink(rp, t, f, r, p);
            cell_of_[m] = cell_of_[p] = cell_of_[q] = t;
            cell_of_[r] = f;
            for (const int cell : {t, f}) pending.emplace_back(cell, m);
            if (o >= 0) {
                const auto other = cells_[o]; // (s, r, q)
                const int s = other.v[j], sq = other.near[(j + 1) % 3], rs = other.near[(j + 2) % 3];
                cells_[o] = {{m, s, r}, {rs, f, g}};
                cells_.push_back({{m, q, s}, {sq, o, t}});
                relink(sq, o, g, q, s);
                cell_of_[s] = o;
                for (const int cell : {o, g}) pending.emplace_back(cell, m);
            }
            if (const auto line = fixed_.find(pair_key(q, r)); line != fixed_.end()) {
                const auto support = line->second;
                fixed_.erase(line);
                fixed_.emplace(pair_key(q, m), support);
                fixed_.emplace(pair_key(m, r), support);
            }
        }
        last_ = t;
        legalize(pending);
        return m;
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

    // Follow the line a-b by one existing or new edge. Returns the vertex reached, or a after adding a crossing.
    int advance(int a, int b, const Support& support) {
        int reached = -1, t = -1, k = -1;
        around(a, [&](int cell, int corner) {
            const int q = cells_[cell].v[(corner + 1) % 3], r = cells_[cell].v[(corner + 2) % 3];
            if (q == b || r == b) { reached = b; return true; }
            const int right = orient(a, b, q), left = orient(a, b, r);
            for (const auto [side, vertex] : {std::pair{right, q}, std::pair{left, r}})
                if (!side && world_.compare(ids_[a], ids_[vertex]) * world_.compare(ids_[vertex], ids_[b]) > 0) { reached = vertex; return true; }
            if (right >= 0 || left <= 0) return false;
            t = cell;
            k = corner;
            return true;
        });
        if (reached >= 0) {
            fixed_.try_emplace(pair_key(a, reached), support);
            return reached;
        }
        if (t < 0) throw std::runtime_error("A cut line cannot be followed");
        std::deque<std::array<int, 2>> crossed;
        for (;;) {
            const int q = cells_[t].v[(k + 1) % 3], r = cells_[t].v[(k + 2) % 3];
            if (const auto line = fixed_.find(pair_key(q, r)); line != fixed_.end()) {
                insert(world_.crossing(face_, support, line->second));
                return a;
            }
            crossed.push_back({q, r});
            const int o = cells_[t].near[k];
            if (o < 0) throw std::runtime_error("A cut line leaves its triangle");
            const int j = across(t, k), s = cells_[o].v[j];
            t = o;
            const int side = s == b ? 0 : orient(a, b, s);
            if (!side) { reached = s; break; }
            // The cell is (s, r, q). Leave through s-r when s is on the right, through q-s otherwise.
            k = side < 0 ? (j + 2) % 3 : (j + 1) % 3;
        }
        std::size_t budget = 256 + 64 * crossed.size() * crossed.size();
        while (!crossed.empty()) {
            if (!budget--) throw std::runtime_error("A cut line did not settle");
            const auto [q, r] = crossed.front();
            crossed.pop_front();
            int cell = -1, corner = -1;
            around(q, [&](int c, int i) {
                if (cells_[c].v[(i + 1) % 3] != r) return false;
                cell = c;
                corner = (i + 2) % 3;
                return true;
            });
            if (cell < 0) throw std::runtime_error("Lost a crossed edge");
            if (!convex(cell, corner)) { crossed.push_back({q, r}); continue; }
            const int p = cells_[cell].v[corner], s = cells_[cells_[cell].near[corner]].v[across(cell, corner)];
            flip(cell, corner);
            if (p == a || p == reached || s == a || s == reached) continue;
            if (orient(a, reached, p) * orient(a, reached, s) < 0) crossed.push_back({p, s});
        }
        fixed_.try_emplace(pair_key(a, reached), support);
        return reached;
    }

public:
    Sheet(Arrangement& world, Id face) : world_(world), face_(face), u_(world.planes[face].u), v_(world.planes[face].v) {
        for (const auto id : world.faces[face]) {
            local_.emplace(id, int(ids_.size()));
            ids_.push_back(id);
        }
        cells_.push_back({{0, 1, 2}, {-1, -1, -1}});
        cell_of_.assign(3, 0);
    }
    void cut(const std::vector<Id>& loose, const std::vector<Cut>& cuts) {
        for (const auto id : loose) insert(id);
        for (const auto& c : cuts) { insert(c.a); insert(c.b); }
        for (const auto& c : cuts) {
            int from = insert(c.a);
            const int to = insert(c.b);
            while (from != to) from = advance(from, to, c.support);
        }
        std::vector<std::pair<int, int>> pending;
        for (int t = 0; t < int(cells_.size()); ++t) for (const int v : cells_[t].v) pending.emplace_back(t, v);
        legalize(pending);
    }
    void collect(std::vector<ExactCut::Piece>& pieces, std::unordered_set<std::uint64_t>& barriers) const {
        for (const auto& cell : cells_) pieces.push_back({{ids_[cell.v[0]], ids_[cell.v[1]], ids_[cell.v[2]]}, face_});
        for (const auto& [key, support] : fixed_) barriers.insert(pair_key(ids_[Id(key >> 32)], ids_[Id(key)]));
    }
};

// Interior point of a piece, on the plane of its face, given by two projected coordinates.
template<int X, int W>
struct Sample {
    Wide<X> u, v;
    Wide<W> w;
    dvec2 near;
    double error;
};

class Cutter {
    Arrangement world_;
    std::span<const std::uint8_t> sides_;
    const BooleanMode mode_;
    const std::function<void()>& check_;
    std::vector<Id> source_;         // Input face of each stored face.
    std::vector<std::uint8_t> side_;
    std::vector<Box> boxes_;
    std::array<std::vector<Id>, 2> members_;
    std::array<std::optional<BoxTree>, 2> trees_;
    std::array<std::vector<Box>, 2> tree_boxes_;

    struct Retry {};

    bool solid(int first, int second) const {
        const bool a = first > 0, b = second > 0;
        return mode_ == BooleanMode::unite ? a || b : mode_ == BooleanMode::intersection ? a && b : a && !b;
    }

    std::vector<std::vector<Cut>> cuts_;
    std::vector<std::vector<Id>> loose_;

    bool corner(Id face, Id point) const { return std::ranges::find(world_.faces[face], point) != world_.faces[face].end(); }
    void touch(Id face, Id point) { if (!corner(face, point)) loose_[face].push_back(point); }

    // Pairs of active triangles that may meet beyond an ordinary common edge or corner, in a stable order.
    // An operand is only compared with itself in a full pass.
    std::vector<std::array<Id, 2>> candidates(const std::vector<bool>& active, bool full) const {
        const auto count = world_.faces.size();
        std::vector<std::vector<std::array<Id, 2>>> found((count + 511) / 512);
        std::atomic<std::size_t> next{};
        parallel_blocks(std::min<std::size_t>(found.size(), 8), 1, [&](std::size_t, std::size_t) {
            for (auto block = next++; block < found.size(); block = next++)
                for (auto f = Id(block * 512); f < std::min<std::size_t>(count, block * 512 + 512); ++f) {
                    if (!active[f] || world_.planes[f].axis < 0) continue;
                    for (int side = full ? side_[f] : 1; side < 2 && (full || !side_[f]); ++side) trees_[side]->query(boxes_[f], [&](Id n) {
                        const auto g = members_[side][n];
                        if ((g <= f && side == side_[f]) || !active[g] || world_.planes[g].axis < 0) return;
                        if ((side != side_[f] || !neighbours(f, g)) && !apart(f, g)) found[block].push_back({f, g});
                    });
                }
        });
        if (check_) check_();
        std::vector<std::array<Id, 2>> result;
        for (const auto& list : found) result.insert(result.end(), list.begin(), list.end());
        return result;
    }
    // One triangle clearly on a side of the other's plane. A common corner may touch it.
    bool apart(Id f, Id g) const {
        for (const auto [plane, points] : {std::pair{f, g}, std::pair{g, f}}) {
            int above = 0, below = 0, common = 0;
            for (const auto p : world_.faces[points]) {
                if (corner(plane, p)) { ++common; continue; }
                const int side = world_.side(plane, p);
                above += side > 0;
                below += side < 0;
            }
            if (above == 3 || below == 3 || (common == 1 && (above == 2 || below == 2))) return true;
            if (common > 1) continue;
            // Seen along the plane's main axis, an edge with the whole other triangle strictly outside.
            const auto& t = world_.faces[plane];
            const auto& p = world_.planes[plane];
            for (int k = 0; k < 3; ++k) if (std::ranges::all_of(world_.faces[points], [&](Id id) {
                    return corner(plane, id) ? id == t[k] || id == t[(k + 1) % 3] : world_.orient(t[k], t[(k + 1) % 3], id, p.u, p.v) < 0; })) return true;
        }
        return false;
    }

    // Shared part of two triangles.
    void intersect(Id i, Id j) {
        const std::array ids{i, j};
        std::array<std::array<int, 3>, 2> sign;
        for (int s = 0; s < 2; ++s) {
            int above = 0, below = 0;
            for (int k = 0; k < 3; ++k) {
                const auto point = world_.faces[ids[s]][k];
                sign[s][k] = corner(ids[1 - s], point) ? 0 : world_.side(ids[1 - s], point);
                above += sign[s][k] > 0;
                below += sign[s][k] < 0;
            }
            if (above == 3 || below == 3) return;
        }
        if (sign[0] == std::array{0, 0, 0} || sign[1] == std::array{0, 0, 0}) {
            clip(i, j);
            clip(j, i);
            return;
        }
        std::array<std::array<Id, 2>, 2> ends;
        for (int s = 0; s < 2; ++s) {
            const auto& p = world_.faces[ids[s]];
            int count = 0;
            for (int k = 0; k < 3; ++k) {
                const int n = (k + 1) % 3;
                if (!sign[s][k]) ends[s][count++] = p[k];
                if (sign[s][k] * sign[s][n] < 0) ends[s][count++] = world_.edge_plane(p[k], p[n], ids[1 - s]);
            }
            if (count == 1) ends[s][1] = ends[s][0];
            else if (world_.compare(ends[s][0], ends[s][1]) > 0) std::swap(ends[s][0], ends[s][1]);
        }
        const auto low = world_.compare(ends[0][0], ends[1][0]) >= 0 ? ends[0][0] : ends[1][0];
        const auto high = world_.compare(ends[0][1], ends[1][1]) <= 0 ? ends[0][1] : ends[1][1];
        const auto order = world_.compare(low, high);
        if (order > 0) return;
        if (!order) {
            touch(i, low);
            touch(j, low);
        } else {
            cuts_[i].push_back({low, high, {none, none, j}});
            cuts_[j].push_back({low, high, {none, none, i}});
        }
    }

    // Edges of a coplanar triangle inside another one.
    void clip(Id from, Id into) {
        const auto& t = world_.faces[into];
        const auto& plane = world_.planes[into];
        for (int e = 0; e < 3; ++e) {
            const auto a = world_.faces[from][e], b = world_.faces[from][(e + 1) % 3];
            std::array<Id, 10> points;
            std::size_t count = 0;
            std::array<int, 3> p, q;
            for (int k = 0; k < 3; ++k) {
                p[k] = world_.orient(t[k], t[(k + 1) % 3], a, plane.u, plane.v);
                q[k] = world_.orient(t[k], t[(k + 1) % 3], b, plane.u, plane.v);
            }
            if (std::ranges::min(p) >= 0) points[count++] = a;
            if (std::ranges::min(q) >= 0) points[count++] = b;
            for (int k = 0; k < 3; ++k) {
                const auto c = t[k], d = t[(k + 1) % 3];
                const int x = world_.orient(a, b, c, plane.u, plane.v), y = world_.orient(a, b, d, plane.u, plane.v);
                if (!x && world_.compare(a, c) * world_.compare(c, b) > 0) points[count++] = c;
                if (x * y < 0 && p[k] * q[k] < 0) points[count++] = world_.edge_edge(a, b, c, d, plane);
            }
            if (!count) continue;
            auto low = points[0], high = points[0];
            for (std::size_t i = 1; i < count; ++i) {
                if (world_.compare(points[i], low) < 0) low = points[i];
                if (world_.compare(points[i], high) > 0) high = points[i];
            }
            if (low == high) touch(into, low);
            else cuts_[into].push_back({low, high, {a, b, none}});
        }
    }

    // A flat triangle only joins split edges. Its middle point goes to the neighbours, then it can be dropped.
    void spread(const std::unordered_map<std::uint64_t, std::vector<Id>>& edges, std::vector<bool>& active) {
        std::unordered_set<std::uint64_t> seen;
        std::vector<std::array<Id, 3>> pending; // Point, then edge.
        for (Id f = 0; f < world_.faces.size(); ++f) if (world_.planes[f].axis < 0 && active[f]) {
            auto p = world_.faces[f];
            std::ranges::sort(p, [&](Id a, Id b) { return world_.compare(a, b) < 0; });
            pending.push_back({p[1], p[0], p[2]});
        }
        while (!pending.empty()) {
            const auto [point, a, b] = pending.back();
            pending.pop_back();
            if (!seen.insert(pair_key(a, b) * 0x9e3779b97f4a7c15ull ^ point).second) continue;
            const auto found = edges.find(pair_key(a, b));
            if (found == edges.end()) continue;
            for (const auto g : found->second) {
                if (world_.planes[g].axis >= 0) { touch(g, point); continue; }
                active[g] = true;
                const auto& p = world_.faces[g];
                for (int k = 0; k < 3; ++k) {
                    const auto c = p[k], d = p[(k + 1) % 3];
                    if (world_.compare(c, point) * world_.compare(point, d) > 0) pending.push_back({point, c, d});
                }
            }
        }
    }

    template<int X, int W>
    int edge_side(Id a, Id b, const Sample<X, W>& s, int u, int v) const {
        const auto &p = world_.grid[a], &q = world_.grid[b];
        const double dx = double(q[u] - p[u]), dy = double(q[v] - p[v]);
        const double x = s.near.x - double(p[u]), y = s.near.y - double(p[v]);
        const double left = dx * y, right = dy * x;
        if (std::abs(left - right) > s.error * (std::abs(dx) + std::abs(dy)) + 1e-15 * (std::abs(left) + std::abs(right)))
            return left > right ? 1 : -1;
        constexpr int R = std::max(X, W + 1) + 1;
        const auto su = Wide<R>(s.u) - multiply<R>(s.w, Wide<1>(p[u])), sv = Wide<R>(s.v) - multiply<R>(s.w, Wide<1>(p[v]));
        return (multiply<R>(sv, Wide<1>(q[u] - p[u])) - multiply<R>(su, Wide<1>(q[v] - p[v]))).sign();
    }
    // Height of a face above the sampled one, along the projection axis.
    template<int X, int W>
    int height(Id face, Id own, const Sample<X, W>& s, int u, int v, int axis) const {
        const auto &p = world_.planes[face], &o = world_.planes[own];
        const auto estimate = [&](Id f, const Plane& q, double& bound) {
            const auto& at = world_.grid[world_.faces[f][0]];
            const double x = double(q.normal[u]) * (s.near.x - double(at[u])), y = double(q.normal[v]) * (s.near.y - double(at[v]));
            const double n = double(q.normal[axis]), size = std::abs(double(q.normal[u])) + std::abs(double(q.normal[v]));
            bound += (s.error * size + 1e-15 * (std::abs(x) + std::abs(y))) / std::abs(n) + 1e-15 * std::abs(double(at[axis]));
            return double(at[axis]) - (x + y) / n;
        };
        double bound = 0;
        const double first = estimate(face, p, bound), second = estimate(own, o, bound);
        if (std::abs(first - second) > bound * 1.01) return first > second ? 1 : -1;
        constexpr int R = std::max(X + 2, W + 3) + 1;
        const auto top = [&](const Plane& q) {
            return multiply<R>(s.w, q.offset) - multiply<R>(s.u, Wide<1>(q.normal[u])) - multiply<R>(s.v, Wide<1>(q.normal[v]));
        };
        const auto sign = (multiply<R>(top(p), Wide<1>(o.normal[axis])) - multiply<R>(top(o), Wide<1>(p.normal[axis]))).sign();
        return sign * (p.normal[axis] < 0 ? -1 : 1) * (o.normal[axis] < 0 ? -1 : 1);
    }

    struct Around {
        std::array<int, 2> above{}, level{}; // Winding just above the sheet, and the part of it carried by the sheet.
        std::vector<Id> coplanar;
    };
    // Nothing is returned when the sample projects exactly onto an edge.
    template<int X, int W>
    std::optional<Around> look(Id own, const Sample<X, W>& s, bool full) const {
        const auto axis = world_.planes[own].axis, u = (axis + 1) % 3, v = (axis + 2) % 3;
        Around result;
        Box ray;
        dvec3 low, high(1e300);
        low[u] = s.near.x - 1; high[u] = s.near.x + 1;
        low[v] = s.near.y - 1; high[v] = s.near.y + 1;
        low[axis] = boxes_[own].low[axis] - 1;
        ray.add(low);
        ray.add(high);
        bool generic = true;
        for (int side = 0; side < 2; ++side) {
            if (!full && side == side_[own]) continue;
            trees_[side]->query(ray, [&](Id n) {
                const auto face = members_[side][n];
                const auto& plane = world_.planes[face];
                if (!generic || plane.axis < 0) return;
                std::array<int, 3> at;
                const auto& p = world_.faces[face];
                for (int k = 0; k < 3; ++k) at[k] = edge_side(p[k], p[(k + 1) % 3], s, u, v);
                const auto facing = plane.normal[axis];
                if (!facing) { generic &= at != std::array{0, 0, 0}; return; }
                const int sign = facing > 0 ? 1 : -1;
                if (std::ranges::any_of(at, [&](int x) { return x * sign < 0; })) return;
                if (std::ranges::any_of(at, [](int x) { return x == 0; })) { generic = false; return; }
                const int above = face == own ? 0 : height(face, own, s, u, v, axis);
                if (above > 0) result.above[side] += sign;
                if (!above) {
                    result.level[side] += sign;
                    result.coplanar.push_back(face);
                }
            });
        }
        if (!generic) return std::nullopt;
        std::ranges::sort(result.coplanar);
        return result;
    }

    bool keep(Id own, const Around& at, bool full) const {
        const bool up = world_.planes[own].normal[world_.planes[own].axis] > 0;
        const int side = side_[own], other = 1 - side;
        if (full) {
            const bool above = solid(at.above[0], at.above[1]);
            const bool below = solid(at.above[0] + at.level[0], at.above[1] + at.level[1]);
            if (above == below) return false;
            // Several sheets may share this place. The first one facing out stands for all of them.
            for (const auto face : at.coplanar) {
                const bool turned = mode_ == BooleanMode::difference && side_[face] == 1;
                if (((world_.planes[face].normal[world_.planes[own].axis] > 0) != turned) == below) return face == own;
            }
            return false;
        }
        if (side == 1 && !at.coplanar.empty()) return false; // The first operand stands for shared places.
        const int front = up ? at.above[other] : at.above[other] + at.level[other];
        const int back = up ? at.above[other] + at.level[other] : at.above[other];
        return side ? solid(front, 0) != solid(back, 1) : solid(0, front) != solid(1, back);
    }

    template<class Answer>
    bool classify(const ExactCut::Piece& piece, bool full, Answer answer) const {
        const auto own = piece.face;
        const auto axis = world_.planes[own].axis, u = (axis + 1) % 3, v = (axis + 2) % 3;
        const auto &a = world_.near[piece.points[0]], &b = world_.near[piece.points[1]], &c = world_.near[piece.points[2]];
        constexpr double finer = 1048576;
        std::uint32_t random = 0x2545f491u ^ own;
        const auto next = [&] { random = random * 1664525u + 1013904223u; return .2 + double(random >> 8) / 16777216.; };
        for (int attempt = 0; attempt < 6; ++attempt) {
            double x = next(), y = next(), z = next();
            const double total = x + y + z;
            const dvec2 near{std::round((a[u] * x + b[u] * y + c[u] * z) / total * finer), std::round((a[v] * x + b[v] * y + c[v] * z) / total * finer)};
            const Sample<2, 1> s{Wide<2>(std::int64_t(near.x)), Wide<2>(std::int64_t(near.y)), Wide<1>(std::int64_t(finer)), near / finer, 0};
            if (!contains(piece, s, u, v)) continue;
            if (const auto at = look(own, s, full)) return answer(*at);
        }
        // Too thin for the grid: an exact weighted mean always lies inside.
        for (std::int64_t attempt = 0; attempt < 64; ++attempt) {
            const std::array<std::int64_t, 3> parts{1 + attempt % 7, 1 + attempt * 3 % 11, 1 + attempt * 5 % 13};
            Sample<11, 10> s{{}, {}, {}, {}, 0};
            std::array<Wide<3>, 3> w;
            for (int k = 0; k < 3; ++k) w[k] = world_.weight(piece.points[k]);
            for (int k = 0; k < 3; ++k) {
                const auto rest = multiply<7>(multiply<6>(w[(k + 1) % 3], w[(k + 2) % 3]), Wide<1>(parts[k]));
                s.u = s.u + multiply<11>(world_.coordinate(piece.points[k], u), rest);
                s.v = s.v + multiply<11>(world_.coordinate(piece.points[k], v), rest);
                s.w = s.w + multiply<10>(w[k], rest);
            }
            const double total = double(parts[0] + parts[1] + parts[2]);
            s.near = {(a[u] * double(parts[0]) + b[u] * double(parts[1]) + c[u] * double(parts[2])) / total,
                      (a[v] * double(parts[0]) + b[v] * double(parts[1]) + c[v] * double(parts[2])) / total};
            s.error = 2 * cut_error;
            if (const auto at = look(own, s, full)) return answer(*at);
        }
        throw std::runtime_error("A region cannot be classified");
    }
    bool contains(const ExactCut::Piece& piece, const Sample<2, 1>& s, int u, int v) const {
        const int turn = world_.planes[piece.face].normal[world_.planes[piece.face].axis] > 0 ? 1 : -1;
        for (int k = 0; k < 3; ++k) {
            const auto a = piece.points[k], b = piece.points[(k + 1) % 3];
            const auto &p = world_.near[a], &q = world_.near[b];
            const double dx = q[u] - p[u], dy = q[v] - p[v], x = s.near.x - p[u], y = s.near.y - p[v];
            const double left = dx * y, right = dy * x, slack = 2 * cut_error * (std::abs(dx) + std::abs(dy) + std::abs(x) + std::abs(y) + 1);
            if ((left - right) * turn <= slack + 1e-15 * (std::abs(left) + std::abs(right))) return false;
        }
        return true;
    }

    ExactCut attempt(bool full) {
        const auto count = Id(world_.faces.size());
        cuts_.assign(count, {});
        loose_.assign(count, {});
        std::array<Box, 2> bounds;
        for (Id f = 0; f < count; ++f) { bounds[side_[f]].add(boxes_[f].low); bounds[side_[f]].add(boxes_[f].high); }
        const Box shared{glm::max(bounds[0].low, bounds[1].low), glm::min(bounds[0].high, bounds[1].high)};
        std::vector<bool> active(count);
        bool flat = false;
        for (Id f = 0; f < count; ++f) {
            active[f] = full || boxes_[f].touches(shared);
            flat |= active[f] && world_.planes[f].axis < 0;
        }
        ExactCut result;
        result.overlaps = full;
        for (const auto& [f, g] : candidates(active, full)) intersect(f, g);
        if (flat) {
            std::unordered_map<std::uint64_t, std::vector<Id>> edges;
            for (Id f = 0; f < count; ++f) for (int k = 0; k < 3; ++k)
                edges[pair_key(world_.faces[f][k], world_.faces[f][(k + 1) % 3])].push_back(f);
            spread(edges, active);
        }
        std::unordered_set<std::uint64_t> barriers;
        auto& pieces = result.pieces;
        for (Id f = 0; f < count; ++f) {
            if (check_ && f % 1024 == 0) check_();
            if (world_.planes[f].axis < 0) {
                if (!active[f]) pieces.push_back({world_.faces[f], f});
            } else if (cuts_[f].empty() && loose_[f].empty()) pieces.push_back({world_.faces[f], f});
            else {
                Sheet sheet(world_, f);
                sheet.cut(loose_[f], cuts_[f]);
                sheet.collect(pieces, barriers);
            }
        }
        result.cut_edges = barriers.size();

        // Regions between cuts share one answer.
        std::vector<Id> parent(pieces.size());
        std::iota(parent.begin(), parent.end(), 0u);
        const auto root = [&](Id i) {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        struct Side { std::uint64_t key; Id piece; bool forward; };
        std::vector<Side> edges;
        edges.reserve(pieces.size() * 3);
        for (Id i = 0; i < pieces.size(); ++i) for (int k = 0; k < 3; ++k) {
            const auto a = pieces[i].points[k], b = pieces[i].points[(k + 1) % 3];
            if (!barriers.contains(pair_key(a, b))) edges.push_back({pair_key(a, b), i, a < b});
        }
        std::ranges::sort(edges, [&](const Side& a, const Side& b) {
            const auto x = side_[pieces[a.piece].face], y = side_[pieces[b.piece].face];
            return x != y ? x < y : a.key < b.key;
        });
        for (std::size_t i = 0, end = 0; i < edges.size(); i = end) {
            while (end < edges.size() && edges[end].key == edges[i].key && side_[pieces[edges[end].piece].face] == side_[pieces[edges[i].piece].face]) ++end;
            if (full && (end - i != 2 || edges[i].forward == edges[i + 1].forward)) continue;
            for (auto k = i + 1; k < end; ++k) parent[root(edges[i].piece)] = root(edges[k].piece);
        }
        std::vector<Id> sample(pieces.size(), none);
        std::vector<double> largest(pieces.size());
        for (Id i = 0; i < pieces.size(); ++i) {
            if (world_.planes[pieces[i].face].axis < 0) continue;
            const auto r = root(i);
            const auto &a = world_.near[pieces[i].points[0]], &b = world_.near[pieces[i].points[1]], &c = world_.near[pieces[i].points[2]];
            const auto size = glm::length(glm::cross(b - a, c - a));
            if (sample[r] == none || size > largest[r]) { sample[r] = i; largest[r] = size; }
        }
        std::vector<bool> kept(pieces.size());
        std::size_t visited = 0;
        for (Id i = 0; i < pieces.size(); ++i) if (parent[i] == i && sample[i] != none) {
            if (check_ && ++visited % 64 == 0) check_();
            const auto& piece = pieces[sample[i]];
            kept[i] = classify(piece, full, [&](const Around& at) { return keep(piece.face, at, full); });
        }
        std::size_t out = 0;
        edges.clear();
        for (Id i = 0; i < pieces.size(); ++i) if (kept[root(i)]) {
            const auto piece = pieces[i];
            const bool turned = mode_ == BooleanMode::difference && side_[piece.face] == 1;
            for (int k = 0; k < 3; ++k) {
                const auto a = piece.points[k], b = piece.points[(k + 1) % 3];
                edges.push_back({pair_key(a, b), 0, (a < b) != turned});
            }
            pieces[out++] = piece;
        }
        pieces.resize(out);
        std::ranges::sort(edges, {}, &Side::key);
        for (std::size_t i = 0; i < edges.size();) {
            const auto key = edges[i].key;
            int balance = 0;
            for (; i < edges.size() && edges[i].key == key; ++i) balance += edges[i].forward ? 1 : -1;
            if (!balance) continue;
            if (!full) throw Retry{}; // The cut crosses a place where an operand overlaps itself.
            throw std::runtime_error("The result has openings");
        }
        return result;
    }

    // Ordinary neighbours only meet along their common edge.
    bool neighbours(Id f, Id g) const {
        std::array<Id, 2> common{};
        int count = 0;
        for (const auto p : world_.faces[f]) if (corner(g, p)) { if (count < 2) common[count] = p; ++count; }
        if (count != 2) return false;
        const auto apex = [&](Id face) {
            for (const auto p : world_.faces[face]) if (p != common[0] && p != common[1]) return p;
            return none;
        };
        const auto a = apex(f), b = apex(g);
        if (world_.side(f, b)) return true;
        const auto& plane = world_.planes[f];
        return world_.orient(common[0], common[1], a, plane.u, plane.v) * world_.orient(common[0], common[1], b, plane.u, plane.v) < 0;
    }

public:
    Cutter(std::span<const dvec3> points, std::span<const std::array<Id, 3>> faces, std::span<const std::uint8_t> sides,
           BooleanMode mode, const std::function<void()>& check, dvec3& centre, double& scale)
        : sides_(sides), mode_(mode), check_(check) {
        Box box;
        for (const auto& face : faces) for (const auto id : face) box.add(points[id]);
        centre = (box.low + box.high) * .5;
        const auto half = (box.high - box.low) * .5;
        scale = std::exp2(std::floor(std::log2(grid_limit / std::max({half.x, half.y, half.z, 1e-30}))));
        std::vector<Id> ids(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto p = glm::clamp((points[i] - centre) * scale, dvec3(-grid_limit), dvec3(grid_limit));
            ids[i] = world_.add_input({std::llround(p.x), std::llround(p.y), std::llround(p.z)});
        }
        for (Id f = 0; f < faces.size(); ++f) {
            const std::array face{ids[faces[f][0]], ids[faces[f][1]], ids[faces[f][2]]};
            if (face[0] == face[1] || face[1] == face[2] || face[0] == face[2]) continue;
            world_.faces.push_back(face);
            world_.planes.push_back(world_.plane(face));
            source_.push_back(f);
            side_.push_back(sides[f]);
            Box bounds;
            for (const auto id : face) bounds.add(world_.near[id]);
            boxes_.push_back(bounds);
            members_[sides[f]].push_back(Id(boxes_.size() - 1));
            tree_boxes_[sides[f]].push_back(bounds);
        }
        for (int side = 0; side < 2; ++side) trees_[side].emplace(tree_boxes_[side]);
    }

    ExactCut run(bool overlapping) {
        ExactCut result;
        try { result = attempt(overlapping); }
        catch (const Retry&) { result = attempt(true); }
        for (auto& piece : result.pieces) piece.face = source_[piece.face];
        return result;
    }
    const std::vector<dvec3>& near() const { return world_.near; }

    // Every sheet of the second set has the outside in front and one layer behind.
    bool simple() {
        const auto count = Id(world_.faces.size());
        cuts_.assign(count, {});
        loose_.assign(count, {});
        for (const auto& [f, g] : candidates(std::vector<bool>(count, true), true)) {
            intersect(f, g);
            if (!cuts_[f].empty() || !cuts_[g].empty() || !loose_[f].empty() || !loose_[g].empty()) return false;
        }
        std::vector<Id> parent(world_.near.size()), sample(world_.near.size(), none);
        std::iota(parent.begin(), parent.end(), 0u);
        const auto root = [&](Id i) {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        for (const auto& face : world_.faces) for (int k = 1; k < 3; ++k) parent[root(face[0])] = root(face[k]);
        std::vector<double> largest(parent.size());
        for (Id f = 0; f < count; ++f) if (world_.planes[f].axis >= 0) {
            const auto r = root(world_.faces[f][0]);
            const auto size = std::abs(double(world_.planes[f].normal[world_.planes[f].axis]));
            if (size > largest[r]) { largest[r] = size; sample[r] = f; }
        }
        return std::ranges::all_of(sample, [&](Id f) {
            if (f == none) return true;
            const bool up = world_.planes[f].normal[world_.planes[f].axis] > 0;
            return classify({world_.faces[f], f}, true, [&](const Around& at) {
                const int above = at.above[1], below = above + at.level[1];
                return (up ? above : below) == 0 && (up ? below : above) == 1;
            });
        });
    }
};

} // namespace

ExactCut exact_cut(std::span<const dvec3> points, std::span<const std::array<Id, 3>> faces, std::span<const std::uint8_t> sides,
                   BooleanMode mode, bool overlapping, const std::function<void()>& check) {
    dvec3 centre;
    double scale = 1;
    Cutter cutter(points, faces, sides, mode, check, centre, scale);
    auto result = cutter.run(overlapping);
    result.points.assign(points.begin(), points.end());
    for (auto i = points.size(); i < cutter.near().size(); ++i) result.points.push_back(centre + cutter.near()[i] / scale);
    return result;
}

bool overlaps_itself(std::span<const dvec3> points, std::span<const std::array<Id, 3>> faces, const std::function<void()>& check) {
    dvec3 centre;
    double scale = 1;
    const std::vector<std::uint8_t> sides(faces.size(), 1);
    return !Cutter(points, faces, sides, BooleanMode::unite, check, centre, scale).simple();
}

} // namespace meshshade
