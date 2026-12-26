// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/character_fit.hpp"
#include "meshshade/surface.hpp"
#include "parallel.hpp"
#include "weld.hpp"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat3x3.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace meshshade {
using glm::vec3;

bool same_topology(const Mesh& reference, const Mesh& mesh) {
    if (reference.vertices.size() != mesh.vertices.size() || reference.indices != mesh.indices ||
        reference.face_count() != mesh.face_count()) return false;
    for (std::size_t i = 0; i < reference.face_count(); ++i)
        if (reference.face_width(i) != mesh.face_width(i)) return false;
    return true;
}

MorphTarget extract_delta(const Mesh& neutral, const Mesh& shape, std::string name, float weight) {
    if (!same_topology(neutral, shape)) throw std::invalid_argument("Morph requires unchanged vertex and polygon order");
    if (name.empty() || !std::isfinite(weight)) throw std::invalid_argument("Invalid morph name or weight");
    auto deltas = std::make_shared<std::vector<MorphDelta>>();
    for (std::size_t i = 0; i < shape.vertices.size(); ++i) {
        const auto dp = shape.vertices[i].position - neutral.vertices[i].position;
        const auto dn = shape.vertices[i].normal - neutral.vertices[i].normal;
        if (dp != vec3(0) || dn != vec3(0)) deltas->push_back({static_cast<std::uint32_t>(i), dp, dn});
    }
    return {std::move(name), weight, std::move(deltas)};
}

MorphShading::MorphShading(const Mesh& neutral) : neutral_(neutral), points_(coincident_vertices(neutral)), owner_(points_.size()) {
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> clusters;
    for (std::uint32_t i = 0; i < owner_.size(); ++i) {
        owner_[i] = i;
        if (points_[i] == i) continue;
        auto& leaders = clusters[points_[i]];
        if (leaders.empty()) leaders.push_back(points_[i]);
        const auto match = std::ranges::find_if(leaders, [&](auto other) {
            return glm::dot(neutral.vertices[other].normal, neutral.vertices[i].normal) > .9999f;
        });
        if (match == leaders.end()) leaders.push_back(i);
        else owner_[i] = *match;
    }
}

std::vector<MorphDelta> MorphShading::complete(std::span<const MorphDelta> moves, bool keep_unchanged) const {
    const auto n = points_.size();
    const auto& indices = neutral_.indices;
    constexpr auto none = UINT32_MAX;
    std::vector<std::uint32_t> row(n, none), slot(n, none);
    std::vector<unsigned char> touched(n);
    for (std::size_t r = 0; r < moves.size(); ++r) {
        row.at(moves[r].vertex) = static_cast<std::uint32_t>(r);
        touched[points_[moves[r].vertex]] = 1;
    }
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const auto* t = indices.data() + i;
        if ((row[t[0]] & row[t[1]] & row[t[2]]) == none) continue;
        for (int k = 0; k < 3; ++k) touched[points_[t[k]]] = 1;
    }
    struct Sums { glm::dvec3 before{}, after{}; };
    std::vector<Sums> sums;
    std::vector<std::uint32_t> around;
    for (std::uint32_t i = 0; i < n; ++i) if (touched[points_[i]]) {
        around.push_back(i);
        if (owner_[i] == i) slot[i] = static_cast<std::uint32_t>(sums.size()), sums.emplace_back();
        else slot[i] = slot[owner_[i]];
    }
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const auto* t = indices.data() + i;
        if ((slot[t[0]] & slot[t[1]] & slot[t[2]]) == none) continue;
        std::array<glm::dvec3, 3> before, after;
        for (int k = 0; k < 3; ++k) {
            before[k] = after[k] = neutral_.vertices[t[k]].position;
            if (row[t[k]] != none) after[k] += glm::dvec3(moves[row[t[k]]].position);
        }
        const auto a = glm::cross(before[1] - before[0], before[2] - before[0]);
        const auto b = glm::cross(after[1] - after[0], after[2] - after[0]);
        for (int k = 0; k < 3; ++k) if (slot[t[k]] != none) {
            sums[slot[t[k]]].before += a;
            sums[slot[t[k]]].after += b;
        }
    }
    std::vector<MorphDelta> result;
    result.reserve(around.size());
    for (const auto i : around) {
        const auto& sum = sums[slot[i]];
        const double a = glm::length(sum.before), b = glm::length(sum.after);
        const MorphDelta delta{i, row[i] == none ? vec3(0) : moves[row[i]].position,
                               a > 0 && b > 0 ? vec3(sum.after / b - sum.before / a) : vec3(0)};
        if (keep_unchanged || delta.position != vec3(0) || delta.normal != vec3(0)) result.push_back(delta);
    }
    return result;
}

