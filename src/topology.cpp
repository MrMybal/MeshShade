// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/geometry.hpp"
#include "walk_integrity.hpp"
#include "organic.hpp"
#include "parallel.hpp"
#include "weld.hpp"
#include "meshshade/deformation.hpp"
#include "meshshade/raster.hpp"
#include <stb_image_write.h>
#include <fstream>
#include <future>
#include <tuple>
#include <cymcp/core.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/noise.hpp>
#include <glm/mat3x3.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace meshshade {
namespace {
using I = std::uint32_t;
using cymcp::Json;
using P = glm::dvec3;
using T = std::array<P, 3>;
constexpr I invalid = UINT32_MAX;

struct Groups {
    std::vector<I> parent;
    explicit Groups(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0u); }
    I root(I a) {
        while (parent[a] != a) a = parent[a] = parent[parent[a]];
        return a;
    }
    void join(I a, I b) {
        a = root(a);
        b = root(b);
        parent[std::max(a,b)] = std::min(a,b);
    }
};

Groups weld_positions(const Mesh& mesh, double tolerance) {
    Groups groups(mesh.vertices.size());
    if (!tolerance) groups.parent = coincident_vertices(mesh);
    else {
        using Cell = std::array<std::int64_t,3>;
        struct Hash {
            std::size_t operator()(const Cell& c) const {
                return c[0] * 73856093ull ^ c[1] * 19349663ull ^ c[2] * 83492791ull;
            }
        };
        std::unordered_map<Cell, std::vector<I>, Hash> grid;
        for (I i = 0; i < mesh.vertices.size(); ++i) {
            const P p(mesh.vertices[i].position);
            const auto cell = glm::floor(p / tolerance);
            if (glm::any(glm::greaterThan(glm::abs(cell), P(9e18))))
                throw cymcp::Error("Tolerance", "Increase the position tolerance");
            const Cell c{std::int64_t(cell.x), std::int64_t(cell.y), std::int64_t(cell.z)};
            for (int x=-1; x<=1; ++x) for (int y=-1; y<=1; ++y) for (int z=-1; z<=1; ++z) {
                const auto it = grid.find({c[0]+x, c[1]+y, c[2]+z});
                if (it != grid.end()) for (I j : it->second)
                    if (glm::distance(p, P(mesh.vertices[j].position)) <= tolerance) groups.join(i,j);
            }
            grid[c].push_back(i);
        }
    }
    for (auto& i : groups.parent) i = groups.root(i);
    return groups;
}

struct Edge { I lo, hi, corner; };
I next(I corner) { return corner % 3 == 2 ? corner - 2 : corner + 1; }
struct Piece {
    I triangles{}, issues{};
    double area{}, uv_area{}, max_stretch{};
    std::set<I> contacts;
};

