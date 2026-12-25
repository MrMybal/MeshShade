// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/face.hpp"
#include "face_dome.hpp"
#include "parallel.hpp"
#include "smooth_field.hpp"
#include "weld.hpp"
#include <glm/common.hpp>
#include <map>
#include <numbers>
#include <tuple>

namespace meshshade {
using glm::dvec3;
using glm::vec3;

namespace {
// Goals keep their place from one turn to the next. One that is reached holds what it has.
struct Goal {
    Face::Spot spot;
    dvec3 direction{};
    double missing{};   // Millimetres along the direction.
    bool still = false; // Stays in place across the direction. Otherwise only sideways.
};
using Goals = std::map<std::tuple<int, std::size_t, int, int>, Goal>;
} // namespace

struct Face::Seating::Field {
    static constexpr auto none = UINT32_MAX;
    Mesh skin;                           // The zone and the faces that hold its edge.
    std::vector<std::uint32_t> vertices; // In the head.
    std::vector<std::uint32_t> local;
    std::vector<float> freedom;
    std::optional<SmoothField> smooth;
    std::vector<std::uint32_t> points;   // One a vertex, the same where several share a place.
    std::vector<std::array<std::uint32_t, 2>> hinges, links;  // Faces, then points, on both sides of an edge.

    SmoothField::Shares place(const Spot& spot) const {
        SmoothField::Shares result;
        for (int k = 0; k < 3; ++k) if (const auto v = local[spot.vertices[std::size_t(k)]]; v != none && spot.weights[k] != 0)
            for (const auto& s : smooth->vertex_shares(v)) result.push_back({s.node, static_cast<float>(s.weight * spot.weights[k])});
        return result;
    }
    // Neighbours that ask for slightly different depths would make the skin slide, which costs less than bending it.
    void ask(const Goals& goals, std::span<const dvec3> now, std::vector<SmoothField::Shares>& places, std::vector<SmoothField::Pull>& pulls) const {
        for (const auto& [key, goal] : goals) {
            auto shares = place(goal.spot);
            if (shares.empty()) continue;
            dvec3 present(0);
            for (const auto& s : shares) present += double(s.weight) * now[s.node];
            pulls.push_back({places.size(), 10. * goal.direction, goal.missing, 3});
            const auto side = glm::normalize(glm::cross(goal.direction, std::abs(goal.direction.z) < .9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0)));
            const auto keep = [&](dvec3 d) { pulls.push_back({places.size(), 10. * d, -10 * glm::dot(d, present), 2}); };
            keep(side);
            if (goal.still) keep(glm::cross(goal.direction, side));
            places.push_back(std::move(shares));
        }
    }
    void join() {
        points = coincident_vertices(skin);
        std::vector<std::array<std::uint32_t, 3>> edges;
        edges.reserve(skin.indices.size());
        for (std::uint32_t i = 0; i < skin.indices.size(); ++i) {
            const auto a = points[skin.indices[i]], b = points[skin.indices[i % 3 == 2 ? i - 2 : i + 1]];
            if (a != b) edges.push_back({std::min(a, b), std::max(a, b), i / 3});
        }
        std::ranges::sort(edges);
        for (std::size_t i = 0; i < edges.size(); ++i) {
            const bool same = i && edges[i][0] == edges[i - 1][0] && edges[i][1] == edges[i - 1][1];
            if (same) hinges.push_back({edges[i - 1][2], edges[i][2]});
            else links.push_back({edges[i][0], edges[i][1]});
        }
    }
    // Smooths a displacement of some points, one a point, where it would fold the skin.
    void calm(std::span<const vec3> positions, std::vector<vec3>& moves, std::span<const unsigned char> movable) const {
        const auto side = [&](std::size_t face, bool after) {
            std::array<dvec3, 3> p;
            for (std::size_t k = 0; k < 3; ++k) {
                const auto v = skin.indices[3 * face + k];
                p[k] = dvec3(positions[vertices[v]]) + (after ? dvec3(moves[points[v]]) : dvec3(0));
            }
            const auto n = glm::cross(p[1] - p[0], p[2] - p[0]);
            const double length = glm::length(n);
            return length > 2e-10 ? n / length : dvec3(0);
        };
        const auto folded = [&](const std::array<std::uint32_t, 2>& hinge, bool after) {
            return glm::dot(side(hinge[0], after), side(hinge[1], after)) < -.5;
        };
        const auto touches = [&](const std::array<std::uint32_t, 2>& hinge, std::span<const unsigned char> marks) {
            for (const auto face : hinge) for (std::size_t k = 0; k < 3; ++k) if (marks[points[skin.indices[3 * std::size_t(face) + k]]]) return true;
            return false;
        };
        std::vector<std::array<std::uint32_t, 2>> nearby;
        std::ranges::copy_if(links, std::back_inserter(nearby), [&](const auto& link) { return movable[link[0]] || movable[link[1]]; });
        // Only what moved in the last turn is looked at again.
        std::vector<unsigned char> changed(points.size()), was(hinges.size()), now(hinges.size());
        for (std::size_t i = 0; i < points.size(); ++i) changed[i] = moves[i] != vec3(0);
        std::vector<vec3> sum(points.size());
        std::vector<float> count(points.size());
        std::size_t least = SIZE_MAX;
        for (int turn = 0, stuck = 0; turn < 60 && stuck < 6; ++turn) {
            std::vector<unsigned char> bent(points.size());
            std::size_t folds = 0;
            for (std::size_t i = 0; i < hinges.size(); ++i) {
                if (touches(hinges[i], changed)) {
                    if (!was[i]) was[i] = folded(hinges[i], false) ? 2 : 1;
                    now[i] = was[i] == 1 && folded(hinges[i], true);
                }
                if (!now[i]) continue;
                ++folds;
                for (const auto face : hinges[i]) for (std::size_t k = 0; k < 3; ++k) bent[points[skin.indices[3 * std::size_t(face) + k]]] = 1;
            }
            if (!folds) return;
            stuck = folds < least ? 0 : stuck + 1;
            least = std::min(least, folds);
            changed = bent;
            for (const auto& [a, b] : nearby) {
                if (bent[a]) changed[b] = 1;
                if (bent[b]) changed[a] = 1;
            }
            for (std::size_t i = 0; i < points.size(); ++i) changed[i] &= movable[i];
            std::ranges::fill(sum, vec3(0));
            std::ranges::fill(count, 0.f);
            for (const auto& [a, b] : nearby) {
                if (changed[a]) sum[a] += moves[b], ++count[a];
                if (changed[b]) sum[b] += moves[a], ++count[b];
            }
            for (std::size_t i = 0; i < points.size(); ++i) if (count[i] > 0) moves[i] = .3f * moves[i] + .7f * sum[i] / count[i];
        }
    }
    void move(std::span<const vec3> positions, std::span<const dvec3> nodes, std::vector<vec3>& moves, std::vector<vec3>& moved) const {
        std::vector<dvec3> metres(nodes.begin(), nodes.end());
        for (auto& d : metres) d *= .01;
        const auto own = smooth->spread(metres);
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            moves[vertices[i]] = own[i];
            moved[vertices[i]] = positions[vertices[i]] + own[i];
        }
    }
};