Mesh apply_morphs(const Mesh& neutral, std::span<const MorphTarget> morphs, std::string_view solo) {
    Mesh result = neutral;
    for (const auto& morph : morphs) {
        const float w = solo.empty() ? morph.weight : float(morph.name == solo);
        if (!w) continue;
        if (!std::isfinite(w) || !morph.deltas) throw std::invalid_argument("Invalid morph");
        for (const auto& d : *morph.deltas) {
            auto& v = result.vertices.at(d.vertex);
            v.position += w * d.position;
            v.normal += w * d.normal;
        }
    }
    for (std::size_t i = 0; i < result.vertices.size(); ++i) {
        auto& n = result.vertices[i].normal;
        if (n != neutral.vertices[i].normal && std::abs(glm::dot(n, n) - 1.f) > 1e-6f)
            n = glm::dot(n, n) > 1e-16f ? glm::normalize(n) : neutral.vertices[i].normal;
    }
    result.custom_normals = true;
    return result;
}

namespace {
using glm::dvec3;

// Least squares similarity between two lists of points.
struct Similarity {
    double scale = 1;
    glm::dmat3 rotation{1};
    dvec3 from{}, to{};
    dvec3 operator()(dvec3 p) const { return scale * (rotation * (p - from)) + to; }
    dvec3 unscaled(dvec3 p) const { return rotation * (p - from) + to; }
};

class SimilarityFit {
public:
    void center(dvec3 source, dvec3 target, double weight) {
        total_ += weight;
        fit_.from += weight * source;
        fit_.to += weight * target;
    }
    void begin() {
        fit_.from /= total_;
        fit_.to /= total_;
    }
    void add(dvec3 source, dvec3 target, double weight) {
        source -= fit_.from;
        target -= fit_.to;
        spread_ += weight * glm::dot(source, source);
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) s_[i][j] += weight * source[i] * target[j];
    }
    // Horn: the rotation is the main eigenvector of a symmetric matrix, found by Jacobi rotations.
    Similarity solve() {
        const auto& s = s_;
        double m[4][4]{{s[0][0] + s[1][1] + s[2][2], s[1][2] - s[2][1], s[2][0] - s[0][2], s[0][1] - s[1][0]},
                       {0, s[0][0] - s[1][1] - s[2][2], s[0][1] + s[1][0], s[2][0] + s[0][2]},
                       {0, 0, s[1][1] - s[0][0] - s[2][2], s[1][2] + s[2][1]},
                       {0, 0, 0, s[2][2] - s[0][0] - s[1][1]}};
        double v[4][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
        for (int i = 0; i < 4; ++i) for (int j = 0; j < i; ++j) m[i][j] = m[j][i];
        for (int sweep = 0; sweep < 50; ++sweep) {
            double off = 0, diagonal = 0;
            for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) (i == j ? diagonal : off) += m[i][j] * m[i][j];
            if (off <= 1e-30 * diagonal) break;
            for (int p = 0; p < 3; ++p) for (int q = p + 1; q < 4; ++q) {
                if (m[p][q] == 0) continue;
                const double theta = (m[q][q] - m[p][p]) / (2 * m[p][q]);
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), k = t * c;
                for (int i = 0; i < 4; ++i) {
                    const double a = m[i][p], b = m[i][q];
                    m[i][p] = c * a - k * b;
                    m[i][q] = k * a + c * b;
                }
                for (int i = 0; i < 4; ++i) {
                    const double a = m[p][i], b = m[q][i];
                    m[p][i] = c * a - k * b;
                    m[q][i] = k * a + c * b;
                }
                for (int i = 0; i < 4; ++i) {
                    const double a = v[i][p], b = v[i][q];
                    v[i][p] = c * a - k * b;
                    v[i][q] = k * a + c * b;
                }
            }
        }
        int best = 0;
        for (int i = 1; i < 4; ++i) if (m[i][i] > m[best][best]) best = i;
        if (!(spread_ > 0) || !(m[best][best] > 0)) throw std::invalid_argument("The skin around the zone is too small to seat the donor");
        fit_.rotation = glm::mat3_cast(glm::normalize(glm::dquat(v[0][best], v[1][best], v[2][best], v[3][best])));
        fit_.scale = m[best][best] / spread_;
        return fit_;
    }

private:
    double total_{}, spread_{}, s_[3][3]{};
    Similarity fit_;
};