// Separating axes for two triangles. In UV space a shared edge has no area.
bool intersect(const T& a, const T& b, bool uv) {
    if (uv) {
        // Test in a frame anchored on the edge. A world-space dot product
        // amplifies rounding and misclassifies adjacent UVs as overlapping.
        // Coordinates are stored in single precision, so edges that touch may cross by a few units in the last place.
        double reach=1;
        for (const auto* t:{&a,&b}) for (const auto& p:*t) reach=std::max({reach,std::abs(p.x),std::abs(p.y)});
        const double rounding=5e-7*reach;
        const auto outside = [&](const T& first, const T& second) {
            for (int i=0; i<3; ++i) {
                const auto edge=first[(i+1)%3]-first[i];
                const auto side=[&](P v) {
                    const auto delta=v-first[i];
                    return edge.x*delta.y-edge.y*delta.x;
                };
                const auto orientation=side(first[(i+2)%3]);
                const auto slack=rounding*std::hypot(edge.x,edge.y);
                if (!orientation || std::ranges::all_of(second,[&](P v){return (orientation>0?side(v):-side(v))<=slack;}))
                    return true;
            }
            return false;
        };
        return !outside(a,b) && !outside(b,a);
    }
    const auto separated = [&](P axis) {
        if (glm::dot(axis,axis) == 0) return false;
        const auto interval = [&](const T& t) {
            auto [lo, hi] = std::minmax({glm::dot(axis,t[0]),glm::dot(axis,t[1]),glm::dot(axis,t[2])});
            return std::pair{lo,hi};
        };
        const auto x = interval(a), y = interval(b);
        return x.second < y.first || y.second < x.first;
    };
    const P na = glm::cross(a[1]-a[0], a[2]-a[0]), nb = glm::cross(b[1]-b[0], b[2]-b[0]);
    if (na == P(0) || nb == P(0)) return false;
    if (separated(na) || separated(nb)) return false;
    for (int i=0; i<3; ++i) {
        const auto ea = a[(i+1)%3]-a[i], eb = b[(i+1)%3]-b[i];
        if (separated(glm::cross(na,ea)) || separated(glm::cross(nb,eb))) return false;
        for (int j=0; j<3; ++j)
            if (separated(glm::cross(ea,b[(j+1)%3]-b[j]))) return false;
    }
    return true;
}

// Middle of the segment shared by two crossing triangles, or the middle of both when they only graze.
P crossing_point(const T& a, const T& b) {
    P sum(0);
    int count=0;
    const auto pierce=[&](const T& s, const T& t) {
        const auto n=glm::cross(t[1]-t[0],t[2]-t[0]);
        for (int i=0;i<3;++i) {
            const auto p=s[i], q=s[(i+1)%3];
            const auto u=glm::dot(p-t[0],n), v=glm::dot(q-t[0],n);
            if (u*v>0 || u==v) continue;
            const auto x=p+(q-p)*(u/(u-v));
            bool inside=true;
            for (int k=0;k<3;++k) inside=inside && glm::dot(glm::cross(t[(k+1)%3]-t[k],x-t[k]),n)>=0;
            if (inside) { sum+=x; ++count; }
        }
    };
    pierce(a,b);
    pierce(b,a);
    return count?sum/double(count):(a[0]+a[1]+a[2]+b[0]+b[1]+b[2])/6.;
}

