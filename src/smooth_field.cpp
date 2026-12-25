// SPDX-License-Identifier: GPL-3.0-or-later
#include "smooth_field.hpp"
#include "dense.hpp"
#include "parallel.hpp"
#include "weld.hpp"
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <mutex>
#include <numeric>
#include <queue>

namespace meshshade {
using glm::dvec3;
using glm::vec3;

namespace {
constexpr auto none = UINT32_MAX;

struct Links {
    std::vector<std::size_t> start;
    std::vector<std::uint32_t> to;
    std::vector<float> length;
};

// Shortest ways along the edges, from one or several starts.
class Flood {
public:
    explicit Flood(std::size_t n) : distance_(n), turn_(n) {}
    void begin() {
        ++now_;
        reached_.clear();
    }
    bool add(std::uint32_t i, float d) {
        if (turn_[i] == now_ && distance_[i] <= d) return false;
        if (turn_[i] != now_) reached_.push_back(i);
        turn_[i] = now_;
        distance_[i] = d;
        heap_.push({d, i});
        return true;
    }
    template<class Better>
    void run(const Links& links, float limit, Better&& better) {
        while (!heap_.empty()) {
            const auto [d, i] = heap_.top();
            heap_.pop();
            if (d > distance_[i]) continue;
            for (auto k = links.start[i]; k < links.start[i + 1]; ++k)
                if (const float next = d + links.length[k]; next < limit && add(links.to[k], next)) better(links.to[k], i);
        }
    }
    bool has(std::uint32_t i) const { return turn_[i] == now_; }
    float at(std::uint32_t i) const { return distance_[i]; }
    const std::vector<std::uint32_t>& reached() const { return reached_; }

private:
    std::vector<float> distance_;
    std::vector<std::uint32_t> turn_, reached_;
    std::uint32_t now_{};
    std::priority_queue<std::pair<float, std::uint32_t>, std::vector<std::pair<float, std::uint32_t>>, std::greater<>> heap_;
};

// Weights that repeat any linear displacement of the nodes around a vertex.
void moving_squares(vec3 at, std::span<const vec3> places, std::span<const float> distances, float reach, std::vector<double>& weights) {
    double m[4][5]{};
    weights.resize(places.size());
    std::vector<dvec3> offsets(places.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        const double q = std::min(1.f, distances[i] / reach), k = (1 - q) * (1 - q);
        weights[i] = k * k * (4 * q + 1);
        offsets[i] = dvec3(places[i] - at) / double(reach);
        const double p[4]{1, offsets[i].x, offsets[i].y, offsets[i].z};
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) m[r][c] += weights[i] * p[r] * p[c];
    }
    // A flat neighbourhood says nothing across the surface.
    for (int r = 1; r < 4; ++r) m[r][r] += 1e-3 * m[0][0];
    m[0][4] = 1;
    for (int k = 0; k < 4; ++k) for (int r = 0; r < 4; ++r) if (r != k) {
        const double f = m[r][k] / m[k][k];
        for (int c = k; c < 5; ++c) m[r][c] -= f * m[k][c];
    }
    const double a = m[0][4] / m[0][0];
    const dvec3 b(m[1][4] / m[1][1], m[2][4] / m[2][2], m[3][4] / m[3][3]);
    for (std::size_t i = 0; i < places.size(); ++i) weights[i] *= a + glm::dot(b, offsets[i]);
}
} // namespace

