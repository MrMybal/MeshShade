// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/exchange.hpp"
#include "weld.hpp"
#include "xatlas.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <tuple>
#include <unordered_map>

namespace meshshade {
using cymcp::Error;
using cymcp::Json;
namespace {
using Index = std::uint32_t;
constexpr Index none = UINT32_MAX;

// Triangle corners by island vertex, before the final packing.
struct Layout {
    std::vector<Index> node, chart; // Per corner and per triangle. A chart of none marks a triangle without area.
    std::vector<glm::vec2> place;   // Per node, in texels.
};

struct Motion {
    glm::dvec2 turn{1, 0}, move{};
    glm::dvec2 operator()(glm::dvec2 p) const { return {turn.x * p.x - turn.y * p.y + move.x, turn.y * p.x + turn.x * p.y + move.y}; }
};

double cross(glm::dvec2 a, glm::dvec2 b) { return a.x * b.y - a.y * b.x; }

// A placed triangle, counter-clockwise.
struct Tile {
    std::array<Index, 3> node;
    std::array<glm::dvec2, 3> p;
    double area() const { return cross(p[1] - p[0], p[2] - p[0]); }
};

// Whether two tiles stay apart after the packer has rounded them. Welded corners may touch.
bool apart(const Tile& a, const Tile& b, double margin = 5e-4) {
    int shared = 0, i = 0, j = 0;
    for (int m = 0; m < 3; ++m) for (int n = 0; n < 3; ++n) if (a.node[m] == b.node[n]) { ++shared; i = m; j = n; }
    if (shared > 2) return false;
    if (shared == 2) {
        for (int m = 0; m < 3; ++m) for (int n = 0; n < 3; ++n)
            if (a.node[m] == b.node[(n + 1) % 3] && a.node[(m + 1) % 3] == b.node[n]) return true;
        return false;
    }
    if (shared == 1) {
        // Two sectors around one point.
        const auto angle = [](glm::dvec2 from, glm::dvec2 to) {
            const auto value = std::atan2(cross(from, to), glm::dot(from, to));
            return value < 0 ? value + 2 * std::numbers::pi : value;
        };
        const auto a0 = a.p[(i + 1) % 3] - a.p[i], a1 = a.p[(i + 2) % 3] - a.p[i];
        const auto b0 = b.p[(j + 1) % 3] - b.p[j], b1 = b.p[(j + 2) % 3] - b.p[j];
        const auto after = angle(a1, b0), before = 2 * std::numbers::pi - after - angle(a0, a1) - angle(b0, b1);
        return after * std::min(glm::length(a1), glm::length(b0)) >= margin && before * std::min(glm::length(a0), glm::length(b1)) >= margin;
    }
    const auto outside = [&](const Tile& first, const Tile& second) {
        for (int k = 0; k < 3; ++k) {
            const auto edge = first.p[(k + 1) % 3] - first.p[k];
            const auto limit = -margin * glm::length(edge);
            if (std::ranges::all_of(second.p, [&](glm::dvec2 q) { return cross(edge, q - first.p[k]) <= limit; })) return true;
        }
        return false;
    };
    return outside(a, b) || outside(b, a);
}

// Chart growth stops early along fillets and leaves crumbs. Each island costs a seam to paint and a margin to pad.
// Lay an island beside its neighbour wherever their common border has the same shape in both, as between a plane
// and the fillet along its edge. Nothing is stretched, and overlaps are refused.
class Joiner {
public:
    Joiner(const Mesh& mesh, const std::vector<glm::vec3>& positions, const std::vector<glm::vec3>& normals,
           const std::vector<Index>& slots, Layout& layout, Index charts, double angle, double split, double padding, double page,
           const cymcp::Cancellation& cancellation)
        : mesh_(mesh), positions_(positions), layout_(layout), islands_(charts), padding_(padding), page_(page),
          cell_(std::max(1., page / 192)), cancellation_(cancellation) {
        const auto triangles = static_cast<Index>(layout.chart.size());
        std::vector<double> signs(charts);
        for (Index t = 0; t < triangles; ++t) if (layout.chart[t] != none) {
            islands_[layout.chart[t]].triangles.push_back(t);
            signs[layout.chart[t]] += tile(t).area();
        }
        double flat = 0, solid = 0;
        std::vector<glm::dvec3> facing(triangles);
        for (Index t = 0; t < triangles; ++t) if (layout.chart[t] != none) {
            const auto n = glm::cross(point(3 * t + 1) - point(3 * t), point(3 * t + 2) - point(3 * t));
            const auto size = glm::length(n), area = tile(t).area();
            if (size > 0) facing[t] = n / size;
            flat += std::abs(area);
            solid += size;
            islands_[layout.chart[t]].area += std::abs(area) / 2;
        }
        density_ = solid > 0 ? std::sqrt(flat / solid) : 1;
        // The packer mirrors some islands and rounds their two sides to whole texels, which doubles the width of a thin
        // strip. Turn them all the same way round and give them back the proportions of the surface.
        std::vector<glm::vec2> scale(layout.place.size(), glm::vec2(1));
        for (Index c = 0; c < charts; ++c) {
            auto& island = islands_[c];
            double xx = 0, xy = 0, yy = 0, x = 0, y = 0;
            for (const auto t : island.triangles) for (Index k = 3 * t; k < 3 * t + 3; ++k) {
                const auto across = place(next(k)) - place(k);
                const auto length = glm::distance(point(k), point(next(k))) * density_;
                if (!(length > 0)) continue;
                const auto u = across.x * across.x / length, v = across.y * across.y / length;
                xx += u * u;
                xy += u * v;
                yy += v * v;
                x += u * length;
                y += v * length;
            }
            const auto det = xx * yy - xy * xy, u = (x * yy - y * xy) / det, v = (y * xx - x * xy) / det;
            glm::dvec2 size(1);
            if (det > 1e-9 * xx * yy && u > 1e-4 && v > 1e-4 && u < 1e4 && v < 1e4) size = {std::sqrt(u), std::sqrt(v)};
            island.area *= size.x * size.y;
            if (signs[c] < 0) size.x = -size.x;
            for (const auto t : island.triangles) for (int k = 0; k < 3; ++k) scale[layout.node[3 * t + k]] = glm::vec2(size);
        }
        for (std::size_t n = 0; n < scale.size(); ++n) layout.place[n] *= scale[n];
        separate();
        for (auto& island : islands_) for (const auto t : island.triangles) island.include(tile(t));

        const auto weld = coincident_vertices(mesh);
        std::vector<std::tuple<Index, Index, Index>> edges;
        edges.reserve(triangles * 3ull);
        for (Index corner = 0; corner < triangles * 3; ++corner) {
            if (layout.chart[corner / 3] == none) continue;
            const auto a = weld[mesh.indices[corner]], b = weld[mesh.indices[next(corner)]];
            edges.emplace_back(std::min(a, b), std::max(a, b), corner);
        }
        std::ranges::sort(edges);
        cancellation.check();
        across_.assign(triangles * 3ull, none);
        const auto bend = std::cos(glm::radians(angle)), crease = std::cos(glm::radians(split));
        for (std::size_t i = 0, end; i < edges.size(); i = end) {
            const auto [low, high, a] = edges[i];
            end = i + 1;
            while (end < edges.size() && std::get<0>(edges[end]) == low && std::get<1>(edges[end]) == high) ++end;
            if (end != i + 2) continue;
            const auto b = std::get<2>(edges[i + 1]);
            const auto s = a / 3, t = b / 3;
            if (layout.chart[s] == layout.chart[t] || slots[s] != slots[t] || weld[mesh.indices[a]] == weld[mesh.indices[b]]) continue;
            // Hard edges keep their seam by default, which a baked normal map needs.
            const auto smooth = [&](Index first, Index second) {
                return glm::dot(normals[mesh.indices[first]], normals[mesh.indices[second]]) >= crease;
            };
            if (glm::dot(facing[s], facing[t]) < bend || !smooth(a, next(b)) || !smooth(next(a), b)) continue;
            across_[a] = b;
            across_[b] = a;
            islands_[layout.chart[s]].rim.push_back(a);
            islands_[layout.chart[t]].rim.push_back(b);
        }
    }

