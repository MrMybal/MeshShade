// SPDX-License-Identifier: GPL-3.0-or-later
// Reserve an entire tile for each repaired face, including its dilation border.
// Existing triangles conservatively occupy every tile of their bounding box.
Json patch_uv(Mesh& mesh,const Json& p,const cymcp::Cancellation& cancel) {
    if (!mesh.uv_present) throw cymcp::Error("UV","UV0 is required");
    if (std::ranges::any_of(mesh.face_sizes,[](auto n){return n!=3;}))
        throw cymcp::Error("UV","Use a triangulated target for local atlas repairs");
    const int size=p.value("resolution",4096),margin=p.value("margin_px",4),side=p.value("patch_px",8);
    std::set<I> relocate;
    int capacity=side;
    if (p.value("resolve_overlaps",false)) {
        const auto texcoords=[&](I i){return corners(mesh,i,true);};
        const auto extent=[&](const T& t){
            const auto v=(glm::max(t[0],glm::max(t[1],t[2]))-glm::min(t[0],glm::min(t[1],t[2])))*double(size);
            return std::max(v.x,v.y);
        };
        candidate_pairs(I(mesh.indices.size()/3),texcoords,[&](I a,I b){
            if (relocate.contains(a) || relocate.contains(b)) return;
            auto t=texcoords(a),u=texcoords(b);
            if (area2(t)<=1.e-14 || area2(u)<=1.e-14 || !intersect(t,u,true)) return;
            const double et=extent(t),eu=extent(u);
            if (std::min(et,eu)>128 || relocate.size()>=4096)
                throw cymcp::Error("UV","Overlap exceeds local repair budget. Repack or separate affected islands.");
            relocate.insert(et<eu?a:b);
            capacity=std::max(capacity,int(std::ceil(std::min(et,eu)))+3);
        },cancel);
    }
    const int tile=capacity+2*margin+2,cols=size/tile;
    std::vector<unsigned char> used(std::size_t(cols)*cols);
    std::vector<I> targets;
    std::size_t visits=0;
    for (I i=0;i<mesh.indices.size()/3;++i) {
        if (!(i%2048)) cancel.check();
        const auto uv=corners(mesh,i,true);
        const auto lo=glm::min(uv[0],glm::min(uv[1],uv[2])),hi=glm::max(uv[0],glm::max(uv[1],uv[2]));
        if (lo.x<0 || lo.y<0 || hi.x>1 || hi.y>1)
            throw cymcp::Error("UV","Local packing requires one bounded UV0 atlas");
        if (area2(uv)<=1.e-14) {targets.push_back(i);continue;}
        if (relocate.contains(i)) targets.push_back(i);
        for (int j=int(lo.y*size/tile);j<=int(hi.y*size/tile)&&j<cols;++j)
            for (int k=int(lo.x*size/tile);k<=int(hi.x*size/tile)&&k<cols;++k) {
                if (++visits>150000000) throw cymcp::Error("UV","Atlas packing work budget exceeded");
                used[j*cols+k]=1;
            }
    }
    const auto available=std::size_t(std::count(used.begin(),used.end(),0));
    if (targets.size()>available || targets.size()>4096 || !fits_generation(mesh.vertices.size()+3*targets.size(),mesh.indices.size()))
        throw cymcp::Error("UV","Insufficient verified atlas space or repair budget. No UVs changed.");
    Json edits=Json::array();
    std::size_t free=0;
    for (I i:targets) {
        while (used[free]) ++free;
        const int x=int(free%cols)*tile+margin+1,y=int(free/cols)*tile+margin+1;
        ++free;
        const bool translate=relocate.contains(i);
        const auto t=corners(mesh,i,true);
        const auto low=glm::min(t[0],glm::min(t[1],t[2]))*double(size);
        // Even whole texels preserve the sampling phase at both 4K and 2K.
        const int dx=2*int(std::ceil((x-low.x)/2)),dy=2*int(std::ceil((y-low.y)/2));
        Json old=Json::array(),replaced=Json::array();
        for (I k=0;k<3;++k) {
            auto& index=mesh.indices[3*i+k];
            auto v=mesh.vertices[index];
            old.push_back({v.uv.x,v.uv.y});
            if (translate) v.uv+=glm::vec2(dx,dy)/float(size);
            else v.uv=glm::vec2(x+(k==1?side:0),y+(k==2?side:0))/float(size);
            for (const auto layer:Mesh::extra_uvs()) if (!(mesh.*layer).empty()) (mesh.*layer).push_back(glm::vec2((mesh.*layer)[index]));
            if (!mesh.colors.empty()) mesh.colors.push_back(mesh.colors[index]);
            index=I(mesh.vertices.size());
            mesh.vertices.push_back(v);
            replaced.push_back({v.uv.x,v.uv.y});
        }
        Json edit{{"triangle",i},{"original_uv",old},{"uv",replaced},{"origin_px",{x,y}}};
        if (translate) {
            edit["translation_px"]={dx,dy};
            edit["copy_px"]=capacity;
        }
        edits.push_back(std::move(edit));
    }
    return {{"resolution",size},{"margin_px",margin},{"patch_px",side},{"repaired",targets.size()},
            {"relocated",relocate.size()},{"collapsed_repaired",targets.size()-relocate.size()},
            {"requires_reprojection",!targets.empty()},{"unchanged_triangles",mesh.indices.size()/3-targets.size()},
            {"patches",std::move(edits)}};
}

Json raster_quality(const Mesh& mesh,int size,const cymcp::Cancellation& cancel) {
    if (!mesh.uv_present) throw cymcp::Error("UV","UV0 is required");
    std::vector<I> owner(std::size_t(size)*size,invalid);
    Json samples=Json::array();
    std::size_t occupied=0,conflicts=0,uncovered=0,work=0,flat=0,outside=0;
    for (I i=0;i<mesh.indices.size()/3;++i) {
        if (!(i%512)) cancel.check();
        auto t=corners(mesh,i,true);
        for (auto& v:t) v*=double(size);
        const auto lo=glm::min(t[0],glm::min(t[1],t[2])),hi=glm::max(t[0],glm::max(t[1],t[2]));
        if (lo.x<0 || lo.y<0 || hi.x>size || hi.y>size) ++outside;
        auto& [a,b,c]=t;
        const double det=determinant(b-a,c-a);
        if (!det) {++flat;continue;}
        auto clamp=[&](double v){return int(std::clamp(v,0.,double(size)));};
        bool covered=false;
        for (int y=clamp(lo.y);y<=clamp(hi.y) && y<size;++y)
            for (int x=clamp(lo.x);x<=clamp(hi.x) && x<size;++x) {
                if (++work>600000000) throw cymcp::Error("Budget","Reduce the UV raster resolution");
                const P p(x+.5,y+.5,0);
                const auto u=determinant(b-p,c-p)/det,v=determinant(c-p,a-p)/det;
                if (std::min({u,v,1-u-v})<=1.e-8) continue;
                covered=true;
                auto& slot=owner[std::size_t(y)*size+x];
                if (slot==invalid) {slot=i;++occupied;}
                else {
                    if (samples.size()<64) samples.push_back({{"texel_top_left",{x,size-1-y}},{"triangles",{slot,i}}});
                    ++conflicts;
                }
            }
        uncovered+=!covered;
    }
    return {{"resolution",size},{"interior_samples",occupied},{"extra_writes",conflicts},{"zero_uv",flat},
            {"unsampled_triangles",uncovered},{"outside",outside},{"conflicts",std::move(samples)}};
}
