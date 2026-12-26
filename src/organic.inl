// SPDX-License-Identifier: GPL-3.0-or-later
// Included next to the exact seam weld and differential collision tests in topology.cpp.
Json organic_edit(const DeformationIndex& index,Mesh& out,const Json& p,std::shared_ptr<const Mesh> guide,
                  const DeformationOptions& options,std::span<const float> region,const cymcp::Cancellation& cancel) {
    const auto& src=index.mesh();
    using V=glm::vec3;
    using cymcp::Error;
    const auto lo=V(xyz(p.at("min"))),hi=V(xyz(p.at("max")));
    if (glm::any(glm::lessThanEqual(hi,lo))) throw Error("Bounds","A positive region volume is required");
    const auto centre=(lo+hi)*.5f;
    const std::string mode=p.at("mode");
    V axis=V(xyz(p.value("direction",Json::array({0,0,1}))));
    if (glm::length(axis)<1.e-6f) throw Error("Direction","Select a nonzero direction");
    axis=glm::normalize(axis);
    const auto cap=p.value("max_move_cm",5.f)*.01f,amount=p.value("amount_cm",2.f)*.01f;
    const float fade=p.value("falloff",.05f),detail=p.value("detail",.8f);
    const auto seed=p.value("seed",0);
    const auto scale=p.value("wavelength",.3f);
    const auto n=src->vertices.size();
    if (n>generation_bytes/120) throw Error("Budget","Reduce the active mesh before multiscale editing");
    auto aliases=weld_positions(*src,0);
    std::vector<V> base(n),normal(n),delta(n),sum(n);
    std::vector<float> mask(n),weight(n);
    std::vector<I> degree(n);
    std::vector<unsigned char> fixed(n);
    for (I i=0;i<n;++i) {
        const auto k=aliases.root(i);
        const auto& v=src->vertices[i];
        base[k]=v.position;
        normal[k]+=v.normal;
        mask[k]=std::max(mask[k],v.mask);
    }
    const auto& id=aliases.parent;
    std::size_t active=0,locked=0,missed=0;
    for (I i=0;i<n;++i) if (id[i]==i) {
        const auto d=glm::length(base[i]-glm::clamp(base[i],lo,hi));
        const auto w=!region.empty()?region[i]:d==0?1.f:fade>0?1-glm::smoothstep(0.f,fade,d):0.f;
        weight[i]=w*(1-mask[i]);
        locked+=w>0 && mask[i]>=1;
        active+=weight[i]>0;
        if (glm::length(normal[i])>1.e-7f) normal[i]=glm::normalize(normal[i]);
    }
    const auto& indices=src->indices;
    for (I j=0;j<indices.size();++j) {
        const auto a=id[indices[j]],b=id[indices[next(j)]];
        ++degree[a];++degree[b];
        // Freeze one full ring at a hard cut. The exterior never moves.
        if (mode=="patch" && (!fade || !region.empty()) && (weight[a]==0 || weight[b]==0)) fixed[a]=fixed[b]=1;
    }
    const int passes=p.value("iterations",5);
    auto smooth=[&](std::vector<V>& field,int count) {
        for (int step=0;step<count;++step) {
            cancel.check();
            std::fill(sum.begin(),sum.end(),V(0));
            for (I j=0;j<indices.size();++j) {
                const auto a=id[indices[j]],b=id[indices[next(j)]];
                sum[a]+=field[b];sum[b]+=field[a];
            }
            for (I i=0;i<n;++i) if (degree[i]) field[i]=glm::mix(field[i],sum[i]/float(degree[i]),.5f);
        }
    };
    smooth(base,passes);
    smooth(normal,passes);
    const bool patch=mode=="patch";
    std::unique_ptr<MeshSurface> surface;
    if (patch && guide) {
        if (guide->vertices.empty()) throw Error("Guide","Empty donor");
        if (p.value("fit_guide",true)) {
            auto g=std::make_shared<Mesh>(*guide);
            V a(1.e20f),b(-1.e20f);
            for (const auto& v:g->vertices) {a=glm::min(a,v.position);b=glm::max(b,v.position);}
            auto ratio=(hi-lo)/glm::max(b-a,V(1.e-6f));
            const float size=std::min({ratio.x,ratio.y,ratio.z});
            for (auto& v:g->vertices) v.position=centre+(v.position-(a+b)*.5f)*size;
            guide=g;
        }
        surface=std::make_unique<MeshSurface>(guide);
    }
    // A deterministic, band-limited displacement field in local metres.
    const auto noise=[&](V s) {
        const auto phase=float(seed%65521)*.739f;
        s=s*(6.2831853f/scale);
        return .55f*std::sin(s.x+.66f*s.y+phase)*std::cos(s.z-.47f*phase)+
               .3f*std::sin(s.y*1.63f-.6f*s.z+phase*.31f)+.15f*std::cos(s.z*2.7f+s.x-.93f*phase);
    };
    for (I i=0;i<n;++i) if (id[i]==i && weight[i]>0 && !fixed[i]) {
        if (!(i%1024)) cancel.check();
        const auto x=src->vertices[i].position;
        const auto coarse=base[i];
        const auto normalLength=glm::length(normal[i]);
        if (normalLength<1.e-7f) {fixed[i]=1;continue;}
        const V dir=normal[i]/normalLength;
        auto& move=delta[i];
        if (mode=="inflate" || mode=="carve") move=dir*(mode=="inflate"?amount:-amount);
        else if (mode=="flatten") move=axis*(p.value("plane_m",0.f)-glm::dot(coarse,axis));
        else if (mode=="relax") {
            // Tangential fairing suppresses the mean-curvature shrinkage of ordinary smoothing.
            const V lap=coarse-x;
            move=lap-dir*glm::dot(lap,dir);
        } else if (mode=="solidify") {
            if (glm::dot(dir,axis)>-.05f) {fixed[i]=1;continue;}
            const float eps=std::max(1.e-6f,glm::length(x)*2.e-7f);
            const auto hit=index.surface().ray(x+axis*eps,axis);
            if (!hit || glm::dot(hit->vertex.normal,axis)<=0) {fixed[i]=1;++missed;continue;}
            move=-axis*std::clamp(amount-hit->distance-eps,0.f,cap);
        } else if (patch) {
            if (surface) {
                const auto hit=surface->nearest(coarse,p.value("search_m",cap*3));
                if (!hit) {fixed[i]=1;++missed;continue;}
                move=hit->vertex.position-coarse;
            } else move=coarse-x;
        } else if (mode=="erode") move=-amount*dir*(.55f+.45f*noise(coarse));
        else if (mode=="fracture") move=-amount*dir*std::exp(-18.f*std::abs(noise(coarse)));
        else if (mode=="squash") move=-axis*amount*std::tanh(glm::dot(x-centre,axis)/scale);
        else if (mode=="asymmetric") move=amount*axis*noise(coarse);
        else if (mode=="organic") move=amount*dir*noise(coarse);
        else throw Error("Organic","Unknown deformation");
        // Preserve the residual of the high frequency surface over the displaced base.
        if (!(patch && !surface)) move+=(1-detail)*(coarse-x);
        else move*=1-detail;
        if (const float len=glm::length(move);len>cap) move*=cap/len;
    }
    if (patch || mode=="solidify") smooth(delta,passes);
    float peak=0;
    std::size_t changed=0;
    for (I i=0;i<n;++i) {
        const auto k=id[i];
        if (fixed[k] || weight[k]<=0) continue;
        const auto shift=weight[k]*delta[k];
        out.vertices[i].position+=shift;
        peak=std::max(peak,glm::length(shift));
        changed+=out.vertices[i].position!=src->vertices[i].position;
    }
    Json r{{"changed",changed},{"active_welded",active},{"protected_welded",locked},{"misses",missed},
           {"guided",bool(guide)},{"mode",mode},{"seed",seed},{"max_distance_m",peak},
           {"indices_preserved",true},{"uv_preserved",true},{"valid",false}};
    if (!changed) {r["reason"]="No movable vertices or guide contact";return r;}
    auto safety=check_deformation(index,out,options,cancel);
    r["valid"]=safety["valid"];
    r["max_distance_m"]=peak*safety.at("accepted_fraction").get<double>();
    r["review"]=std::move(safety);
    if (r.at("valid")==true) {out.custom_normals=false;update_normals(out,*src);}
    return r;
}