struct AnyPair { bool operator()(I,I) const { return true; } };
// Visit the pairs accepted by test, in ascending order. Only the pure test runs on several threads.
template<class Triangle, class Test, class Pair>
void candidate_pairs(I count, Triangle triangle, Test test, Pair visit, const cymcp::Cancellation& cancellation) {
    struct Box { glm::vec3 lo, hi; };
    struct Node { Box box; I start, end, left{}, right{}; };
    std::vector<Node> tree;
    std::vector<Box> boxes;
    std::vector<I> ids(count);
    std::iota(ids.begin(),ids.end(),0u);
    for (I i : ids) {
        const auto p = triangle(i);
        boxes.push_back({glm::min(p[0],glm::min(p[1],p[2])),glm::max(p[0],glm::max(p[1],p[2]))});
    }
    const auto build = [&](auto& recurse, I start, I end) -> I {
        const I id = I(tree.size());
        Box box = boxes[ids[start]];
        for (I i=start+1; i<end; ++i) {
            box.lo = glm::min(box.lo, boxes[ids[i]].lo);
            box.hi = glm::max(box.hi, boxes[ids[i]].hi);
        }
        tree.push_back({box,start,end});
        if (end-start > 8) {
            const auto d = box.hi-box.lo;
            int k = d.x > d.y ? 0 : 1;
            if (d.z > d[k]) k = 2;
            const auto mid = (start+end)/2;
            std::nth_element(ids.begin()+start,ids.begin()+mid,ids.begin()+end,[&](I a,I b) {
                return boxes[a].lo[k]+boxes[a].hi[k] < boxes[b].lo[k]+boxes[b].hi[k];
            });
            tree[id].left = recurse(recurse,start,mid);
            tree[id].right = recurse(recurse,mid,end);
        }
        return id;
    };
    build(build,0,count);
    const auto scan = [&](I a, auto&& accept) {
        const auto apart = [&](const Box& b) {
            return glm::any(glm::lessThan(boxes[a].hi,b.lo)) || glm::any(glm::lessThan(b.hi,boxes[a].lo));
        };
        const auto query = [&](auto& recurse,I i) -> void {
            const auto& node = tree[i];
            if (apart(node.box)) return;
            if (node.left) {
                recurse(recurse,node.left);
                recurse(recurse,node.right);
            } else for (I j=node.start; j<node.end; ++j)
                if (a < ids[j] && !apart(boxes[ids[j]]) && test(a,ids[j])) accept(a,ids[j]);
        };
        query(query,0);
    };
    if constexpr (std::is_same_v<Test,AnyPair>) {
        for (I a=0; a<count; ++a) {
            if (!(a%2048)) cancellation.check();
            scan(a,visit);
        }
    } else {
        // Work through windows sized by their yield, stacked triangles would otherwise fill the memory with pairs.
        std::size_t window=1024;
        for (std::size_t start=0; start<count;) {
            const auto end=std::min<std::size_t>(count,start+window);
            constexpr std::size_t step=64;
            std::vector<std::vector<std::array<I,2>>> found((end-start+step-1)/step);
            // Dense areas are uneven, so threads pick small blocks instead of equal shares.
            std::atomic_size_t cursor{};
            parallel_blocks(found.size(),2,[&](std::size_t,std::size_t) {
                for (std::size_t block; (block=cursor++)<found.size();) {
                    cancellation.check();
                    for (auto a=start+block*step; a<std::min(end,start+(block+1)*step); ++a)
                        scan(I(a),[&](I x,I y) { found[block].push_back({x,y}); });
                }
            });
            std::size_t total=0;
            for (const auto& pairs : found) {
                total+=pairs.size();
                for (auto [a,b] : pairs) visit(a,b);
            }
            start=end;
            if (total<500000) window=std::min<std::size_t>(window*4,1u<<20);
            else window=std::max<std::size_t>(64,window/4);
        }
    }
}

template<class Triangle, class Pair>
void candidate_pairs(I count, Triangle triangle, Pair visit, const cymcp::Cancellation& cancellation) {
    candidate_pairs(count,triangle,AnyPair{},visit,cancellation);
}

