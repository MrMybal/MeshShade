// SPDX-License-Identifier: GPL-3.0-or-later
// Included by topology.cpp. Only the triangles moved by an edit are compared with the rest of the mesh.
namespace {
// Collect rows in index order. Threads pick small blocks because the work per row is uneven.
template<class Row, class Work>
std::vector<Row> gather(std::size_t count,std::size_t step,const cymcp::Cancellation& cancel,Work work) {
    std::vector<std::vector<Row>> found((count+step-1)/step);
    std::atomic_size_t cursor{};
    parallel_blocks(found.size(),2,[&](std::size_t,std::size_t) {
        for (std::size_t block; (block=cursor++)<found.size();) {
            cancel.check();
            for (auto i=block*step;i<std::min(count,(block+1)*step);++i) work(I(i),found[block]);
        }
    });
    std::size_t total=0;
    for (const auto& rows:found) total+=rows.size();
    std::vector<Row> result;
    result.reserve(total);
    for (const auto& rows:found) result.insert(result.end(),rows.begin(),rows.end());
    return result;
}

// Triangles joined by an edge with the same positions and UVs on both sides.
std::vector<I> uv_islands(const Mesh& mesh,const std::vector<I>& points) {
    const auto corners=mesh.indices.size();
    std::vector<I> start(mesh.vertices.size()+1);
    const auto edge=[&](I c) {
        const auto a=points[mesh.indices[c]],b=points[mesh.indices[next(c)]];
        return std::pair{std::min(a,b),std::max(a,b)};
    };
    for (I c=0;c<corners;++c) ++start[edge(c).first+1];
    std::partial_sum(start.begin(),start.end(),start.begin());
    struct Side { I other,triangle; };
    std::vector<Side> sides(corners);
    auto fill=start;
    for (I c=0;c<corners;++c) {
        const auto [a,b]=edge(c);
        sides[fill[a]++]={b,c/3};
    }
    Groups groups(corners/3);
    for (std::size_t v=0;v+1<start.size();++v) {
        const std::span around(sides.data()+start[v],sides.data()+start[v+1]);
        if (around.size()>32) std::ranges::sort(around,{},&Side::other);
        for (std::size_t i=0;i<around.size();++i) for (std::size_t j=i+1;j<around.size();++j) {
            if (around[i].other==around[j].other) groups.join(around[i].triangle,around[j].triangle);
            else if (around.size()<=32) continue;
            break;
        }
    }
    for (auto& i:groups.parent) i=groups.root(i);
    return std::move(groups.parent);
}

struct Box { glm::vec3 lo,hi; };
Box box_of(const Mesh& mesh,I t) {
    const auto* v=mesh.indices.data()+std::size_t(t)*3;
    const auto a=mesh.vertices[v[0]].position,b=mesh.vertices[v[1]].position,c=mesh.vertices[v[2]].position;
    return {glm::min(a,glm::min(b,c)),glm::max(a,glm::max(b,c))};
}
bool apart(const Box& a,const Box& b) {
    return glm::any(glm::lessThan(a.hi,b.lo)) || glm::any(glm::lessThan(b.hi,a.lo));
}

// Shortest translation that separates two crossing triangles.
double overlap_depth(const T& a,const T& b) {
    double depth=1.e30;
    const auto measure=[&](P axis) {
        const double length=glm::length(axis);
        if (length<1.e-18) return;
        const auto interval=[&](const T& t) {
            const auto [lo,hi]=std::minmax({glm::dot(axis,t[0]),glm::dot(axis,t[1]),glm::dot(axis,t[2])});
            return std::pair{lo,hi};
        };
        const auto x=interval(a),y=interval(b);
        depth=std::min(depth,std::min(x.second-y.first,y.second-x.first)/length);
    };
    const P na=glm::cross(a[1]-a[0],a[2]-a[0]),nb=glm::cross(b[1]-b[0],b[2]-b[0]);
    measure(na);
    measure(nb);
    for (int i=0;i<3;++i) {
        const auto ea=a[(i+1)%3]-a[i],eb=b[(i+1)%3]-b[i];
        measure(glm::cross(na,ea));
        measure(glm::cross(nb,eb));
        for (int j=0;j<3;++j) measure(glm::cross(ea,b[(j+1)%3]-b[j]));
    }
    return std::max(0.,depth);
}

// Distance behind a triangle reached by a point that came through its front.
double passed_depth(P from,P to,const T& t) {
    const auto n=glm::cross(t[1]-t[0],t[2]-t[0]);
    const double length=glm::length(n);
    if (!length) return 0;
    const double u=glm::dot(from-t[0],n),v=glm::dot(to-t[0],n);
    if (u<0 || v>=0) return 0;
    const auto x=from+(to-from)*(u/(u-v));
    for (int k=0;k<3;++k) if (glm::dot(glm::cross(t[(k+1)%3]-t[k],x-t[k]),n)<0) return 0;
    return -v/length;
}

// Names of the zones reached by vertices, with the strongest first.
struct ZoneNames {
    std::span<const Zone> zones;
    static float value(const Zone& zone,I vertex) {
        const auto it=std::ranges::lower_bound(*zone.values,vertex,{},&ZoneValue::vertex);
        return it!=zone.values->end() && it->vertex==vertex?it->value:0;
    }
    std::vector<std::size_t> of(std::span<const I> vertices) const {
        std::vector<std::pair<float,std::size_t>> found;
        for (std::size_t z=0;z<zones.size();++z) {
            float sum=0;
            for (const auto v:vertices) sum+=value(zones[z],v);
            if (sum>0) found.push_back({-sum,z});
        }
        std::ranges::sort(found);
        std::vector<std::size_t> result;
        for (const auto& [sum,z]:found) result.push_back(z);
        return result;
    }
    Json names(const std::vector<std::size_t>& list) const {
        auto result=Json::array();
        for (const auto z:list) result.push_back(zones[z].name);
        return result;
    }
};

struct Contact {
    I a,b;
    double depth{};
    bool allowed{};
    std::vector<std::size_t> first{},second{};
};

struct DeformationCheck {
    const DeformationIndex& index;
    const Mesh& source;
    const Mesh& edited;
    const DeformationOptions& options;
    const cymcp::Cancellation& cancel;
    std::vector<unsigned char> moved{};
    std::vector<I> triangles{};
    I collapsed{};
    std::size_t blocking{};