// Separate closed shells, apart from the largest one which is the skin. Returns the shell of each vertex, or none.
std::vector<std::uint32_t> closed_parts(const Mesh& mesh, const std::vector<std::uint32_t>& points,
                                        const std::vector<float>& weights, std::size_t& count) {
    std::vector<std::uint32_t> parent(points);
    const auto root = [&](std::uint32_t a) {
        while (parent[a] != a) a = parent[a] = parent[parent[a]];
        return a;
    };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) for (int k = 1; k < 3; ++k) {
        const auto a = root(points[mesh.indices[i]]), b = root(points[mesh.indices[i + k]]);
        parent[std::max(a, b)] = std::min(a, b);
    }
    for (auto& p : parent) p = root(p);
    std::vector<std::uint32_t> faces(parent.size());
    std::vector<unsigned char> reached(parent.size());
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) ++faces[parent[mesh.indices[i]]];
    for (std::size_t i = 0; i < parent.size(); ++i) if (weights[i] > 0) reached[parent[i]] = 1;
    reached[std::ranges::max_element(faces) - faces.begin()] = 0;
    struct Edge { std::uint32_t shell, a, b; auto operator<=>(const Edge&) const = default; };
    std::vector<Edge> edges;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) if (reached[parent[mesh.indices[i]]]) {
        const auto a = points[mesh.indices[i]], b = points[mesh.indices[i % 3 == 2 ? i - 2 : i + 1]];
        edges.push_back({parent[a], std::min(a, b), std::max(a, b)});
    }
    std::ranges::sort(edges);
    for (std::size_t i = 0, end; i < edges.size(); i = end) {
        for (end = i + 1; end < edges.size() && edges[end] == edges[i];) ++end;
        if (end - i != 2) reached[edges[i].shell] = 0;
    }
    count = std::ranges::count(reached, 1);
    for (auto& p : parent) if (!reached[p]) p = UINT32_MAX;
    return parent;
}
} // namespace

namespace {
dvec3 position(const Mesh& mesh, std::size_t i) { return dvec3(mesh.vertices[i].position); }

// Where the zone of a donor sits on the face.
struct ZoneSeat {
    std::vector<std::uint32_t> points; // First copy of each vertex.
    std::vector<float> weights;        // Closed parts count whole.
    bool pair = true;                  // Two separate places.
    unsigned source{};                 // Larger side.
    std::array<Similarity, 2> fits;    // One a side.
    Similarity whole;
};
unsigned side_of(const Mesh& neutral, std::size_t i, const ZoneMorphOptions& options) {
    return neutral.vertices[i].position[options.mirror_axis] < options.plane ? 1u : 0u;
}

ZoneSeat seat_zone(const Mesh& neutral, const Mesh& donor, const Zone& zone, const ZoneMorphOptions& options, ZoneMorphReport& report) {
    if (!same_topology(neutral, donor)) throw std::invalid_argument("A donor needs the same vertex and polygon order");
    if (!options.shape && !options.size && !options.position) throw std::invalid_argument("Choose shape, size or position");
    if (!(options.ring_low < options.ring_high) || options.mirror_axis > 1) throw std::invalid_argument("Invalid ring or mirror axis");
    const auto n = neutral.vertices.size();
    ZoneSeat result;
    result.points = coincident_vertices(neutral);
    result.weights = zone_weights(zone, n);
    const auto& points = result.points;
    auto& weights = result.weights;
    auto& fits = result.fits;
    auto& pair = result.pair;
    for (const auto& v : *zone.values) weights[points[v.vertex]] = std::max(weights[points[v.vertex]], v.value);
    for (std::size_t i = 0; i < n; ++i) weights[i] = weights[points[i]];

    // A part of its own moves with the donor or stays. Half a move would bend it.
    const auto skin = weights;
    std::vector<std::uint32_t> part(n, UINT32_MAX);
    if (options.rigid_parts) {
        part = closed_parts(neutral, points, weights, report.rigid_parts);
        std::vector<double> sum(report.rigid_parts ? n : 0);
        std::vector<std::uint32_t> size(sum.size());
        for (std::size_t i = 0; i < sum.size(); ++i) if (part[i] != UINT32_MAX) sum[part[i]] += weights[i], ++size[part[i]];
        for (std::size_t i = 0; i < sum.size(); ++i) if (part[i] != UINT32_MAX) weights[i] = sum[part[i]] >= .5 * size[part[i]] ? 1.f : 0.f;
    }

    // Eyes, ears and cheekbones are two separate places. Each gets its own fit.
    std::array<double, 2> amount{};
    for (std::size_t i = 0; i < n; ++i) amount[side_of(neutral, i, options)] += weights[i];
    for (std::size_t i = 0; pair && i < neutral.indices.size(); i += 3) {
        const auto* t = neutral.indices.data() + i;
        pair = !(std::max({skin[t[0]], skin[t[1]], skin[t[2]]}) > options.ring_low && (side_of(neutral, t[0], options) != side_of(neutral, t[1], options) || side_of(neutral, t[0], options) != side_of(neutral, t[2], options)));
    }
    pair = pair && amount[0] > 0 && amount[1] > 0;
    result.source = amount[1] > amount[0] ? 1u : 0u;
    for (unsigned side = 0; side < (pair ? 2u : 1u); ++side) {
        std::vector<std::uint32_t> ring;
        for (std::uint32_t i = 0; i < n; ++i)
            if (part[i] == UINT32_MAX && skin[i] > options.ring_low && skin[i] < options.ring_high && (!pair || side_of(neutral, i, options) == side)) ring.push_back(i);
        if (ring.size() < 3) throw std::invalid_argument("Give the zone a soft edge, or widen ring. The skin between those values seats the donor");
        SimilarityFit fit;
        for (const auto i : ring) fit.center(position(donor, i), position(neutral, i), 1);
        fit.begin();
        for (const auto i : ring) fit.add(position(donor, i), position(neutral, i), 1);
        fits[side] = fit.solve();
        double gap = 0;
        for (const auto i : ring) gap += glm::length(fits[side](position(donor, i)) - position(neutral, i));
        report.sides.push_back({fits[side].scale, gap / double(ring.size()), ring.size()});
    }
    if (!pair) fits[1] = fits[0];
    if (options.position) {
        const auto head = options.head ? zone_weights(*options.head, n) : std::vector<float>(n, 1.f);
        SimilarityFit fit;
        for (std::size_t i = 0; i < n; ++i) if (head[i] > 0) fit.center(position(donor, i), position(neutral, i), head[i]);
        fit.begin();
        for (std::size_t i = 0; i < n; ++i) if (head[i] > 0) fit.add(position(donor, i), position(neutral, i), head[i]);
        result.whole = fit.solve();
    }
    return result;
}
} // namespace