    std::size_t run() {
        std::vector<Index> order;
        for (Index c = 0; c < islands_.size(); ++c) if (!islands_[c].rim.empty()) order.push_back(c);
        std::size_t joined = 0;
        for (bool moved = true; moved;) {
            moved = false;
            std::erase_if(order, [&](Index c) { return islands_[c].triangles.empty(); });
            std::ranges::stable_sort(order, {}, [&](Index c) { return islands_[c].area; });
            for (const auto c : order) {
                cancellation_.check();
                if (islands_[c].triangles.empty()) continue;
                std::map<Index, std::pair<double, std::vector<Index>>> neighbours;
                for (const auto corner : islands_[c].rim) {
                    auto& [length, corners] = neighbours[layout_.chart[across_[corner] / 3]];
                    length += glm::length(place(next(corner)) - place(corner));
                    corners.push_back(corner);
                }
                std::vector<std::pair<double, Index>> ranked;
                for (const auto& [d, border] : neighbours) ranked.emplace_back(-border.first, d);
                std::ranges::sort(ranked);
                for (const auto& [length, d] : ranked) {
                    const auto key = std::uint64_t(std::min(c, d)) << 32 | std::max(c, d);
                    const auto state = std::uint64_t(islands_[std::min(c, d)].version) << 32 | islands_[std::max(c, d)].version;
                    if (const auto known = tried_.find(key); known != tried_.end() && known->second == state) continue;
                    // Moving the island with fewer triangles is cheaper and gives the same layout.
                    const bool swap = islands_[c].triangles.size() > islands_[d].triangles.size();
                    auto border = std::move(neighbours.at(d).second);
                    if (swap) for (auto& corner : border) corner = across_[corner];
                    if (join(swap ? d : c, swap ? c : d, border)) { ++joined; moved = true; break; }
                    tried_[key] = state;
                }
            }
        }
        return joined;
    }

private:
    struct Island {
        std::vector<Index> triangles, rim;
        std::unordered_map<std::uint64_t, std::vector<Index>> cells;
        glm::dvec2 low{std::numeric_limits<double>::infinity()}, high{-std::numeric_limits<double>::infinity()};
        double area{};
        Index version{};
        void include(const Tile& tile) { for (const auto p : tile.p) { low = glm::min(low, p); high = glm::max(high, p); } }
    };
    static Index next(Index corner) { return corner % 3 == 2 ? corner - 2 : corner + 1; }
    glm::dvec3 point(Index corner) const { return glm::dvec3(positions_[mesh_.indices[corner]]); }
    glm::dvec2 place(Index corner) const { return glm::dvec2(layout_.place[layout_.node[corner]]); }
    Tile tile(Index t) const {
        return {{layout_.node[3 * t], layout_.node[3 * t + 1], layout_.node[3 * t + 2]}, {place(3 * t), place(3 * t + 1), place(3 * t + 2)}};
    }
    template<class Visit> bool cells(const Tile& tile, Visit visit) const {
        const auto low = glm::floor(glm::min(tile.p[0], glm::min(tile.p[1], tile.p[2])) / cell_);
        const auto high = glm::floor(glm::max(tile.p[0], glm::max(tile.p[1], tile.p[2])) / cell_);
        for (auto y = std::int64_t(low.y); y <= std::int64_t(high.y); ++y) for (auto x = std::int64_t(low.x); x <= std::int64_t(high.x); ++x)
            if (!visit(std::uint64_t(std::uint32_t(x)) << 32 | std::uint32_t(y))) return false;
        return true;
    }
    // Growth folds an island over itself once in a while. Cut the triangle at fault out and lay it flat.
    void separate() {
        std::vector<Index> cut;
        std::unordered_map<std::uint64_t, std::vector<Index>> seen;
        for (Index c = 0; c < islands_.size(); ++c) {
            if (!(c & 63)) cancellation_.check();
            if (islands_[c].triangles.size() < 3) continue;
            seen.clear();
            for (const auto t : islands_[c].triangles) {
                const auto own = tile(t);
                if (!(own.area() > 0)) {
                    if (own.area() < 0) { cut.push_back(t); layout_.chart[t] = none; }
                    continue;
                }
                Index loser = none;
                cells(own, [&](std::uint64_t key) {
                    for (const auto other : seen[key]) if (layout_.chart[other] == c && !apart(own, tile(other), -1e-9)) {
                        loser = tile(other).area() < own.area() ? other : t;
                        return false;
                    }
                    return true;
                });
                if (loser != none) {
                    cut.push_back(loser);
                    layout_.chart[loser] = none;
                }
                if (loser != t) cells(own, [&](std::uint64_t key) { seen[key].push_back(t); return true; });
            }
            for (; !cut.empty(); cut.pop_back()) {
                const auto t = cut.back();
                std::erase(islands_[c].triangles, t);
                const auto id = Index(islands_.size());
                const auto u = (point(3 * t + 1) - point(3 * t)) * density_, v = (point(3 * t + 2) - point(3 * t)) * density_;
                const auto length = glm::length(u);
                if (!(length > 0)) continue;
                const auto along = glm::dot(u, v) / length, height = glm::length(glm::cross(u, v)) / length;
                islands_[c].area -= std::abs(tile(t).area()) / 2;
                for (const auto place : {glm::dvec2(0), glm::dvec2(length, 0), glm::dvec2(along, height)}) layout_.place.push_back(glm::vec2(place));
                for (Index k = 0; k < 3; ++k) layout_.node[3 * t + k] = Index(layout_.place.size()) - 3 + k;
                layout_.chart[t] = id;
                Island single;
                single.triangles = {t};
                single.area = length * height / 2;
                islands_.push_back(std::move(single));
            }
        }
    }
    // Largest and smallest stretch of a triangle, one when it keeps the density of the atlas.
    std::array<double, 2> stretch(Index t, const Tile& flat) const {
        const auto u = point(3 * t + 1) - point(3 * t), v = point(3 * t + 2) - point(3 * t);
        const auto length = glm::length(u);
        const auto height = length > 0 ? glm::length(glm::cross(u, v)) / length : 0;
        if (!(height > 0)) return {1, 1};
        const auto along = (flat.p[1] - flat.p[0]) / length;
        const auto up = (flat.p[2] - flat.p[0] - along * (glm::dot(u, v) / length)) / height;
        const auto sum = glm::dot(along, along) + glm::dot(up, up), area = std::abs(cross(along, up));
        const auto root = std::sqrt(std::max(0., sum * sum - 4 * area * area));
        return {std::sqrt((sum + root) / 2) / density_, std::sqrt(std::max(0., sum - root) / 2) / density_};
    }
    double cost(glm::dvec2 low, glm::dvec2 high) const { return (high.x - low.x + padding_ + 1) * (high.y - low.y + padding_ + 1); }