Json audit(const Mesh& mesh, const std::vector<I>& alias, const Json& options, bool detailed,
           const cymcp::Cancellation& cancellation) {
    const I count = I(mesh.indices.size()/3);
    const I limit = options.value("limit", 128u);
    const bool uv = mesh.uv_present || std::ranges::any_of(mesh.vertices,[](const auto& v){return v.uv != glm::vec2{};});
    const auto id = [&](I corner) { return alias[mesh.indices[corner]]; };
    const auto coord = [&](I corner) { return glm::dvec2(mesh.vertices[mesh.indices[corner]].uv); };
    const auto geometry = [&](I t) {
        T p;
        for (I k=0; k<3; ++k) p[k] = mesh.vertices[id(3*t+k)].position;
        return p;
    };
    const auto texcoords = [&](I t) {
        return T{P(coord(3*t),0),P(coord(3*t+1),0),P(coord(3*t+2),0)};
    };
    std::vector<I> face_id;
    for (I face=0; face<mesh.face_count(); ++face) {
        face_id.push_back(face);
        if (mesh.face_width(face) == 6) face_id.push_back(face);
    }
    Groups pieces(count), islands(count), fans(mesh.indices.size());
    std::vector<Edge> edges;
    edges.reserve(mesh.indices.size());
    Json samples = Json::object();
    const auto record = [&](const char* issue, I corner, I other=invalid) {
        auto& list = samples[issue];
        if (list.size() >= limit) return;
        const auto t=corner/3;
        Json item{{"triangle",t},{"face",face_id[t]},{"slot",mesh.slot(face_id[t])},
                  {"vertices",{mesh.indices[corner],mesh.indices[next(corner)]}}};
        const auto a=P(mesh.vertices[mesh.indices[corner]].position), b=P(mesh.vertices[mesh.indices[next(corner)]].position);
        const std::string_view kind(issue);
        auto at=kind=="disconnected_fan"?a:(a+b)*.5;
        if (kind=="self_intersection" || kind=="uv_overlap" || kind.starts_with("zero") || kind.ends_with("_triangle")) {
            const auto p=geometry(t);
            at=(p[0]+p[1]+p[2])/3.;
            if (kind=="self_intersection") at=crossing_point(p,geometry(other/3));
        }
        item["position"]={at.x,at.y,at.z};
        if (other != invalid) {
            item["other_triangle"] = other/3;
            item["other_face"] = face_id[other/3];
        }
        list.push_back(std::move(item));
    };
    for (I i=0; i<mesh.indices.size(); ++i) {
        const auto a=id(i), b=id(next(i));
        edges.push_back({std::min(a,b),std::max(a,b),i});
    }
    std::sort(edges.begin(),edges.end(),[](auto a,auto b) {
        return std::tie(a.lo,a.hi,a.corner) < std::tie(b.lo,b.hi,b.corner);
    });
    cancellation.check();
    I boundary=0, multiple=0, winding=0, unique=0, singular=0, vertices=0, collapsed=0, flat_uv=0;
    for (std::size_t i=0, end; i<edges.size(); i=end) {
        const auto [lo,hi,a]=edges[i];
        ++unique;
        end=i+1;
        while (end<edges.size() && edges[end].lo==lo && edges[end].hi==hi) ++end;
        if (end==i+1) { ++boundary; record("boundary",a); }
        if (end>i+2) { ++multiple; record("non_manifold",a,edges[i+1].corner); }
        for (auto k=i+1; k<end; ++k) {
            const auto b=edges[k].corner;
            const bool same=id(a)==id(b);
            if (same && end==i+2) { ++winding; record("winding",a,b); }
            pieces.join(a/3,b/3);
            const I b0=same?b:next(b), b1=same?next(b):b;
            fans.join(a,b0);
            fans.join(next(a),b1);
            if (uv && coord(a)==coord(b0) && coord(next(a))==coord(b1)) islands.join(a/3,b/3);
        }
    }
    // Triangles lying on another one: a copy of the same side, or the back of a sheet without thickness.
    // The same place cut along the other diagonal shares an edge and folds back over it.
    I copies=0, backs=0, folds=0;
    if (detailed) {
        struct Seat { std::array<I,3> key; I triangle; bool odd; };
        std::vector<Seat> seats;
        seats.reserve(count);
        for (I t=0; t<count; ++t) {
            std::array<I,3> k{id(3*t),id(3*t+1),id(3*t+2)};
            bool odd=false;
            const auto order=[&](int a,int b) { if (k[a]>k[b]) { std::swap(k[a],k[b]); odd=!odd; } };
            order(0,1); order(1,2); order(0,1);
            if (k[0]!=k[1] && k[1]!=k[2]) seats.push_back({k,t,odd});
        }
        std::sort(seats.begin(),seats.end(),[](const Seat& a,const Seat& b) {
            return std::tie(a.key,a.triangle)<std::tie(b.key,b.triangle);
        });
        cancellation.check();
        std::vector<bool> stacked(count);
        for (std::size_t i=0,end; i<seats.size(); i=end) {
            end=i+1;
            std::array<I,2> seen{invalid,invalid};
            seen[seats[i].odd]=seats[i].triangle;
            for (; end<seats.size() && seats[end].key==seats[i].key; ++end) {
                const auto& s=seats[end];
                stacked[s.triangle]=stacked[seats[i].triangle]=true;
                auto& same=seen[s.odd];
                if (same!=invalid) { ++copies; record("duplicate_triangle",3*s.triangle,3*same); }
                else { ++backs; record("opposite_triangle",3*s.triangle,3*seen[!s.odd]); same=s.triangle; }
            }
        }
        for (std::size_t i=0,end; i<edges.size(); i=end) {
            end=i+1;
            while (end<edges.size() && edges[end].lo==edges[i].lo && edges[end].hi==edges[i].hi) ++end;
            if (end-i<2 || end-i>16) continue;
            const P a=mesh.vertices[edges[i].lo].position, b=mesh.vertices[edges[i].hi].position;
            for (auto j=i; j<end; ++j) for (auto k=j+1; k<end; ++k) {
                const auto t=edges[j].corner/3, u=edges[k].corner/3;
                if (stacked[t] && stacked[u]) continue;
                const P p=P(mesh.vertices[id(next(next(edges[j].corner)))].position)-a;
                const P q=P(mesh.vertices[id(next(next(edges[k].corner)))].position)-a;
                const auto m=glm::cross(b-a,p), n=glm::cross(b-a,q);
                const auto area=glm::length(m)*glm::length(n);
                // Same side of the edge within a thousandth of a radian.
                if (area>0 && glm::dot(m,n)>0 && glm::length(glm::cross(m,n))<1e-3*area) {
                    ++folds;
                    record("folded_triangle",edges[j].corner,edges[k].corner);
                }
            }
        }
    }
    edges.clear();
    edges.shrink_to_fit();
    std::vector<I> first(alias.size(),invalid);
    for (I c=0; c<mesh.indices.size(); ++c) {
        auto& prev=first[id(c)];
        if (prev==invalid) { ++vertices; prev=c; }
        else if (prev!=invalid-1 && fans.root(prev)!=fans.root(c)) {
            ++singular;
            record("disconnected_fan",prev,c);
            prev=invalid-1;
        }
    }
    std::map<I,Piece> parts, charts;
    double volume=0;
    for (I t=0; t<count; ++t) {
        const auto p=geometry(t);
        const auto cross=glm::cross(p[1]-p[0],p[2]-p[0]);
        const auto area=glm::length(cross)*.5;
        volume+=glm::dot(p[0],cross)/6;
        if (!area) { ++collapsed; record("zero_area",3*t); }
        auto& part=parts[pieces.root(t)];
        ++part.triangles;
        part.area+=area;
        if (uv) {
            const auto q=texcoords(t);
            const double scale=glm::length(glm::cross(q[1]-q[0],q[2]-q[0]))*.5;
            if (!scale) { ++flat_uv; record("zero_uv",3*t); }
            if (!detailed) continue;
            auto& chart=charts[islands.root(t)];
            ++chart.triangles;
            chart.area+=area;
            chart.uv_area+=scale;
            if (!scale || !area) { ++chart.issues; continue; }
            // Condition number of the differential from UV to local metres.
            const auto u=(p[1]-p[0])*(q[2].y-q[0].y)-(p[2]-p[0])*(q[1].y-q[0].y);
            const auto v=(p[2]-p[0])*(q[1].x-q[0].x)-(p[1]-p[0])*(q[2].x-q[0].x);
            const double ratio=(glm::dot(u,u)+glm::dot(v,v))/(8*area*scale);
            chart.max_stretch=std::max(chart.max_stretch,ratio+std::sqrt(std::max(0.,ratio*ratio-1)));
        }
    }
    const auto euler=std::int64_t(vertices)-unique+count;
    Json out{{"vertices",vertices},{"edges",unique},{"triangles",count},{"components",parts.size()},
             {"boundary_edges",boundary},{"non_manifold_edges",multiple},{"singular_vertices",singular},
             {"winding_conflicts",winding},{"degenerate_triangles",collapsed},{"euler",euler},
             {"uv_present",uv},{"zero_uv_triangles",uv?Json(flat_uv):Json(nullptr)},
             {"self_intersections",nullptr},{"signed_volume_m3",nullptr}};
    const bool closed=!boundary && !multiple && !singular && !collapsed && !winding;
    out["closed_oriented_manifold"]=closed;
    if (detailed) {
        out["duplicate_triangles"]=copies;
        out["opposite_triangles"]=backs;
        out["folded_triangles"]=folds;
        const auto test=options.value("intersections",false);
        if (test) {
            std::size_t crossings=0;
            candidate_pairs(count,geometry,[&](I a,I b) {
                for (I j=0;j<3;++j) for (I k=0;k<3;++k)
                    if (id(3*a+j)==id(3*b+k)) return false;
                return intersect(geometry(a),geometry(b),false);
            },[&](I a,I b) {
                auto u=pieces.root(a), v=pieces.root(b);
                if (u==v) { ++crossings; record("self_intersection",3*a,3*b); }
                else {
                    parts[u].contacts.insert(v);
                    parts[v].contacts.insert(u);
                }
            },cancellation);
            out["self_intersections"]=crossings;
            if (closed && !crossings && parts.size()==1) out["signed_volume_m3"]=volume;
        }
        auto& components=out["component_details"]=Json::array();
        for (const auto& [t,p] : parts) {
            if (components.size() >= limit) break;
            Json item{{"triangle",t},{"face",face_id[t]},{"triangles",p.triangles},{"area_m2",p.area}};
            if (test) item["contacts"]=p.contacts;
            components.push_back(std::move(item));
        }
        if (uv) {
            out["uv_islands"]=charts.size();
            out["uv_overlap_pairs"]=nullptr;
            if (options.value("uv_overlaps",false)) {
                std::size_t overlaps=0;
                candidate_pairs(count,texcoords,[&](I a,I b) {
                    return intersect(texcoords(a),texcoords(b),true);
                },[&](I a,I b) {
                    ++overlaps;
                    record("uv_overlap",3*a,3*b);
                    ++charts[islands.root(a)].issues;
                    ++charts[islands.root(b)].issues;
                },cancellation);
                out["uv_overlap_pairs"]=overlaps;
            }
            auto& details=out["island_details"]=Json::array();
            const auto pixels=options.value("resolution",1024);
            out["resolution"]=pixels;
            for (const auto& [t,p] : charts) {
                if (details.size() >= limit) break;
                details.push_back({{"triangle",t},{"face",face_id[t]},{"triangles",p.triangles},
                    {"uv_area",p.uv_area},{"area_m2",p.area},{"max_stretch",p.max_stretch},
                    {"issues",p.issues},{"px_per_m",p.area?pixels*std::sqrt(p.uv_area/p.area):0}});
            }
        }
    }
    if (detailed) {
        // A null counter used to pass for a clean result. Name what ran and what did not.
        auto checks=Json{{"passed",Json::array()},{"failed",Json::array()},{"not_run",Json::array()},{"no_data",Json::array()}};
        const auto judge=[&](const char* name, const Json& count) {
            checks[count==0?"passed":"failed"].push_back(name);
        };
        judge("openings",boundary);
        judge("non_manifold_edges",multiple);
        judge("singular_vertices",singular);
        judge("winding",winding);
        judge("degenerate_triangles",collapsed);
        judge("duplicate_triangles",copies);
        judge("folded_triangles",folds);
        if (options.value("intersections",false)) judge("self_intersections",out.at("self_intersections"));
        else checks["not_run"].push_back("self_intersections");
        if (!uv) for (const auto* name:{"zero_uv_triangles","uv_overlaps"}) checks["no_data"].push_back(name);
        else {
            judge("zero_uv_triangles",flat_uv);
            if (options.value("uv_overlaps",false)) judge("uv_overlaps",out.at("uv_overlap_pairs"));
            else checks["not_run"].push_back("uv_overlaps");
        }
        out["checks"]=std::move(checks);
    }
    out["samples"]=std::move(samples);
    return out;
}
} // namespace