namespace {
double smooth_step(double x, double a, double b) {
    const double t = std::clamp((x - a) / (b - a), 0., 1.);
    return t * t * (3 - 2 * t);
}

Face::Spot at_vertex(std::uint32_t v) { return {{v, v, v}, {1, 0, 0}}; }

// One vertex for each degree and a half of the edge.
std::vector<std::uint32_t> edge_line(const Face::Eye& eye, const Dome& dome, std::span<const vec3> positions) {
    std::map<int, std::vector<std::pair<double, std::uint32_t>>> bins;
    for (const auto v : eye.edge) {
        const auto p = dome.at(dvec3(positions[v]));
        bins[int(std::lround(std::atan2(p.y - Dome::size / 2, p.x - Dome::size / 2) * 240 / (2 * std::numbers::pi)))].push_back({p.z, v});
    }
    std::vector<std::uint32_t> result;
    for (auto& [bin, list] : bins) {
        const auto middle = list.begin() + std::ptrdiff_t(list.size() / 2);
        std::ranges::nth_element(list, middle);
        result.push_back(middle->second);
    }
    return result;
}
} // namespace

Face::Seating::Seating(const Mesh& rest, const Face& face, std::span<const float> zone, const cymcp::Cancellation& cancellation)
    : face_(face), cancellation_(cancellation), field_(std::make_unique<Field>()) {
    auto& f = *field_;
    f.local.assign(rest.vertices.size(), Field::none);
    for (std::size_t i = 0; i < face.skin_.size(); i += 3) {
        const auto* t = face.skin_.data() + i;
        if (!(zone[t[0]] > 0 || zone[t[1]] > 0 || zone[t[2]] > 0)) continue;
        for (int k = 0; k < 3; ++k) {
            auto& v = f.local[t[k]];
            if (v == Field::none) {
                v = static_cast<std::uint32_t>(f.vertices.size());
                f.vertices.push_back(t[k]);
                f.skin.vertices.push_back(rest.vertices[t[k]]);
                f.freedom.push_back(zone[t[k]]);
            }
            f.skin.indices.push_back(v);
        }
    }
    f.join();
    f.smooth.emplace(f.skin, f.freedom, cancellation, 5000);
    // Corrections stay within half a centimetre.
    f.smooth->prepare(.002, .004, .032);
}
Face::Seating::~Seating() = default;