SmoothField::SmoothField(const Mesh& mesh, std::span<const float> freedom, const cymcp::Cancellation& cancellation, std::size_t node_limit)
    : mesh_(mesh), points_(coincident_vertices(mesh)), slot_(mesh.vertices.size(), none) {
    const auto n = mesh.vertices.size();
    const auto place = [&](std::uint32_t i) { return mesh.vertices[i].position; };
    // Split corners take the smallest freedom of their copies.
    std::vector<float> free(n, 1);
    for (std::size_t i = 0; i < n; ++i) free[points_[i]] = std::min(free[points_[i]], std::clamp(freedom[i], 0.f, 1.f));

    // The skin is the connected surface with the largest free area. Other parts follow it.
    std::vector<std::uint32_t> component(points_);
    const auto root = [&](std::uint32_t a) {
        while (component[a] != a) a = component[a] = component[component[a]];
        return a;
    };
    const auto corner = [&](std::size_t i) { return points_[mesh.indices[i]]; };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) for (int k = 1; k < 3; ++k) {
        const auto a = root(corner(i)), b = root(corner(i + k));
        component[std::max(a, b)] = std::min(a, b);
    }
    for (auto& c : component) c = root(c);
    std::vector<float> vertex_area(n);
    std::vector<double> part_area(n);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const std::array t{corner(i), corner(i + 1), corner(i + 2)};
        const float area = glm::length(glm::cross(place(t[1]) - place(t[0]), place(t[2]) - place(t[0]))) / 6 * 1e4f;
        for (const auto v : t) {
            vertex_area[v] += area;
            if (free[v] > 0) part_area[component[v]] += area;
        }
    }
    const auto skin = static_cast<std::uint32_t>(std::ranges::max_element(part_area) - part_area.begin());
    if (!(part_area[skin] > 0)) throw std::invalid_argument("The zone has no surface that can move");
    std::size_t count = 0;
    vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
    for (std::uint32_t i = 0; i < n; ++i) if (points_[i] == i && component[i] == skin && free[i] > 0) {
        ++count;
        low = glm::min(low, place(i));
        high = glm::max(high, place(i));
    }
    const bool dense = count <= 2 * node_limit;
    const auto spacing = static_cast<float>(std::sqrt(part_area[skin] / double(node_limit)) * .01);
    const float reach = dense ? 0 : 2.2f * spacing;

    // Edges of the skin around the free part.
    Links links;
    {
        struct Pair { std::uint32_t a, b; };
        std::vector<Pair> pairs;
        const vec3 margin = dense ? (high - low) * .02f : vec3(6 * spacing);
        const auto inside = [&](std::uint32_t v) {
            return glm::all(glm::greaterThanEqual(place(v), low - margin)) && glm::all(glm::lessThanEqual(place(v), high + margin));
        };
        for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
            const std::array t{corner(i), corner(i + 1), corner(i + 2)};
            if (component[t[0]] != skin || !(inside(t[0]) || inside(t[1]) || inside(t[2]))) continue;
            for (int k = 0; k < 3; ++k) if (t[k] != t[(k + 1) % 3]) pairs.push_back({t[k], t[(k + 1) % 3]});
        }
        links.start.resize(n + 1);
        for (const auto& p : pairs) ++links.start[p.a + 1], ++links.start[p.b + 1];
        std::partial_sum(links.start.begin(), links.start.end(), links.start.begin());
        links.to.resize(pairs.size() * 2);
        links.length.resize(links.to.size());
        auto next = links.start;
        for (const auto& p : pairs) {
            const float length = glm::length(place(p.a) - place(p.b));
            for (const auto [a, b] : {Pair{p.a, p.b}, Pair{p.b, p.a}}) links.to[next[a]] = b, links.length[next[a]++] = length;
        }
    }
    cancellation.check();

    // The free part and the fixed band that holds its edge.
    std::vector<std::uint32_t> region;
    {
        Flood flood(n);
        flood.begin();
        for (std::uint32_t i = 0; i < n; ++i) if (points_[i] == i && component[i] == skin && free[i] > 0) flood.add(i, 0);
        if (dense) {
            std::vector<std::uint32_t> ring = flood.reached();
            std::vector<unsigned char> seen(n);
            for (const auto i : ring) seen[i] = 1;
            region = ring;
            for (int step = 0; step < 3; ++step) {
                std::vector<std::uint32_t> outer;
                for (const auto i : ring) for (auto k = links.start[i]; k < links.start[i + 1]; ++k)
                    if (!std::exchange(seen[links.to[k]], 1)) outer.push_back(links.to[k]);
                region.insert(region.end(), outer.begin(), outer.end());
                ring = std::move(outer);
            }
        } else {
            flood.run(links, 5 * spacing, [](auto, auto) {});
            region = flood.reached();
        }
        std::ranges::sort(region);
    }

    std::vector<std::uint32_t> all; // Every node, fixed ones included.
    std::vector<std::uint32_t> owner(n, none);
    if (dense) {
        all = region;
        for (std::uint32_t k = 0; k < all.size(); ++k) owner[all[k]] = k;
    } else {
        // No vertex is further than the spacing from a node, and no two nodes are closer.
        Flood flood(n);
        std::vector<unsigned char> covered(n);
        for (const auto i : region) if (!covered[i]) {
            all.push_back(i);
            flood.begin();
            flood.add(i, 0);
            flood.run(links, spacing, [](auto, auto) {});
            for (const auto v : flood.reached()) covered[v] = 1;
        }
        Flood cells(n);
        cells.begin();
        for (std::uint32_t k = 0; k < all.size(); ++k) cells.add(all[k], 0), owner[all[k]] = k;
        cells.run(links, std::numeric_limits<float>::max(), [&](std::uint32_t v, std::uint32_t from) { owner[v] = owner[from]; });
        spacing_ = spacing;
    }
    cancellation.check();

    // A node is free when it touches no fixed vertex.
    std::vector<unsigned char> held(all.size());
    if (dense) for (std::size_t k = 0; k < all.size(); ++k) held[k] = !(free[all[k]] > 0);
    else {
        Flood flood(n);
        flood.begin();
        for (const auto i : region) if (!(free[i] > 0)) flood.add(i, 0);
        flood.run(links, reach, [](auto, auto) {});
        for (std::size_t k = 0; k < all.size(); ++k) held[k] = flood.has(all[k]);
    }
    auto& index = index_;
    index.assign(all.size(), none);
    for (std::uint32_t k = 0; k < all.size(); ++k) if (!held[k]) {
        index[k] = static_cast<std::uint32_t>(nodes_.size());
        nodes_.push_back(all[k]);
        freedom_.push_back(free[all[k]]);
    }
    if (nodes_.empty()) throw std::invalid_argument("The zone is too narrow, or its locks leave nothing to move");

    // Triangles between nodes, one where three cells meet, and their cotangent Laplacian.
    std::vector<std::array<std::uint32_t, 3>> triangles;
    area_.assign(all.size(), 0);
    for (const auto i : region) if (owner[i] != none) area_[owner[i]] += vertex_area[i];
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        std::array t{owner[corner(i)], owner[corner(i + 1)], owner[corner(i + 2)]};
        if (t[0] == none || t[1] == none || t[2] == none || t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        std::ranges::rotate(t, std::ranges::min_element(t));
        triangles.push_back(t);
    }
    std::ranges::sort(triangles);
    triangles.erase(std::unique(triangles.begin(), triangles.end()), triangles.end());
    std::vector<EnvelopeCholesky::Entry> links_between;
    for (const auto& t : triangles) for (int k = 0; k < 3; ++k) {
        const auto a = t[k], b = t[(k + 1) % 3];
        const dvec3 o = place(all[t[(k + 2) % 3]]), u = dvec3(place(all[a])) - o, v = dvec3(place(all[b])) - o;
        const double cotangent = std::clamp(glm::dot(u, v) / std::max(1e-18, glm::length(glm::cross(u, v))), .02, 5.);
        links_between.push_back({a, b, cotangent});
        links_between.push_back({b, a, cotangent});
    }
    std::ranges::sort(links_between, [](const auto& a, const auto& b) { return std::tie(a.row, a.column, a.value) < std::tie(b.row, b.column, b.value); });
    laplacian_.resize(all.size());
    for (std::size_t i = 0, end; i < links_between.size(); i = end) {
        const auto row = links_between[i].row;
        double total = 0;
        for (end = i; end < links_between.size() && links_between[end].row == row;) {
            const auto column = links_between[end].column;
            double value = 0;
            for (; end < links_between.size() && links_between[end].row == row && links_between[end].column == column; ++end) value += links_between[end].value;
            total += value;
            if (index[column] != none) laplacian_[row].push_back({index[column], static_cast<float>(-value)});
        }
        if (index[row] != none) laplacian_[row].push_back({index[row], static_cast<float>(total)});
    }

    // Share of each node in the free vertices.
    std::vector<std::uint32_t> moving;
    for (const auto i : region) if (free[i] > 0) slot_[i] = static_cast<std::uint32_t>(moving.size()), moving.push_back(i);
    start_.assign(moving.size() + 1, 0);
    if (dense) {
        shares_.resize(moving.size());
        for (std::size_t i = 0; i < moving.size(); ++i) shares_[i] = {index[owner[moving[i]]], 1}, start_[i + 1] = i + 1;
    } else {
        struct Near { std::uint32_t slot, node; float distance; };
        std::vector<Near> near;
        std::mutex merge;
        parallel_blocks(all.size(), 64, [&](std::size_t begin, std::size_t end) {
            Flood flood(n);
            std::vector<Near> found;
            for (auto k = begin; k < end; ++k) {
                if (!(k % 256)) cancellation.check();
                flood.begin();
                flood.add(all[k], 0);
                flood.run(links, reach, [](auto, auto) {});
                for (const auto v : flood.reached()) if (slot_[v] != none) found.push_back({slot_[v], static_cast<std::uint32_t>(k), flood.at(v)});
            }
            std::lock_guard lock(merge);
            near.insert(near.end(), found.begin(), found.end());
        });
        std::vector<std::size_t> offset(moving.size() + 1);
        for (const auto& v : near) ++offset[v.slot + 1];
        std::partial_sum(offset.begin(), offset.end(), offset.begin());
        std::vector<Near> ordered(near.size());
        {
            auto next = offset;
            for (const auto& v : near) ordered[next[v.slot]++] = v;
            near = {};
        }
        std::vector<Share> wide(ordered.size());
        std::vector<std::size_t> used(moving.size());
        parallel_blocks(moving.size(), 4096, [&](std::size_t begin, std::size_t end) {
            std::vector<vec3> places;
            std::vector<float> distances;
            std::vector<double> weights;
            for (auto i = begin; i < end; ++i) {
                const std::span list(ordered.data() + offset[i], offset[i + 1] - offset[i]);
                std::ranges::sort(list, {}, &Near::node); // Threads end in any order.
                places.clear();
                distances.clear();
                for (const auto& v : list) places.push_back(place(all[v.node])), distances.push_back(v.distance);
                moving_squares(place(moving[i]), places, distances, reach, weights);
                for (std::size_t k = 0; k < list.size(); ++k)
                    if (index[list[k].node] != none) wide[offset[i] + used[i]++] = {index[list[k].node], static_cast<float>(weights[k])};
            }
        });
        for (std::size_t i = 0; i < moving.size(); ++i) {
            shares_.insert(shares_.end(), wide.begin() + std::ptrdiff_t(offset[i]), wide.begin() + std::ptrdiff_t(offset[i] + used[i]));
            start_[i + 1] = shares_.size();
        }
    }
    follow(mesh, free, component, skin);
}