    bool adjacent(I a,I b) const {
        for (I i=0;i<3;++i) for (I j=0;j<3;++j)
            if (source.vertices[source.indices[3*std::size_t(a)+i]].position==
                source.vertices[source.indices[3*std::size_t(b)+j]].position) return true;
        return false;
    }
    bool allowed(const std::vector<std::size_t>& a,const std::vector<std::size_t>& b) const {
        const auto has=[](const auto& list,std::size_t z){return std::ranges::find(list,z)!=list.end();};
        return std::ranges::any_of(options.allowed,[&](const auto& pair) {
            return (has(a,pair[0]) && has(b,pair[1])) || (has(a,pair[1]) && has(b,pair[0]));
        });
    }
    std::span<const I> vertices(I t) const { return {source.indices.data()+std::size_t(t)*3,3}; }

    // Vertices that went through a surface. A dense mesh hides them from the depth of single triangles.
    std::vector<Contact> passed(bool& limited) const {
        std::vector<unsigned char> used(source.vertices.size());
        std::vector<I> points;
        for (const auto t:triangles) for (const auto v:vertices(t))
            if (!used[v] && source.vertices[v].position!=edited.vertices[v].position) { used[v]=1; points.push_back(v); }
        // Two moving surfaces are compared by their relative motion.
        const auto shift=[&](I v){return edited.vertices[v].position-source.vertices[v].position;};
        auto part=std::make_shared<Mesh>();
        glm::vec3 least(1.e30f),most(-1.e30f);
        std::vector<glm::vec3> shifts;
        for (const auto t:triangles) {
            const auto v=vertices(t);
            for (const auto i:v) {
                part->indices.push_back(I(part->vertices.size()));
                part->vertices.push_back(edited.vertices[i]);
            }
            shifts.push_back((shift(v[0])+shift(v[1])+shift(v[2]))/3.f);
            least=glm::min(least,shifts.back());
            most=glm::max(most,shifts.back());
        }
        const MeshSurface moving(part);
        constexpr std::size_t budget=50000000;
        std::atomic_size_t work{};
        const auto touches=[&](I v,I t) {
            return std::ranges::any_of(vertices(t),[&](I i){return source.vertices[i].position==source.vertices[v].position;});
        };
        auto found=gather<Contact>(points.size(),64,cancel,[&](I row,std::vector<Contact>& out) {
            if (work>budget) return;
            const I v=points[row];
            const auto from=source.vertices[v].position,to=edited.vertices[v].position;
            Contact deepest{v,invalid};
            std::size_t tests=0;
            const auto test=[&](I t,P start) {
                const double depth=passed_depth(start,P(to),corners(edited,t));
                if (depth>deepest.depth && !touches(v,t)) deepest.b=t,deepest.depth=depth;
            };
            index.surface().along(from,to,[&](I t) { ++tests; if (!moved[t]) test(t,P(from)); });
            const auto lo=glm::min(to,from+least),hi=glm::max(to,from+most);
            moving.overlaps(lo,hi,[&](I k) { ++tests; test(triangles[k],P(from)+P(shifts[k])); });
            work+=tests;
            if (deepest.b!=invalid) out.push_back(deepest);
        });
        limited=work>budget;
        return found;
    }