    bool join(Index c, Index d, const std::vector<Index>& border) {
        auto &from = islands_[c], &to = islands_[d];
        struct Link { Index a, b, u, v; double length, slack; };
        std::vector<Link> links;
        for (const auto corner : border) {
            const auto other = across_[corner];
            const auto length = glm::length(place(next(corner)) - place(corner));
            const auto far = glm::length(place(other) - place(next(other)));
            if (!(length > 0) || !(far > 0)) continue;
            const auto height = std::min(std::abs(tile(corner / 3).area()) / length, std::abs(tile(other / 3).area()) / far);
            links.push_back({layout_.node[corner], layout_.node[next(corner)], layout_.node[next(other)], layout_.node[other],
                             length, std::max(.02, .15 * std::min({length, far, height}))});
        }
        std::ranges::stable_sort(links, std::greater{}, &Link::length);
        const auto at = [&](Index node) { return glm::dvec2(layout_.place[node]); };
        const auto fit = [&](const auto& chosen) {
            glm::dvec2 first{}, second{};
            double weight = 0;
            for (const auto& l : chosen) {
                first += l.length * (at(l.a) + at(l.b));
                second += l.length * (at(l.u) + at(l.v));
                weight += 2 * l.length;
            }
            first /= weight;
            second /= weight;
            Motion motion{{0, 0}, {}};
            for (const auto& l : chosen) for (const auto& [p, q] : {std::pair{at(l.a) - first, at(l.u) - second}, std::pair{at(l.b) - first, at(l.v) - second}})
                motion.turn += l.length * glm::dvec2(glm::dot(p, q), cross(p, q));
            const auto size = glm::length(motion.turn);
            motion.turn = size > 0 ? motion.turn / size : glm::dvec2(1, 0);
            motion.move = second - motion(first);
            return motion;
        };
        std::vector<Link> best;
        Motion motion;
        double welded = 0;
        for (std::size_t seed = 0; seed < std::min<std::size_t>(links.size() + 1, 5) && !links.empty(); ++seed) {
            auto move = seed ? fit(std::array{links[seed - 1]}) : fit(links);
            std::vector<Link> chosen;
            double length = 0;
            for (int pass = 0; pass < 3; ++pass) {
                chosen.clear();
                length = 0;
                for (const auto& l : links) if (glm::distance(move(at(l.a)), at(l.u)) <= l.slack && glm::distance(move(at(l.b)), at(l.v)) <= l.slack) {
                    chosen.push_back(l);
                    length += l.length;
                }
                if (chosen.empty()) break;
                move = fit(chosen);
            }
            if (length > welded * 1.001) { welded = length; best = std::move(chosen); motion = move; }
            if (links.size() == 1) break;
        }
        // A corner touching a long border would only spread the layout.
        if (best.empty() || welded < .25 * std::sqrt(from.area)) return false;

        std::unordered_map<Index, Index> stitched;
        for (const auto& l : best) { stitched.try_emplace(l.a, l.u); stitched.try_emplace(l.b, l.v); }
        struct Placed { Index triangle; Tile tile; bool edited; };
        std::vector<Placed> placed;
        placed.reserve(from.triangles.size());
        Island moved;
        for (const auto t : from.triangles) {
            const auto before = tile(t);
            Placed item{t, before, false};
            for (int k = 0; k < 3; ++k) {
                const auto hit = stitched.find(before.node[k]);
                item.edited |= hit != stitched.end();
                if (hit != stitched.end()) item.tile.node[k] = hit->second;
                item.tile.p[k] = hit != stitched.end() ? at(hit->second) : glm::dvec2(glm::vec2(motion(before.p[k])));
            }
            const auto area = item.tile.area();
            if (before.area() > 0 && !(area > 0)) return false;
            if (item.edited && area > .05) {
                const auto old = stretch(t, before), now = stretch(t, item.tile);
                if (now[0] > std::max(1.3, 1.1 * old[0]) || now[1] < std::min(.75, .9 * old[1])) return false;
            }
            moved.include(item.tile);
            placed.push_back(item);
        }
        const auto low = glm::min(to.low, moved.low), high = glm::max(to.high, moved.high), size = high - low;
        const auto longest = [](const Island& i) { return std::max(i.high.x - i.low.x, i.high.y - i.low.y); };
        if (cost(low, high) > 1.15 * (cost(from.low, from.high) + cost(to.low, to.high)) ||
            std::max(size.x, size.y) > std::max({.6 * page_, longest(from), longest(to)})) return false;

        if (to.cells.empty()) for (const auto t : to.triangles)
            cells(tile(t), [&](std::uint64_t key) { to.cells[key].push_back(t); return true; });
        for (const auto& item : placed) {
            if (!cells(item.tile, [&](std::uint64_t key) {
                    const auto found = to.cells.find(key);
                    return found == to.cells.end() || std::ranges::all_of(found->second, [&](Index t) { return apart(item.tile, tile(t)); });
                })) return false;
        }
        // Moved corners could also touch another part of their own island.
        std::unordered_map<std::uint64_t, std::vector<Index>> own;
        for (Index i = 0; i < placed.size(); ++i) cells(placed[i].tile, [&](std::uint64_t key) { own[key].push_back(i); return true; });
        for (Index i = 0; i < placed.size(); ++i) if (placed[i].edited && placed[i].tile.area() > 0 &&
            !cells(placed[i].tile, [&](std::uint64_t key) {
                return std::ranges::all_of(own[key], [&](Index j) { return i == j || !(placed[j].tile.area() > 0) || apart(placed[i].tile, placed[j].tile); });
            })) return false;

        for (const auto& item : placed) for (int k = 0; k < 3; ++k) {
            const auto node = item.tile.node[k];
            layout_.node[3 * item.triangle + k] = node;
            layout_.place[node] = glm::vec2(item.tile.p[k]);
        }
        for (const auto& item : placed) layout_.chart[item.triangle] = d;
        for (const auto& [key, list] : own) {
            auto& cell = to.cells[key];
            for (const auto i : list) cell.push_back(placed[i].triangle);
        }
        to.triangles.insert(to.triangles.end(), from.triangles.begin(), from.triangles.end());
        to.rim.insert(to.rim.end(), from.rim.begin(), from.rim.end());
        std::erase_if(to.rim, [&](Index corner) { return layout_.chart[across_[corner] / 3] == d; });
        to.low = low;
        to.high = high;
        to.area += from.area;
        ++to.version;
        from = {};
        from.version = 1;
        return true;
    }