std::vector<MorphTarget> extract_zone(const Mesh& neutral, const Mesh& donor, const Zone& zone, const std::string& name,
                                      const ZoneMorphOptions& options, ZoneMorphReport& report) {
    const auto n = neutral.vertices.size();
    const auto [points, weights, pair, source, fits, whole] = seat_zone(neutral, donor, zone, options, report);
    const auto axis = options.mirror_axis;
    const auto side = [&](std::size_t i) { return side_of(neutral, i, options); };

    // Three displacement fields before the weight: shape, size and position. Each starts from the previous ones.
    using Moves = std::array<dvec3, 3>;
    const auto field = [&](std::size_t i, unsigned on) -> Moves {
        const auto a = position(neutral, i), b = position(donor, i);
        const auto seated = fits[on](b), full = fits[on].unscaled(b);
        const dvec3 none(0);
        return {options.shape ? seated - a : none, options.size ? full - seated : none, options.position ? whole(b) - full : none};
    };
    std::vector<std::uint32_t> moved;
    for (std::uint32_t i = 0; i < n; ++i) if (weights[i] > 0) moved.push_back(i);
    std::vector<Moves> moves(moved.size());
    std::vector<std::uint32_t> row(n, UINT32_MAX);
    for (std::size_t r = 0; r < moved.size(); ++r) row[moved[r]] = static_cast<std::uint32_t>(r);
    if (options.mirror) {
        // Only the triangles around the reflected zone are searched.
        double reach = 0;
        vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
        for (const auto i : moved) {
            auto p = neutral.vertices[i].position;
            reach = std::max(reach, std::abs(double(p[axis]) - options.plane));
            p[axis] = 2 * options.plane - p[axis];
            low = glm::min(low, p);
            high = glm::max(high, p);
        }
        const auto margin = .25f * (high - low);
        auto opposite = std::make_shared<Mesh>();
        opposite->vertices = neutral.vertices;
        for (std::size_t i = 0; i < neutral.indices.size(); i += 3) {
            const auto* t = neutral.indices.data() + i;
            const auto p = neutral.vertices[t[0]].position;
            if (glm::all(glm::greaterThanEqual(p, low - margin)) && glm::all(glm::lessThanEqual(p, high + margin)))
                opposite->indices.insert(opposite->indices.end(), t, t + 3);
        }
        if (opposite->indices.empty()) throw std::invalid_argument("Nothing faces this zone across the mirror plane");
        const MeshSurface surface(opposite);
        parallel_blocks(moved.size(), 256, [&](std::size_t begin, std::size_t end) {
            for (auto r = begin; r < end; ++r) {
                const auto i = moved[r];
                if (points[i] != i) continue;
                auto p = neutral.vertices[i].position;
                const double distance = std::abs(double(p[axis]) - options.plane);
                p[axis] = 2 * options.plane - p[axis];
                auto normal = neutral.vertices[i].normal;
                normal[axis] = -normal[axis];
                // The two walls of a nostril are close. Stay on the one that faces the same way.
                auto hit = surface.nearest(p, std::numeric_limits<float>::infinity(), normal, .5f);
                if (!hit) hit = surface.nearest(p, std::numeric_limits<float>::infinity());
                Moves other{};
                for (int k = 0; k < 3; ++k) {
                    const auto corner = field(opposite->indices[3 * std::size_t(hit->triangle) + k], pair ? 1 - side(i) : 0);
                    for (int m = 0; m < 3; ++m) other[m] += double(hit->weights[k]) * corner[m];
                }
                for (auto& m : other) m[axis] = -m[axis];
                const auto own = field(i, side(i));
                // Both sides meet halfway at the plane, so the reflection leaves no crease.
                const double u = std::min(1., distance / (.1 * reach + 1e-12)), keep = .5 + .5 * u * u * (3 - 2 * u);
                const bool computed = side(i) == source;
                for (int m = 0; m < 3; ++m) moves[r][m] = computed ? keep * own[m] + (1 - keep) * other[m]
                                                                   : keep * other[m] + (1 - keep) * own[m];
            }
        });
        // The two sides never match exactly, so a crease may fold the reflection. Even out the moves there.
        std::vector<std::array<std::uint32_t, 3>> faces;
        for (std::size_t i = 0; i < neutral.indices.size(); i += 3) {
            const std::array t{points[neutral.indices[i]], points[neutral.indices[i + 1]], points[neutral.indices[i + 2]]};
            if (std::ranges::any_of(t, [&](auto v) { return row[v] != UINT32_MAX; })) faces.push_back(t);
        }
        struct Average { Moves sum{}; unsigned count{}; };
        std::vector<unsigned char> folded(n); // Grows by one ring a round, until nothing folds.
        for (int round = 0; round < 50; ++round) {
            bool any = false;
            for (const auto& t : faces) {
                std::array<dvec3, 3> before, after;
                for (int k = 0; k < 3; ++k) {
                    before[k] = after[k] = position(neutral, t[k]);
                    if (row[t[k]] != UINT32_MAX) for (const auto& m : moves[row[t[k]]]) after[k] += double(weights[t[k]]) * m;
                }
                const auto normal = [](const auto& c) { return glm::cross(c[1] - c[0], c[2] - c[0]); };
                const auto a = normal(before), b = normal(after);
                if (glm::dot(a, b) > .1 * glm::length(a) * glm::length(b)) continue;
                any = true;
                for (const auto v : t) folded[v] = 1;
            }
            if (!any) break;
            auto area = folded;
            for (const auto& t : faces) if (folded[t[0]] || folded[t[1]] || folded[t[2]]) for (const auto v : t) area[v] = 1;
            folded = area;
            std::unordered_map<std::uint32_t, Average> averages;
            for (const auto& t : faces) for (int k = 0; k < 3; ++k) if (area[t[k]] && row[t[k]] != UINT32_MAX) {
                auto& average = averages[t[k]];
                for (const auto v : t) if (row[v] != UINT32_MAX) {
                    for (int m = 0; m < 3; ++m) average.sum[m] += moves[row[v]][m];
                    ++average.count;
                }
            }
            for (const auto& [v, average] : averages) for (int m = 0; m < 3; ++m) moves[row[v]][m] = average.sum[m] / double(average.count);
        }
        // Copies of a point move together, whichever triangle each would have found.
        for (std::size_t r = 0; r < moved.size(); ++r) moves[r] = moves[row[points[moved[r]]]];
    } else for (std::size_t r = 0; r < moved.size(); ++r) moves[r] = field(moved[r], side(moved[r]));

    // Each stage adds one field, rounded like the targets so that seams keep identical copies.
    const std::array<bool, 3> wanted{options.shape, options.size, options.position};
    std::array<std::vector<MorphDelta>, 4> stages;
    for (auto& rows : stages) rows.reserve(moved.size());
    std::vector<std::array<vec3, 3>> shares(moved.size());
    for (std::size_t r = 0; r < moved.size(); ++r) {
        vec3 total(0);
        for (int m = 0; m < 3; ++m) {
            shares[r][m] = vec3(double(weights[moved[r]]) * moves[r][m]);
            total += shares[r][m];
            stages[m + 1].push_back({moved[r], total, vec3(0)});
        }
        const double distance = glm::length(dvec3(total));
        report.max_move = std::max(report.max_move, distance);
        report.points += distance > 0;
    }
    for (std::size_t i = 0; i < neutral.indices.size(); i += 3) {
        const auto* t = neutral.indices.data() + i;
        if (row[t[0]] == UINT32_MAX && row[t[1]] == UINT32_MAX && row[t[2]] == UINT32_MAX) continue;
        std::array<dvec3, 3> before, after;
        for (int k = 0; k < 3; ++k) {
            before[k] = after[k] = position(neutral, t[k]);
            if (row[t[k]] != UINT32_MAX) after[k] += dvec3(stages[3][row[t[k]]].position);
        }
        const auto normal = [](const auto& c) { return glm::cross(c[1] - c[0], c[2] - c[0]); };
        ++report.faces;
        report.flipped_faces += glm::dot(normal(before), normal(after)) < 0;
    }
    const MorphShading shading(neutral);
    std::vector<MorphTarget> targets;
    std::vector<MorphDelta> previous;
    constexpr const char* suffixes[]{"", "_size", "_position"};
    const bool alone = options.shape + options.size + options.position == 1;
    for (int m = 0; m < 3; ++m) {
        if (!wanted[m]) continue;
        // Every stage lists the same vertices, so the rows match.
        auto rows = shading.complete(stages[m + 1], true);
        auto deltas = std::make_shared<std::vector<MorphDelta>>();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto r = row[rows[i].vertex];
            const MorphDelta delta{rows[i].vertex, r == UINT32_MAX ? vec3(0) : shares[r][m],
                                   previous.empty() ? rows[i].normal : rows[i].normal - previous[i].normal};
            if (delta.position != vec3(0) || delta.normal != vec3(0)) deltas->push_back(delta);
        }
        targets.push_back({alone ? name : name + suffixes[m], 0.f, std::move(deltas), "FaceIdentity"});
        previous = std::move(rows);
    }
    return targets;
}