std::vector<vec3> Face::Seating::lids(std::span<const vec3> positions, const Seat& seat) const {
    const auto& f = *field_;
    std::vector<vec3> moves(positions.size()), moved(positions.begin(), positions.end());
    std::vector<dvec3> nodes(f.smooth->size());
    Goals goals;
    for (int turn = 0; turn < 6; ++turn) {
        cancellation_.check();
        for (auto& [key, goal] : goals) goal.missing = 0;
        double worst = 0;
        const auto want = [&](std::tuple<int, std::size_t, int, int> key, const Spot& spot, dvec3 direction, double missing, bool still) {
            auto& goal = goals[key];
            if (goal.missing != 0 && std::abs(goal.missing) >= std::abs(missing)) return;
            goal = {spot, direction, missing, still};
            worst = std::max(worst, std::abs(missing));
        };
        for (std::size_t e = 0; e < face_.eyes_.size(); ++e) {
            const auto& eye = face_.eyes_[e];
            const int step = std::max(4, int(.001 / Dome(eye).pixel()));
            const bool close = !seat.close.empty() && seat.close[e];
            LidFaults faults{seat.low, seat.rest, {}, {}};
            const double excess = face_.lids(e, moved, cancellation_, &faults).edge - seat.high;
            for (const auto& at : faults.sunk) want({0, e, at.x / step, at.y / step}, at.spot, at.out, seat.low + .02 - at.gap, !close);
            // The whole edge comes back by what its usual gap has in excess. The corners keep their own distance.
            if (seat.rest && excess > 0) for (const auto& at : faults.edge) if (at.gap > seat.high)
                want({1, e, at.x / step, at.y / step}, at.spot, at.out, -std::min(excess + .03, at.gap - seat.high), !close);
            if (!close) continue;
            const FrontView view(eye);
            RasterBuffer cover;
            const auto open = view.open(moved, cover, cancellation_);
            const auto screen = view.project(eye.cover, moved);
            const int wide = std::max(4, int(.001 / view.pixel()));
            for (int x = 0; x < FrontView::size; ++x) for (int y = 1; y + 1 < FrontView::size; ++y) {
                const auto at = [&](int row) { return std::size_t(row) * FrontView::size + x; };
                if (!open[at(y)] || open[at(y - 1)]) continue;
                int end = y;
                while (end + 1 < FrontView::size && open[at(end)]) ++end;
                const double height = 1000 * (end - y) * view.pixel() + .15;
                const auto spot = [&](int row) -> std::optional<Spot> {
                    if (!cover.covered(at(row))) return {};
                    const auto triangle = cover.triangle[at(row)];
                    Spot result;
                    std::array<ScreenPoint, 3> t;
                    for (std::size_t k = 0; k < 3; ++k) {
                        const auto own = eye.cover.indices[3 * std::size_t(triangle) + k];
                        result.vertices[k] = eye.cover.vertices[own];
                        t[k] = screen[own];
                    }
                    result.weights = screen_weights(t[0], t[1], t[2], x + .5, row + .5);
                    return result;
                };
                // The upper lid comes down more than the lower one rises.
                if (const auto upper = spot(y - 1)) want({2, e, x / wide, 0}, *upper, -view.up(), .75 * height, false);
                if (const auto lower = spot(end)) want({2, e, x / wide, 1}, *lower, view.up(), .25 * height, false);
                y = end;
            }
        }
        if (worst < .03) break;
        std::vector<SmoothField::Shares> places;
        std::vector<SmoothField::Pull> pulls;
        f.ask(goals, nodes, places, pulls);
        if (pulls.empty()) break;
        nodes = f.smooth->pull(places, pulls, nodes, cancellation_);
        f.move(positions, nodes, moves, moved);
    }
    if (!seat.lining) return moves;

    // The lining goes under the eyeball right behind the edge, so the edge stays a clean line.
    const auto& points = f.points;
    std::vector<unsigned char> outer(points.size()), movable(points.size());
    std::vector<vec3> dive(points.size());
    for (const auto& eye : face_.eyes_) for (const auto v : eye.lids.vertices) if (f.local[v] != Field::none) outer[points[f.local[v]]] = 1;
    for (std::size_t e = 0; e < face_.eyes_.size(); ++e) {
        const auto& eye = face_.eyes_[e];
        const Dome dome(eye);
        const auto globe = dome.draw(eye.ball, moved, cancellation_), skin = dome.draw(eye.lids, moved, cancellation_);
        const auto opening = largest(enclosed(skin), Dome::size);
        const auto gap = [&](vec3 at, bool visible) -> std::optional<double> {
            const auto p = dome.at(dvec3(at));
            if (!(std::isfinite(p.z) && p.x >= 0 && p.y >= 0 && p.x < Dome::size && p.y < Dome::size)) return {};
            const auto i = std::size_t(p.y) * Dome::size + std::size_t(p.x);
            if (!globe.covered(i) || dome.angle(p.x, p.y) > 1.45) return {};
            if (visible && !opening[i]) return {};
            return 1000 * (p.z - globe.depth[i]);
        };
        // Near the corners the lids leave the eyeball, and nothing has to dive there.
        int left = Dome::size, right = 0;
        for (std::size_t i = 0; i < eye.open.size(); ++i) if (eye.open[i]) left = std::min(left, int(i % Dome::size)), right = std::max(right, int(i % Dome::size));
        const auto inside = [&](vec3 at) {
            const double across = (dome.at(dvec3(at)).x - left) / std::max(1, right - left);
            return smooth_step(std::min(across, 1 - across), .1, .25);
        };
        struct Edge { vec3 at; double gap; };
        std::vector<Edge> edge;
        for (const auto v : edge_line(eye, dome, positions)) edge.push_back({moved[v], std::clamp(gap(moved[v], false).value_or(0.), 0., 4.)});
        if (edge.size() < 6) continue;
        parallel_blocks(eye.lining.size(), 512, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                const auto v = eye.lining[i], own = f.local[v];
                if (own == Field::none || outer[points[own]] || !(f.freedom[own] > 0)) continue;
                // The outer side hides the rest of the lining.
                const auto g = gap(moved[v], true);
                if (!g) continue;
                double nearest = 1e30, sum = 0, total = 0;
                for (std::size_t k = 0; k < edge.size(); ++k) {
                    // A hole in the line is a corner that was not found.
                    const auto &a = edge[k], &b = edge[(k + 1) % edge.size()];
                    const auto along = b.at - a.at;
                    const float length = glm::dot(along, along);
                    const float t = length > 0 && length < 9e-6f ? std::clamp(glm::dot(moved[v] - a.at, along) / length, 0.f, 1.f) : 0.f;
                    const double d = 1000 * double(glm::distance(a.at + t * along, moved[v])), w = 1 / (.01 + d * d * d * d);
                    nearest = std::min(nearest, d);
                    sum += w * std::lerp(a.gap, b.gap, double(t));
                    total += w;
                }
                const double start = sum / total, reach = 1.5 * start + .3; // The rim of the lid.
                const double target = start * (1 - smooth_step(nearest, 0, reach)) - seat.dive * smooth_step(nearest, .35 * reach, 1.6 * reach + .5);
                if (*g <= target) continue;
                if (points[own] != own) continue;
                dive[own] = vec3(glm::normalize(dvec3(moved[v]) - eye.centre) * ((target - *g) * .001 * f.freedom[own] * inside(moved[v])));
            }
        });
    }
    if (std::ranges::all_of(dive, [](vec3 d) { return d == vec3(0); })) return moves;
    for (const auto& eye : face_.eyes_) for (const auto v : eye.lining) if (const auto own = f.local[v]; own != Field::none)
        movable[points[own]] = !outer[points[own]] && f.freedom[own] > 0 ? 1 : 0;
    f.calm(moved, dive, movable);
    for (std::size_t i = 0; i < f.vertices.size(); ++i) moves[f.vertices[i]] += dive[points[i]];
    return moves;
}