    const Mesh& mesh_;
    const std::vector<glm::vec3>& positions_;
    Layout& layout_;
    std::vector<Island> islands_;
    double padding_, page_, cell_, density_{1};
    const cymcp::Cancellation& cancellation_;
    std::vector<Index> across_;
    std::unordered_map<std::uint64_t, std::uint64_t> tried_;
};
} // namespace

Json unwrap_mesh(Mesh& mesh, const UnwrapOptions& options, const cymcp::Cancellation& cancellation) {
    if (mesh.indices.empty()) throw Error("Unwrap", "The mesh has no triangles");
    // Standard output belongs to the MCP transport.
    xatlas::SetPrint(nullptr, false);
    const std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(xatlas::Create(), xatlas::Destroy);
    xatlas::SetProgressCallback(atlas.get(), [](xatlas::ProgressCategory, int, void* data) {
        return !static_cast<const cymcp::Cancellation*>(data)->cancelled();
    }, const_cast<cymcp::Cancellation*>(&cancellation));
    std::vector<std::uint32_t> slots;
    slots.reserve(mesh.indices.size() / 3);
    for (std::size_t face = 0; face < mesh.face_count(); ++face)
        slots.insert(slots.end(), mesh.face_width(face) / 3, mesh.slot(face));
    // xatlas compares absolute areas. A metre-sized copy keeps millimetre and kilometre parts equivalent.
    auto low = mesh.vertices[mesh.indices[0]].position * options.scale, high = low;
    for (const auto index : mesh.indices) {
        low = glm::min(low, mesh.vertices[index].position * options.scale);
        high = glm::max(high, mesh.vertices[index].position * options.scale);
    }
    const auto size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    if (!(size > 0)) throw Error("Unwrap", "The mesh has no extent");
    std::vector<glm::vec3> positions, normals;
    positions.reserve(mesh.vertices.size());
    normals.reserve(mesh.vertices.size());
    for (const auto& vertex : mesh.vertices) {
        positions.push_back((vertex.position * options.scale - low) * (10.f / size));
        const auto normal = vertex.normal / options.scale;
        normals.push_back(glm::dot(normal, normal) > 0 ? glm::normalize(normal) : vertex.normal);
    }
    xatlas::MeshDecl input;
    input.vertexPositionData = positions.data();
    input.vertexPositionStride = sizeof(glm::vec3);
    input.vertexNormalData = normals.data();
    input.vertexNormalStride = sizeof(glm::vec3);
    input.vertexCount = static_cast<std::uint32_t>(positions.size());
    input.indexData = mesh.indices.data();
    input.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    input.indexFormat = xatlas::IndexFormat::UInt32;
    input.faceMaterialData = slots.data();
    const auto added = xatlas::AddMesh(atlas.get(), input);
    if (added != xatlas::AddMeshError::Success)
        throw Error("Unwrap", xatlas::StringForEnum(added));
    xatlas::ChartOptions charts;
    charts.maxIterations = 2;
    if (options.seam_angle > 0) {
        // The growth cost of a hinge is weight * (1 - cos). Reaching maxCost at this angle starts a new chart.
        const auto limit = 1.f - std::cos(glm::radians(std::min(options.seam_angle, 89.f)));
        charts.normalDeviationWeight = charts.maxCost / std::max(limit, 1e-3f);
    }
    xatlas::PackOptions pack;
    pack.resolution = static_cast<std::uint32_t>(options.resolution);
    pack.padding = static_cast<std::uint32_t>(options.padding);
    pack.bilinear = true;
    const auto usable = [&](const xatlas::Atlas& made) {
        cancellation.check();
        if (made.meshCount != 1 || !made.width || !made.height || made.meshes[0].indexCount != mesh.indices.size())
            throw Error("Unwrap", "No usable UV layout was produced");
    };
    xatlas::Generate(atlas.get(), charts, pack);
    usable(*atlas);
    const auto triangles = mesh.indices.size() / 3;
    const auto& grown = atlas->meshes[0];
    Layout layout;
    std::size_t joined = 0;
    std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> packed(nullptr, xatlas::Destroy);
    if (options.join && atlas->chartCount > 1) {
        // Vertices split by their normals share one place in the island.
        const auto same = first_matches(grown.vertexCount, [&](Index v) {
            const auto& vertex = grown.vertexArray[v];
            const auto place = point_key(glm::vec2(vertex.uv[0], vertex.uv[1]));
            return std::array{place[0], place[1], std::uint32_t(vertex.chartIndex)};
        });
        for (Index v = 0; v < grown.vertexCount; ++v) layout.place.emplace_back(grown.vertexArray[v].uv[0], grown.vertexArray[v].uv[1]);
        for (std::size_t c = 0; c < triangles * 3; ++c) layout.node.push_back(same[grown.indexArray[c]]);
        for (std::size_t t = 0; t < triangles; ++t) {
            const auto chart = grown.vertexArray[grown.indexArray[3 * t]].chartIndex;
            layout.chart.push_back(chart < 0 ? none : Index(chart));
        }
        joined = Joiner(mesh, positions, normals, slots, layout, atlas->chartCount, options.seam_angle > 0 ? options.seam_angle : 60.,
                        options.seam_angle > 0 ? options.seam_angle : 30., options.padding, std::max(atlas->width, atlas->height),
                        cancellation).run();
    }
    std::vector<Index> sources;
    if (joined) {
        std::vector<glm::vec2> places;
        std::vector<Index> indices;
        std::unordered_map<std::uint64_t, Index> known;
        for (std::size_t c = 0; c < triangles * 3; ++c) {
            const auto source = grown.vertexArray[grown.indexArray[c]].xref, node = layout.node[c];
            const auto [it, fresh] = known.try_emplace(std::uint64_t(source) << 32 | node, Index(places.size()));
            if (fresh) { places.push_back(layout.place[node]); sources.push_back(source); }
            indices.push_back(it->second);
        }
        packed.reset(xatlas::Create());
        xatlas::SetProgressCallback(packed.get(), [](xatlas::ProgressCategory, int, void* data) {
            return !static_cast<const cymcp::Cancellation*>(data)->cancelled();
        }, const_cast<cymcp::Cancellation*>(&cancellation));
        xatlas::UvMeshDecl islands;
        islands.vertexUvData = places.data();
        islands.vertexStride = sizeof(glm::vec2);
        islands.vertexCount = Index(places.size());
        islands.indexData = indices.data();
        islands.indexCount = Index(indices.size());
        islands.indexFormat = xatlas::IndexFormat::UInt32;
        islands.faceMaterialData = layout.chart.data();
        if (const auto failed = xatlas::AddUvMesh(packed.get(), islands); failed != xatlas::AddMeshError::Success)
            throw Error("Unwrap", xatlas::StringForEnum(failed));
        xatlas::Generate(packed.get(), {}, pack);
        usable(*packed);
    }
    // The packer may round up beyond the requested tile, so normalize by the page it used.
    const auto& used_atlas = joined ? *packed : *atlas;
    const auto& output = used_atlas.meshes[0];
    const auto origin = [&](Index vertex) { return joined ? sources[vertex] : vertex; };
    const float width = static_cast<float>(used_atlas.width), height = static_cast<float>(used_atlas.height);
    const auto page = std::max(width, height);
    Mesh result;
    result.face_sizes = mesh.face_sizes;
    result.face_materials = mesh.face_materials;
    result.custom_normals = mesh.custom_normals;
    result.vertices.reserve(output.vertexCount);
    std::size_t skipped = 0;
    for (std::uint32_t i = 0; i < output.vertexCount; ++i) {
        const auto& source = output.vertexArray[i];
        const auto from = origin(source.xref);
        auto vertex = mesh.vertices[from];
        const bool lost = source.chartIndex < 0;
        const glm::vec2 uv = lost ? glm::vec2(0) :
            glm::vec2{std::clamp(source.uv[0] / page, 0.f, 1.f), std::clamp(source.uv[1] / page, 0.f, 1.f)};
        skipped += lost;
        if (!options.second_channel) vertex.uv = uv;
        result.vertices.push_back(vertex);
        if (!mesh.colors.empty()) result.colors.push_back(mesh.colors[from]);
        for (const auto layer : Mesh::extra_uvs()) {
            if (options.second_channel && layer == &Mesh::uv1) result.uv1.push_back(uv);
            else if (!(mesh.*layer).empty()) (result.*layer).push_back((mesh.*layer)[from]);
        }
    }
    result.uv_present = true;
    result.indices.assign(output.indexArray, output.indexArray + output.indexCount);
    double used = 0;
    for (std::size_t i = 0; i < result.indices.size(); i += 3) {
        const auto at = [&](std::size_t k) {
            return options.second_channel ? result.uv1[result.indices[i + k]] : result.vertices[result.indices[i + k]].uv;
        };
        const auto a = at(0), u = at(1) - a, v = at(2) - a;
        used += std::abs(double(u.x) * v.y - double(u.y) * v.x) / 2;
    }
    const auto before = mesh.vertices.size();
    // Charts grow by triangle, so a seam may follow the diagonal of a quad.
    const auto cut = split_cut_quads(result);
    mesh = std::move(result);
    std::vector<Index> sizes(used_atlas.chartCount);
    for (std::size_t c = 0; c < triangles * 3; c += 3)
        if (const auto chart = output.vertexArray[output.indexArray[c]].chartIndex; chart >= 0 && std::size_t(chart) < sizes.size()) ++sizes[chart];
    const auto crumbs = std::ranges::count_if(sizes, [](Index n) { return n && n < 3; });
    return {{"charts", output.chartCount}, {"joined", joined}, {"tiny_charts", crumbs}, {"channel", options.second_channel ? "uv1" : "uv"},
            {"coverage", used}, {"resolution", page}, {"padding", options.padding},
            {"split_vertices", mesh.vertices.size() > before ? mesh.vertices.size() - before : 0},
            {"split_quads", cut}, {"unmapped_vertices", skipped}};
}

} // namespace meshshade