std::vector<std::vector<MorphDelta>> blend_expressions(const Mesh& neutral, std::span<const MorphTarget* const> expressions, std::span<const ZoneBlend> zones,
                                                       std::vector<ZoneBlendReport>& reports, std::vector<unsigned char>& blended) {
    const auto n = neutral.vertices.size();
    struct Law { std::vector<float> weights; std::array<glm::dmat3, 2> carry; };
    std::vector<Law> laws;
    blended.assign(n, 0);
    for (const auto& zone : zones) {
        auto options = zone.options;
        options.shape = true;
        options.position = zone.position != 0;
        auto& report = reports.emplace_back();
        auto seat = seat_zone(neutral, *zone.donor, *zone.zone, options, report.seat);
        auto& law = laws.emplace_back();
        for (int side = 0; side < 2; ++side) {
            const auto& fit = seat.fits[side];
            law.carry[side] = (zone.shape * fit.scale + zone.size * (1 - fit.scale)) * fit.rotation;
            if (zone.position != 0) law.carry[side] += double(zone.position) * (seat.whole.scale * seat.whole.rotation - fit.rotation);
        }
        law.weights = std::move(seat.weights);
        if (zone.shape != 0 || zone.size != 0 || zone.position != 0)
            for (std::size_t i = 0; i < n; ++i) blended[i] |= law.weights[i] > 0;
        for (const auto* expression : expressions) report.expressions += std::ranges::find(zone.expressions, expression->name, &MorphTarget::name) != zone.expressions.end();
    }
    std::vector<std::vector<MorphDelta>> result(expressions.size());
    parallel_blocks(expressions.size(), 1, [&](std::size_t begin, std::size_t end) {
        std::vector<dvec3> sum(n);
        std::vector<unsigned char> listed(n);
        std::vector<std::uint32_t> rows;
        const auto add = [&](std::uint32_t v, dvec3 d) {
            sum[v] += d;
            if (!listed[v]) listed[v] = 1, rows.push_back(v);
        };
        for (auto e = begin; e < end; ++e) {
            for (const auto& d : *expressions[e]->deltas) add(d.vertex, dvec3(d.position));
            for (std::size_t z = 0; z < zones.size(); ++z) {
                const auto donor = std::ranges::find(zones[z].expressions, expressions[e]->name, &MorphTarget::name);
                if (donor == zones[z].expressions.end()) continue;
                const auto& law = laws[z];
                if (zones[z].shape != 0) for (const auto& d : *expressions[e]->deltas) if (const double w = law.weights[d.vertex]; w > 0) add(d.vertex, -w * zones[z].shape * dvec3(d.position));
                for (const auto& d : *donor->deltas) if (const double w = law.weights[d.vertex]; w > 0)
                    add(d.vertex, w * (law.carry[side_of(neutral, d.vertex, zones[z].options)] * dvec3(d.position)));
            }
            std::ranges::sort(rows);
            for (const auto v : rows) {
                if (const vec3 d(sum[v]); d != vec3(0)) result[e].push_back({v, d, vec3(0)});
                sum[v] = dvec3(0);
                listed[v] = 0;
            }
            rows.clear();
        }
    });
    return result;
}