    Json run() {
        const I count=I(source.indices.size()/3);
        moved.assign(count,0);
        struct Row { I triangle; bool collapsed; };
        const auto rows=gather<Row>(count,65536,cancel,[&](I t,std::vector<Row>& out) {
            const auto v=vertices(t);
            if (std::ranges::all_of(v,[&](I i){return source.vertices[i].position==edited.vertices[i].position;})) return;
            moved[t]=1;
            const double before=area2(corners(source,t));
            out.push_back({t,before>0 && area2(corners(edited,t))<before*1.e-8});
        });
        P low(1.e30),high(-1.e30);
        triangles.clear();
        collapsed=0;
        for (const auto& row:rows) {
            triangles.push_back(row.triangle);
            collapsed+=row.collapsed;
            const auto before=corners(source,row.triangle),after=corners(edited,row.triangle);
            for (int j=0;j<3;++j) if (before[j]!=after[j]) {
                low=glm::min(low,glm::min(before[j],after[j]));
                high=glm::max(high,glm::max(before[j],after[j]));
            }
        }
        // Crossings of the moved triangles before the edit.
        std::atomic_size_t existing{},remaining{};
        const auto crossed=[&](I a,I b){return intersect(corners(source,a),corners(source,b),false);};
        gather<I>(triangles.size(),64,cancel,[&](I row,std::vector<I>&) {
            const I a=triangles[row];
            const auto box=box_of(source,a);
            index.surface().overlaps(box.lo,box.hi,[&](I b) {
                if (b==a || (moved[b] && b<a) || apart(box,box_of(source,b))) return;
                if (!adjacent(a,b) && crossed(a,b)) ++existing;
            });
        });
        // Then after it, against the still triangles and between the moved ones.
        auto contacts=gather<Contact>(triangles.size(),64,cancel,[&](I row,std::vector<Contact>& out) {
            const I a=triangles[row];
            const auto box=box_of(edited,a);
            const auto t=corners(edited,a);
            index.surface().overlaps(box.lo,box.hi,[&](I b) {
                if (moved[b] || apart(box,box_of(edited,b)) || adjacent(a,b) || !intersect(t,corners(edited,b),false)) return;
                if (crossed(a,b)) ++remaining;
                else out.push_back({std::min(a,b),std::max(a,b)});
            });
        });
        if (triangles.size()>1)
            candidate_pairs(I(triangles.size()),[&](I k){return corners(edited,triangles[k]);},[&](I i,I j) {
                const I a=triangles[i],b=triangles[j];
                return !adjacent(a,b) && intersect(corners(edited,a),corners(edited,b),false);
            },[&](I i,I j) {
                if (crossed(triangles[i],triangles[j])) ++remaining;
                else contacts.push_back({triangles[i],triangles[j]});
            },cancel);
        std::ranges::sort(contacts,{},[](const Contact& c){return std::pair{c.a,c.b};});
        Json report{{"scope","moved_triangles"},{"existing",existing.load()},{"remaining",remaining.load()},
            {"resolved",existing-remaining},
            {"moved_bounds_m",triangles.empty()?Json(nullptr):Json::array({point(low),point(high)})},
            {"introduced",contacts.size()},{"new_pairs",Json::array()},{"collapsed",collapsed},{"affected_triangles",triangles.size()}};
        blocking=0;
        if (contacts.empty()) return report;
        describe(contacts,report);
        return report;
    }