cymcp::Json analyze_topology(const Mesh& mesh, const cymcp::Json& options, const cymcp::Cancellation& cancellation) {
    if (mesh.indices.empty()) throw cymcp::Error("InvalidMesh","No triangles to analyze");
    const auto tolerance=options.value("tolerance",0.);
    if (tolerance<0 || (tolerance>0 && tolerance<1e-12))
        throw cymcp::Error("Tolerance","Use zero for exact welding or a tolerance of at least 1e-12 m");
    Json raw;
    if (options.value("raw",true)) raw=audit(mesh,Groups(mesh.vertices.size()).parent,options,false,cancellation);
    auto welded=audit(mesh,weld_positions(mesh,tolerance).parent,options,true,cancellation);
    return {{"units","metre"},{"tolerance",tolerance},{"space","object_local"},
            {"raw",std::move(raw)},{"welded",std::move(welded)}};
}

std::vector<std::uint32_t> orientation_plan(const Mesh& mesh, const cymcp::Cancellation& cancellation) {
    // Constrain the parity of neighbouring polygon reversals. Work across
    // exact splits only, including UV and normal seams. Ignore quad diagonals.
    const auto alias=weld_positions(mesh,0);
    const auto faces=mesh_faces(mesh);
    struct Side { I a,b,face,side; bool forward; };
    std::vector<Side> sides;
    sides.reserve(mesh.indices.size());
    for (I f=0;f<faces.size();++f) {
        const auto& face=faces[f];
        for (I j=0;j<face.size;++j) {
            const auto a=alias.parent[face.vertices[j]], b=alias.parent[face.vertices[(j+1)%face.size]];
            if (a==b) throw cymcp::Error("Orientation","Resolve collapsed edges before reorientation");
            sides.push_back({std::min(a,b),std::max(a,b),f,j,a<b});
        }
    }
    std::sort(sides.begin(),sides.end(),[](auto a,auto b){return std::tie(a.a,a.b)<std::tie(b.a,b.b);});
    cancellation.check();
    std::vector<std::array<I,4>> links(faces.size(),{invalid,invalid,invalid,invalid});
    for (std::size_t i=0,end; i<sides.size(); i=end) {
        const auto& a=sides[i];
        end=i+1;
        while (end<sides.size() && sides[end].a==a.a && sides[end].b==a.b) ++end;
        if (end-i==1) continue;
        if (end-i>2) throw cymcp::Error("Orientation","Resolve non-manifold edges before reorientation");
        const auto& b=sides[i+1];
        const I flip=a.forward==b.forward;
        links[a.face][a.side]=2*b.face+flip;
        links[b.face][b.side]=2*a.face+flip;
    }
    std::vector<int> parity(faces.size(),-1);
    std::vector<I> queue, plan;
    for (I seed=0;seed<faces.size();++seed) {
        if (parity[seed]>=0) continue;
        queue.assign(1,seed);
        parity[seed]=0;
        std::size_t reversed=0;
        for (std::size_t i=0;i<queue.size();++i) {
            const I f=queue[i];
            for (const auto link:links[f]) if (link!=invalid) {
                const auto next_face=link/2;
                const auto value=parity[f]^int(link&1u);
                if (parity[next_face]<0) {
                    parity[next_face]=value;
                    queue.push_back(next_face);
                    reversed+=value;
                } else if (parity[next_face]!=value)
                    throw cymcp::Error("Orientation","Contradictory winding constraints");
            }
        }
        // Choose the smaller correction. Do not decide inside vs outside.
        for (const auto f:queue) if (parity[f] != int(reversed*2>queue.size())) plan.push_back(f);
    }
    std::sort(plan.begin(),plan.end());
    return plan;
}
#include "quality.inl"
#include "crossing.inl"
#include "walk_integrity.inl"
#include "quality_uv.inl"
#include "organic.inl"
#include "compare_views.inl"
} // namespace meshshade