// Eyeballs, teeth and buttons keep their shape. Lashes and cloth take the displacement of the nearest skin.
void SmoothField::follow(const Mesh& mesh, std::span<const float> free, const std::vector<std::uint32_t>& component, std::uint32_t skin) {
    const auto n = mesh.vertices.size();
    struct Part { double amount{}; std::uint32_t size{}, id = none; bool held{}, open{}; };
    std::vector<Part> parts(n);
    for (std::size_t i = 0; i < n; ++i) if (points_[i] == i && component[i] != skin) {
        auto& part = parts[component[i]];
        part.held |= !(free[i] > 0);
        part.amount += free[i];
        ++part.size;
    }
    struct Edge { std::uint32_t a, b; auto operator<=>(const Edge&) const = default; };
    std::vector<Edge> edges;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const auto a = points_[mesh.indices[i]], b = points_[mesh.indices[i % 3 == 2 ? i - 2 : i + 1]];
        if (component[a] == skin || !(parts[component[a]].amount > 0)) continue;
        edges.push_back({std::min(a, b), std::max(a, b)});
    }
    std::ranges::sort(edges);
    for (std::size_t i = 0, end; i < edges.size(); i = end) {
        for (end = i + 1; end < edges.size() && edges[end] == edges[i];) ++end;
        if (end - i != 2) parts[component[edges[i].a]].open = true;
    }
    for (std::uint32_t i = 0; i < n; ++i) if (component[i] != skin && points_[i] == i) {
        auto& part = parts[component[i]];
        // A closed part stays when one of its points is held. An open one is held point by point.
        if (!part.size || (part.held && !part.open) || !(free[i] > 0)) continue;
        if (part.id == none) {
            part.id = static_cast<std::uint32_t>(rigid_.size());
            rigid_.push_back(!part.open);
        }
        followers_.push_back({i, part.id, {}, {}, part.open ? free[i] : static_cast<float>(part.amount / part.size)});
    }
    if (followers_.empty()) return;
    auto surface = std::make_shared<Mesh>();
    surface->vertices = mesh.vertices;
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) if (component[points_[mesh.indices[i]]] == skin)
        surface->indices.insert(surface->indices.end(), mesh.indices.begin() + std::ptrdiff_t(i), mesh.indices.begin() + std::ptrdiff_t(i + 3));
    const MeshSurface tree(surface);
    parallel_blocks(followers_.size(), 512, [&](std::size_t begin, std::size_t end) {
        for (auto k = begin; k < end; ++k) {
            auto& f = followers_[k];
            if (const auto hit = tree.nearest(mesh.vertices[f.vertex].position, std::numeric_limits<float>::max())) {
                const auto* t = surface->indices.data() + 3 * std::size_t(hit->triangle);
                f.skin = {t[0], t[1], t[2]};
                f.weights = hit->weights;
            } else f.amount = 0;
        }
    });
}