Zone extract_zone_mask(const Mesh& mesh, std::string name) {
    const auto points = coincident_vertices(mesh);
    std::vector<float> weights(points.size());
    for (std::size_t i = 0; i < points.size(); ++i)
        weights[points[i]] = std::max(weights[points[i]], mesh.vertices[i].mask);
    auto values = std::make_shared<std::vector<ZoneValue>>();
    for (std::size_t i = 0; i < points.size(); ++i)
        if (const float w = weights[points[i]]; w > 0) values->push_back({static_cast<std::uint32_t>(i), w});
    return {std::move(name), std::move(values)};
}

std::vector<float> zone_weights(const Zone& zone, std::size_t vertices) {
    std::vector<float> result(vertices);
    for (const auto& v : *zone.values) result.at(v.vertex) = v.value;
    return result;
}

std::vector<Zone> transfer_zones(const Mesh& before, const Mesh& after, std::span<const Zone> zones) {
    std::vector<Zone> result;
    if (zones.empty()) return result;
    struct Source { std::array<std::uint32_t, 3> corners; vec3 weights; };
    std::vector<Source> sources(after.vertices.size());
    const MeshSurface surface(std::shared_ptr<const Mesh>(std::shared_ptr<void>(), &before));
    parallel_blocks(sources.size(), 1024, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            const auto hit = surface.nearest(after.vertices[i].position, std::numeric_limits<float>::infinity());
            if (!hit) continue;
            const auto* t = before.indices.data() + 3 * std::size_t(hit->triangle);
            sources[i] = {{t[0], t[1], t[2]}, hit->weights};
        }
    });
    for (const auto& zone : zones) {
        const auto weights = zone_weights(zone, before.vertices.size());
        auto values = std::make_shared<std::vector<ZoneValue>>();
        for (std::size_t i = 0; i < sources.size(); ++i) {
            float w = 0;
            for (int k = 0; k < 3; ++k) if (sources[i].weights[k] > 0) w += sources[i].weights[k] * weights[sources[i].corners[k]];
            if (w > 1e-6f) values->push_back({static_cast<std::uint32_t>(i), std::min(w, 1.f)});
        }
        result.push_back({zone.name, std::move(values)});
    }
    return result;
}