std::vector<vec3> Face::Seating::lips(std::span<const vec3> positions, double crossing, bool close) const {
    const auto& f = *field_;
    std::vector<vec3> moves(positions.size()), moved(positions.begin(), positions.end());
    std::vector<dvec3> nodes(f.smooth->size());
    Goals goals;
    for (int turn = 0; turn < 6; ++turn) {
        LipFaults faults;
        face_.lips(moved, cancellation_, &faults);
        for (auto& [key, goal] : goals) goal.missing = 0;
        double worst = 0;
        const auto want = [&](int kind, dvec3 at, const Spot& spot, dvec3 direction, double missing) {
            auto& goal = goals[{kind, std::size_t(std::lround(at.x * 1000) + 100000), int(std::lround(at.y * 1000)), int(std::lround(at.z * 1000))}];
            if (goal.missing != 0 && std::abs(goal.missing) >= std::abs(missing)) return;
            goal = {spot, direction, missing, kind == 2};
            worst = std::max(worst, std::abs(missing));
        };
        const auto rest = [&](const Spot& s) {
            dvec3 p(0);
            for (int k = 0; k < 3; ++k) p += s.weights[k] * dvec3(positions[s.vertices[std::size_t(k)]]);
            return p;
        };
        if (close) for (const auto& slit : faults.slits) if (slit.height > .1) {
            want(0, rest(slit.upper), slit.upper, -face_.lips_up_, .5 * slit.height + .05);
            want(1, rest(slit.lower), slit.lower, face_.lips_up_, .5 * slit.height + .05);
        }
        // Both lips show up here, so each one goes back half of the way.
        for (const auto& c : faults.crossings) if (c.depth > crossing) want(2, dvec3(positions[c.vertex]), at_vertex(c.vertex), -c.normal, .5 * (c.depth - crossing) + .05);
        if (worst < .06) break;
        std::vector<SmoothField::Shares> places;
        std::vector<SmoothField::Pull> pulls;
        f.ask(goals, nodes, places, pulls);
        if (pulls.empty()) break;
        nodes = f.smooth->pull(places, pulls, nodes, cancellation_);
        f.move(positions, nodes, moves, moved);
    }
    return moves;
}
} // namespace meshshade