void SmoothField::prepare(double stiffness, double stretch, double hold) {
    // The reference setting was found on a head with one vertex every 3 square millimetres.
    constexpr double usual_area = .03;
    std::vector<EnvelopeCholesky::Entry> entries;
    const auto add = [&](std::uint32_t a, std::uint32_t b, double value) { entries.push_back({std::max(a, b), std::min(a, b), value}); };
    for (std::size_t r = 0; r < laplacian_.size(); ++r) {
        const auto& row = laplacian_[r];
        const double bend = stiffness / (usual_area * std::max(1e-6, area_[r]));
        for (std::size_t i = 0; i < row.size(); ++i) for (std::size_t j = 0; j <= i; ++j)
            add(row[i].node, row[j].node, bend * double(row[i].weight) * double(row[j].weight));
    }
    std::vector<double> area(nodes_.size());
    for (std::size_t r = 0; r < laplacian_.size(); ++r) if (const auto node = index_[r]; node != none) {
        for (const auto& s : laplacian_[r]) if (s.node <= node) add(node, s.node, stretch * double(s.weight));
        area[node] = area_[r];
    }
    for (std::uint32_t i = 0; i < nodes_.size(); ++i) {
        const double f = std::max(1e-3, freedom_[i]);
        add(i, i, hold * std::max(1e-6, area[i]) / usual_area + .25 * area[i] * (1 - f) / f);
    }
    factor_ = EnvelopeCholesky(nodes_.size(), std::move(entries));
}