namespace {
using Cell = std::array<std::int64_t, 3>;
using Index = std::uint32_t;
using Loop = std::array<Index, 4>;

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
    hash = (hash ^ value) * 0x9e3779b97f4a7c15ull;
    return hash ^ hash >> 32;
}

// Points kept at least a tolerance apart, found again through a hashed grid.
class PointGrid {
public:
    PointGrid(const Mesh& mesh, float tolerance)
        : mesh_(mesh), tolerance_(tolerance), size_(4.0 * tolerance),
          heads_(std::bit_ceil(std::max<std::size_t>(16, mesh.vertices.size() * 2)), UINT32_MAX),
          next_(mesh.vertices.size(), UINT32_MAX) {}
    void add(Index vertex) {
        auto& head = heads_[slot(cell(mesh_.vertices[vertex].position, 0))];
        next_[vertex] = head;
        head = vertex;
    }
    // Closest point within the tolerance, the first one of equals.
    Index nearest(vec3 p) const {
        // Most points stand far enough from the sides of their cell to need no other.
        const double reach = tolerance_ * 1.001;
        const auto low = cell(p, -reach), high = cell(p, reach);
        Index found = UINT32_MAX;
        float best = tolerance_;
        for (auto x = low[0]; x <= high[0]; ++x) for (auto y = low[1]; y <= high[1]; ++y) for (auto z = low[2]; z <= high[2]; ++z)
            for (auto i = heads_[slot({x, y, z})]; i != UINT32_MAX; i = next_[i]) {
                const float distance = glm::length(mesh_.vertices[i].position - p);
                if (distance < best || (distance == best && i < found)) { found = i; best = distance; }
            }
        return found;
    }

private:
    Cell cell(vec3 p, double offset) const {
        Cell key{};
        for (int i = 0; i < 3; ++i) key[i] = static_cast<std::int64_t>(std::floor((double(p[i]) + offset) / size_));
        return key;
    }
    std::size_t slot(const Cell& c) const {
        return mix(mix(mix(0, c[0]), c[1]), c[2]) & (heads_.size() - 1);
    }
    const Mesh& mesh_;
    float tolerance_;
    double size_;
    std::vector<Index> heads_, next_;
};

// Mirrored polygons without a counterpart. Each loop of one side cancels a loop of the other.
class LoopBalance {
public:
    explicit LoopBalance(std::size_t faces) : entries_(std::bit_ceil(std::max<std::size_t>(16, faces * 4))) {}
    void add(const Loop& loop, int amount) {
        std::uint64_t hash = 0;
        for (const auto v : loop) hash = mix(hash, v);
        for (auto at = hash & (entries_.size() - 1);; at = (at + 1) & (entries_.size() - 1)) {
            auto& entry = entries_[at];
            if (!entry.used) entry.loop = loop, entry.used = true;
            else if (entry.loop != loop) continue;
            entry.count += amount;
            return;
        }
    }
    std::size_t unmatched() const {
        std::size_t total = 0;
        for (const auto& entry : entries_) if (entry.count > 0) total += entry.count;
        return total;
    }

private:
    struct Entry { Loop loop{}; int count{}; bool used{}; };
    std::vector<Entry> entries_;
};

Loop canonical_loop(Loop loop, unsigned count) {
    Loop best = loop;
    for (unsigned i = 1; i < count; ++i) {
        std::rotate(loop.begin(), loop.begin() + 1, loop.begin() + count);
        best = std::min(best, loop);
    }
    return best;
}

bool has_uv(const Mesh& m) {
    return m.uv_present || std::ranges::any_of(m.vertices, [](const auto& v) { return v.uv != glm::vec2{}; });
}
} // namespace