// Connect two ordered boundary rings. Existing vertex attributes and indices stay in place.
Json organic_bridge(Mesh& m,const Json& p,const cymcp::Cancellation& cancel) {
    using cymcp::Error;
    auto a=p.at("first").get<std::vector<I>>(),b=p.at("second").get<std::vector<I>>();
    if (a.size()!=b.size() || !fits_generation(m.vertices.size(),m.indices.size()+a.size()*6))
        throw Error("Bridge","Select two equally sized rings within the mesh budget");
    auto aliases=weld_positions(m,0);
    std::set<I> selected;
    for (auto loop:{&a,&b}) for (auto i:*loop) {
        if (i>=m.vertices.size() || !selected.insert(aliases.root(i)).second || m.vertices[i].mask>0)
            throw Error("Bridge","Choose distinct unmasked vertices on disjoint rings");
    }
    std::map<std::pair<I,I>,int> edges;
    for (I j=0;j<m.indices.size();++j) {
        if (!(j%8192)) cancel.check();
        const auto u=aliases.root(m.indices[j]),v=aliases.root(m.indices[next(j)]);
        if (selected.contains(u) && selected.contains(v)) ++edges[{u,v}];
    }
    auto orient=[&](std::vector<I>& ring,bool reverse) {
        auto check=[&](I x,I y) {
            x=aliases.root(x);y=aliases.root(y);
            return edges[{x,y}]==1 && !edges[{y,x}];
        };
        if (check(ring[0],ring[1])==reverse) std::reverse(ring.begin()+1,ring.end());
        for (std::size_t i=0;i<ring.size();++i) {
            const I x=ring[i],y=ring[(i+1)%ring.size()];
            if (!(reverse?check(y,x):check(x,y))) throw Error("Bridge","Ring must follow open welded edges");
        }
    };
    orient(a,false);orient(b,true);
    const auto before=analyze_topology(m,{{"intersections",true},{"limit",2}},cancel).at("welded");
    const auto begin=m.indices.size()/3;
    if (m.face_sizes.empty() && !m.face_materials.empty()) m.face_sizes.assign(begin,3);
    for (std::size_t i=0;i<a.size();++i) {
        auto j=(i+1)%a.size();
        m.indices.insert(m.indices.end(),{a[j],a[i],b[i],b[i],b[j],a[j]});
        if (!m.face_sizes.empty()) m.face_sizes.insert(m.face_sizes.end(),2,3);
        if (!m.face_materials.empty()) m.face_materials.insert(m.face_materials.end(),2,0);
    }
    m.custom_normals=false;
    update_normals(m,Mesh(m));
    const auto after=analyze_topology(m,{{"intersections",true},{"limit",2}},cancel).at("welded");
    bool valid=after.at("self_intersections")==0 && after.at("winding_conflicts")==0 &&
               after.at("non_manifold_edges")==0 && after.at("singular_vertices")==0 &&
               after.at("degenerate_triangles")==0 && after.at("boundary_edges").get<std::size_t>()+2*a.size()==before.at("boundary_edges");
    return {{"valid",valid},{"first_triangle",begin},{"added_triangles",2*a.size()},
            {"boundary_before",before.at("boundary_edges")},{"welded",after},{"requires_unwrap",true},{"requires_reprojection",true}};
}