    // Depth, zones and verdict of the new crossings.
    void describe(std::vector<Contact>& contacts,Json& report) {
        const ZoneNames zones{options.zones};
        parallel_blocks(contacts.size(),256,[&](std::size_t begin,std::size_t end) {
            for (auto i=begin;i<end;++i) {
                auto& c=contacts[i];
                const auto a=corners(edited,c.a),b=corners(edited,c.b),a0=corners(source,c.a),b0=corners(source,c.b);
                c.depth=overlap_depth(a,b);
                const P da=(a[0]+a[1]+a[2]-a0[0]-a0[1]-a0[2])/3.,db=(b[0]+b[1]+b[2]-b0[0]-b0[1]-b0[2])/3.;
                for (int k=0;k<3;++k)
                    c.depth=std::max({c.depth,passed_depth(a0[k]+db,a[k],b),passed_depth(b0[k]+da,b[k],a)});
                c.first=zones.of(vertices(c.a));
                c.second=zones.of(vertices(c.b));
                c.allowed=allowed(c.first,c.second);
            }
        });
        bool limited=false;
        auto points=passed(limited);
        if (!zones.zones.empty()) {
            // A vertex reaches the zones of the triangles around it, like the crossing triangles do.
            std::map<I,std::size_t> rows;
            for (std::size_t i=0;i<points.size();++i) rows.emplace(points[i].a,i);
            for (const auto t:triangles) for (const auto v:vertices(t)) if (const auto it=rows.find(v);it!=rows.end())
                for (const auto z:zones.of(vertices(t)))
                    if (auto& list=points[it->second].first;std::ranges::find(list,z)==list.end()) list.push_back(z);
            for (auto& c:points) {
                c.second=zones.of(vertices(c.b));
                c.allowed=allowed(c.first,c.second);
            }
        }
        const bool relaxed=options.tolerance>0 || !options.allowed.empty();
        const auto blocks=[&](const Contact& c){return !c.allowed && (!options.tolerance || c.depth>options.tolerance);};
        std::size_t accepted=0,declared=0;
        struct Place { std::size_t pairs{},vertices{},blocking{}; double depth{}; P center{}; };
        std::map<std::array<std::size_t,2>,Place> places;
        double deepest=0;
        const auto add=[&](const Contact& c,P where,bool pair) {
            std::array key{c.first.empty()?zones.zones.size():c.first[0],c.second.empty()?zones.zones.size():c.second[0]};
            if (key[0]>key[1]) std::swap(key[0],key[1]);
            auto& place=places[key];
            ++(pair?place.pairs:place.vertices);
            place.blocking+=(pair || relaxed) && blocks(c);
            if (c.depth>=place.depth) { place.depth=c.depth; place.center=where; }
            deepest=std::max(deepest,c.depth);
        };
        const auto middle=[&](const Contact& c) {
            const auto a=box_of(edited,c.a),b=box_of(edited,c.b);
            return (P(glm::max(a.lo,b.lo))+P(glm::min(a.hi,b.hi)))*.5;
        };
        for (const auto& c:contacts) {
            add(c,middle(c),true);
            if (c.allowed) ++declared;
            else if (blocks(c)) ++blocking;
            else ++accepted;
        }
        for (const auto& c:points) {
            add(c,P(edited.vertices[c.a].position),false);
            blocking+=relaxed && blocks(c);
        }
        blocking+=relaxed && limited;
        // Show what refuses the edit first.
        std::stable_partition(contacts.begin(),contacts.end(),blocks);
        for (const auto& c:contacts) {
            if (report["new_pairs"].size()==128) break;
            Json pair{{"triangles",{c.a,c.b}},{"bounds_center_m",point(middle(c))},{"depth_mm",c.depth*1000}};
            if (!zones.zones.empty()) pair["zones"]={zones.names(c.first),zones.names(c.second)};
            if (!blocks(c)) pair["accepted"]=c.allowed?"declared":"tolerance";
            report["new_pairs"].push_back(std::move(pair));
        }
        const auto name=[&](std::size_t z){return z<zones.zones.size()?Json(zones.zones[z].name):Json(nullptr);};
        for (const auto& [key,place]:places)
            report["contacts"].push_back({{"zones",{name(key[0]),name(key[1])}},{"pairs",place.pairs},{"vertices",place.vertices},{"blocking",place.blocking},
                                          {"depth_mm",place.depth*1000},{"center_m",point(place.center)}});
        report["max_depth_mm"]=deepest*1000;
        report["blocking"]=blocking;
        report["within_tolerance"]=accepted;
        report["declared_contacts"]=declared;
        report["passed_vertices"]=points.size();
        if (limited) report["depth_limited"]=true;
    }
};

// Stretch of the UV islands touched by the edit.
Json distortion(const Mesh& before,const Mesh& after,const std::vector<I>& island,const std::vector<I>& moved,
                const cymcp::Cancellation& cancel) {
    struct Metric { double a{},b{},uv{},old_stretch{},stretch{},risk{};I worst{},count{}; };
    std::map<I,std::size_t> slots;
    for (const auto t:moved) slots.emplace(island[t],slots.size());
    std::vector<I> slot(island.size(),invalid);
    for (const auto& [root,k]:slots) slot[root]=I(k);
    struct Shape { double a,b,uv,old,now; };
    const auto measure=[&](I i,bool changed) {
        const auto p=corners(before,i),uv=corners(before,i,true);
        const double a=area2(p),s=area2(uv);
        Shape result{a,a,s,0,0};
        const auto stretch=[&](const T& t,double area) {
            const auto u=(t[1]-t[0])*(uv[2].y-uv[0].y)-(t[2]-t[0])*(uv[1].y-uv[0].y);
            const auto v=(t[2]-t[0])*(uv[1].x-uv[0].x)-(t[1]-t[0])*(uv[2].x-uv[0].x);
            const double r=(glm::dot(u,u)+glm::dot(v,v))/(2*area*s);
            return r+std::sqrt(std::max(0.,r*r-1));
        };
        T q=p;
        if (changed) { q=corners(after,i); result.b=area2(q); }
        if (!a || !result.b || !s) return result;
        result.old=result.now=stretch(p,a);
        if (changed) result.now=stretch(q,result.b);
        return result;
    };
    std::vector<unsigned char> changed(island.size());
    for (const auto t:moved) changed[t]=1;
    // Fixed blocks keep the sums independent of the number of threads.
    constexpr std::size_t block=65536;
    std::vector<std::vector<Metric>> parts((island.size()+block-1)/block,std::vector<Metric>(slots.size()));
    parallel_blocks(parts.size(),1,[&](std::size_t begin,std::size_t end) {
        for (auto n=begin;n<end;++n) {
            cancel.check();
            for (auto i=n*block;i<std::min(island.size(),(n+1)*block);++i) {
                const auto k=slot[island[i]];
                if (k==invalid) continue;
                const auto shape=measure(I(i),changed[i]);
                auto& m=parts[n][k];
                m.a+=shape.a;m.b+=shape.b;m.uv+=shape.uv;
                m.old_stretch=std::max(m.old_stretch,shape.old);
                m.stretch=std::max(m.stretch,shape.now);
            }
        }
    });
    std::vector<Metric> metrics(slots.size());
    for (const auto& part:parts) for (std::size_t k=0;k<part.size();++k) {
        auto& m=metrics[k];
        m.a+=part[k].a;m.b+=part[k].b;m.uv+=part[k].uv;
        m.old_stretch=std::max(m.old_stretch,part[k].old_stretch);
        m.stretch=std::max(m.stretch,part[k].stretch);
    }
    I needs=0;
    Json ids=Json::array();
    const auto mark=[&](I triangle){++needs;if (ids.size()<4096) ids.push_back(triangle);};
    for (const auto i:moved) {
        const auto shape=measure(i,true);
        if (!shape.a || !shape.b || !shape.uv) {mark(i);continue;}
        auto& m=metrics[slot[island[i]]];
        ++m.count;
        const double risk=std::max({std::sqrt(shape.a/shape.b),std::sqrt(shape.b/shape.a),shape.now/shape.old});
        if (risk>m.risk) {m.risk=risk;m.worst=i;}
        if (risk>1.25) mark(i);
    }
    std::vector<std::pair<I,Metric>> order;
    for (const auto& [root,k]:slots) if (metrics[k].count) order.push_back({root,metrics[k]});
    std::sort(order.begin(),order.end(),[](auto& a,auto& b){return a.second.risk>b.second.risk;});
    Json items=Json::array();
    for (auto& [root,m]:order) {
        if (items.size()==32) break;
        items.push_back({{"island",root},{"worst_triangle",m.worst},{"max_change_factor",m.risk},
            {"before_px_per_m_1k",1024*std::sqrt(m.uv/m.a)},{"after_px_per_m_1k",1024*std::sqrt(m.uv/m.b)},
            {"stretch_before",m.old_stretch},{"stretch_after",m.stretch}});
    }
    return {{"changed_triangles",moved.size()},{"review_triangles",needs},{"changed_islands",order.size()},
            {"review_threshold",1.25},{"review_ids",std::move(ids)},{"ranked",std::move(items)}};
}
}