CanonicalReport verify_canonical(const Mesh& ref, const Mesh& mesh, float tolerance, float plane, bool symmetry, unsigned mirror_axis) {
    if (!(tolerance >= 1e-9f) || !std::isfinite(tolerance) || !std::isfinite(plane) || mirror_axis > 1)
        throw std::invalid_argument("Invalid symmetry tolerance or plane");
    CanonicalReport report;
    report.vertex_count = ref.vertices.size() == mesh.vertices.size();
    report.vertex_order = same_topology(ref, mesh);
    report.uv_count = has_uv(ref) == has_uv(mesh) && std::ranges::all_of(Mesh::extra_uvs(), [&](auto layer) { return (ref.*layer).size() == (mesh.*layer).size(); }) &&
        (!has_uv(ref) || report.vertex_count);
    if (!report.vertex_count) return report;

    // Use the reference to identify split corners, independent of UV island layouts.
    PointGrid points(ref, tolerance);
    const auto n = mesh.vertices.size();
    std::vector<Index> welded(n), mirror(n, UINT32_MAX);
    const auto diff_uv = [&](std::size_t i) {
        return ref.vertices[i].uv != mesh.vertices[i].uv ||
               (report.uv_count && std::ranges::any_of(Mesh::extra_uvs(), [&](auto layer) { return !(ref.*layer).empty() && (ref.*layer)[i] != (mesh.*layer)[i]; }));
    };
    bool moved = false;
    for (Index i = 0; i < n; ++i) {
        const auto& a = ref.vertices[i];
        const auto& b = mesh.vertices[i];
        moved |= a.position != b.position;
        report.uv_mismatches += diff_uv(i);
        report.inverted_normals += glm::dot(a.normal, b.normal) < 0;
        auto j = points.nearest(a.position);
        if (j == UINT32_MAX) {
            points.add(i);
            j = i;
        } else if (a.uv != ref.vertices[j].uv || std::ranges::any_of(Mesh::extra_uvs(), [&](auto layer) { return !(ref.*layer).empty() && (ref.*layer)[i] != (ref.*layer)[j]; })) {
            if (diff_uv(i) || diff_uv(j) || !report.uv_count ||
                glm::length(b.position - mesh.vertices[j].position) > tolerance) ++report.broken_seams;
        }
        welded[i] = j;
    }
    // A pure permutation can leave indices untouched. Genuine deformations need not match positions.
    const auto signature = [](const Mesh& m) {
        std::uint64_t sum = 0;
        for (const auto& v : m.vertices) {
            std::uint64_t hash = 0;
            for (const auto word : point_key(v.position)) hash = mix(hash, word);
            sum += hash;
        }
        return sum;
    };
    if (moved && report.vertex_order && signature(ref) == signature(mesh)) {
        const auto sorted = [](const Mesh& m) {
            std::vector<std::array<float, 3>> points;
            points.reserve(m.vertices.size());
            for (const auto& v : m.vertices) points.push_back({v.position.x, v.position.y, v.position.z});
            std::ranges::sort(points);
            return points;
        };
        if (sorted(ref) == sorted(mesh)) report.vertex_order = false;
    }
    const auto normal = [](const Mesh& m, std::size_t i) {
        const auto p = m.vertices[m.indices[i]].position;
        return glm::cross(m.vertices[m.indices[i+1]].position - p, m.vertices[m.indices[i+2]].position - p);
    };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto face = normal(mesh, i);
        if (glm::length(face) < 1e-14f) {
            ++report.degenerate_faces;
            report.original.degenerate_faces += report.vertex_order && glm::length(normal(ref, i)) < 1e-14f;
        }
        else if (i < ref.indices.size() && glm::dot(normal(ref, i), face) < 0) ++report.inverted_faces;
    }
    if (!symmetry) return report;
    parallel_blocks(n, 16384, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            vec3 p = ref.vertices[i].position;
            p[mirror_axis] = 2 * plane - p[mirror_axis];
            mirror[i] = points.nearest(p);
        }
    });
    for (Index i = 0; i < n; ++i)
        if (mirror[i] == UINT32_MAX || mirror[mirror[i]] != welded[i]) ++report.asymmetric_vertices;
    report.original.asymmetric_vertices = report.asymmetric_vertices; // Only the reference defines them.
    // Match mirrored polygon cycles, reversing winding and ignoring the triangulation of quads.
    const auto unmatched = [&](const Mesh& m) {
        LoopBalance cycles(m.face_count());
        for (const auto& face : mesh_faces(m)) {
            Loop original{}, reflected{};
            original.fill(UINT32_MAX);
            reflected.fill(UINT32_MAX);
            for (unsigned i = 0; i < face.size; ++i) {
                original[i] = welded[face.vertices[i]];
                reflected[face.size - 1 - i] = mirror[face.vertices[i]];
            }
            cycles.add(canonical_loop(original, face.size), 1);
            cycles.add(canonical_loop(reflected, face.size), -1);
        }
        return cycles.unmatched();
    };
    report.asymmetric_faces = unmatched(mesh);
    report.original.asymmetric_faces = same_topology(ref, mesh) ? report.asymmetric_faces
                                                                : std::min(report.asymmetric_faces, unmatched(ref));
    return report;
}

} // namespace meshshade