SmoothField::Shares SmoothField::shares(std::uint32_t triangle, glm::dvec3 weights) const {
    Shares result;
    for (int k = 0; k < 3; ++k) for (const auto& s : row(mesh_.indices[3 * std::size_t(triangle) + k]))
        result.push_back({s.node, static_cast<float>(s.weight * weights[k])});
    std::ranges::sort(result, {}, &Share::node);
    std::size_t kept = 0;
    for (const auto& s : result) {
        if (kept && result[kept - 1].node == s.node) result[kept - 1].weight += s.weight;
        else result[kept++] = s;
    }
    result.resize(kept);
    return result;
}

std::vector<dvec3> SmoothField::pull(std::span<const Shares> places, std::span<const Pull> pulls, std::span<const dvec3> now,
                                     const cymcp::Cancellation& cancellation) const {
    const auto n = size(), m = pulls.size();
    // The large matrix never changes. Each call only solves a system of the size of the pulls.
    std::vector<double> response(places.size() * n);
    parallel_blocks(places.size(), 4, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            cancellation.check();
            const std::span line(response.data() + i * n, n);
            for (const auto& s : places[i]) line[s.node] += s.weight;
            solve(line);
        }
    });
    std::vector<double> matrix(m * m), right(m);
    parallel_blocks(m, 16, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            const auto& a = pulls[i];
            dvec3 present(0);
            for (const auto& s : places[a.place]) present += double(s.weight) * now[s.node];
            right[i] = a.weight * (a.missing + glm::dot(a.gradient, present));
            for (std::size_t j = 0; j <= i; ++j) {
                const auto& b = pulls[j];
                const double g = glm::dot(a.gradient, b.gradient) * a.weight * b.weight;
                double sum = 0;
                if (g != 0) for (const auto& s : places[a.place]) sum += s.weight * response[b.place * n + s.node];
                matrix[i * m + j] = g * sum + (i == j);
            }
        }
    });
    if (!cholesky(matrix, m)) throw std::invalid_argument("The constraints contradict each other");
    cholesky_solve(matrix, m, right);
    std::vector<dvec3> nodes(n);
    for (std::size_t i = 0; i < m; ++i) {
        const auto force = pulls[i].gradient * (pulls[i].weight * right[i]);
        const auto* line = response.data() + pulls[i].place * n;
        for (std::size_t k = 0; k < n; ++k) nodes[k] += force * line[k];
    }
    return nodes;
}