DeformationIndex::DeformationIndex(std::shared_ptr<const Mesh> mesh,const DeformationIndex* previous)
    : surface_([&] {
          if (previous && previous->mesh()->indices==mesh->indices && previous->mesh()->vertices.size()==mesh->vertices.size())
              return MeshSurface(mesh,previous->surface_);
          previous=nullptr;
          return MeshSurface(mesh);
      }()) {
    if (!mesh->uv_present) return;
    if (previous && previous->islands_) {
        const auto& old=previous->mesh()->vertices;
        std::atomic_bool same=true;
        parallel_blocks(old.size(),65536,[&](std::size_t begin,std::size_t end) {
            for (auto i=begin;i<end;++i) if (old[i].uv!=mesh->vertices[i].uv) { same=false; return; }
        });
        if (same && std::ranges::all_of(*previous->copies_,[&](const auto& pair) {
            return mesh->vertices[pair[0]].position==mesh->vertices[pair[1]].position;
        })) {
            islands_=previous->islands_;
            copies_=previous->copies_;
            return;
        }
    }
    const auto points=first_matches(mesh->vertices.size(),[&](std::uint32_t i) {
        const auto& v=mesh->vertices[i];
        const auto p=point_key(v.position);
        const auto uv=point_key(v.uv);
        return std::array{p[0],p[1],p[2],uv[0],uv[1]};
    });
    auto copies=std::make_shared<std::vector<std::array<std::uint32_t,2>>>();
    for (I i=0;i<points.size();++i) if (points[i]!=i) copies->push_back({points[i],i});
    islands_=std::make_shared<std::vector<I>>(uv_islands(*mesh,points));
    copies_=std::move(copies);
}

Json check_deformation(const DeformationIndex& index,Mesh& edited,const DeformationOptions& options,
                       const cymcp::Cancellation& cancel) {
    const auto& before=*index.mesh();
    DeformationCheck check{index,before,edited,options,cancel};
    auto delta=check.run();
    const auto initial=delta;
    double factor=1;
    auto unsafe=[&]{return check.blocking || check.collapsed;};
    if (unsafe() && options.reduce) {
        const auto proposed=edited.vertices;
        while (unsafe() && factor>1./32) {
            factor*=.5;
            for (I i=0;i<proposed.size();++i) {
                auto p=before.vertices[i].position;
                edited.vertices[i].position=p+float(factor)*(proposed[i].position-p);
            }
            delta=check.run();
        }
    }
    const auto valid=!unsafe();
    return {{"valid",valid},{"accepted_fraction",valid?factor:0.},{"requested",initial},{"evaluated",delta},
            {"contact_tolerance_mm",options.tolerance*1000},
            {"uv_change",index.islands()?distortion(before,edited,*index.islands(),check.triangles,cancel):Json(nullptr)}};
}