std::vector<vec3> SmoothField::spread(std::span<const dvec3> nodes) const {
    std::vector<vec3> moves(points_.size());
    parallel_blocks(points_.size(), 16384, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            dvec3 sum(0);
            for (const auto& s : row(static_cast<std::uint32_t>(i))) sum += double(s.weight) * nodes[s.node];
            moves[i] = vec3(sum);
        }
    });
    std::vector<dvec3> total(rigid_.size());
    std::vector<std::size_t> count(rigid_.size());
    const auto beside = [&](const Follower& f) {
        return f.amount * (f.weights.x * moves[f.skin[0]] + f.weights.y * moves[f.skin[1]] + f.weights.z * moves[f.skin[2]]);
    };
    for (const auto& f : followers_) if (rigid_[f.part]) total[f.part] += dvec3(beside(f)), ++count[f.part];
    std::vector<vec3> found(followers_.size());
    for (std::size_t k = 0; k < followers_.size(); ++k) {
        const auto& f = followers_[k];
        found[k] = rigid_[f.part] ? vec3(total[f.part] / double(count[f.part])) : beside(f);
    }
    for (std::size_t k = 0; k < followers_.size(); ++k) moves[followers_[k].vertex] = found[k];
    if (!followers_.empty()) for (std::size_t i = 0; i < points_.size(); ++i) moves[i] = moves[points_[i]];
    return moves;
}
} // namespace meshshade
