// SPDX-License-Identifier: GPL-3.0-or-later
// Orthographic views have identical world-space framing and z tests. No editor overlays.
Json compare_views(std::shared_ptr<const Mesh> a,std::shared_ptr<const Mesh> b,int size,
                   const std::filesystem::path& directory,const cymcp::Cancellation& cancel) {
    using cymcp::Error;
    if (a->indices.empty() || b->indices.empty()) throw Error("Compare","Two nonempty surfaces required");
    P lo(1.e20),hi(-1.e20);
    const auto stats=[&](const Mesh& mesh) {
        double area=0,volume=0;
        for (I i=0;i<mesh.indices.size()/3;++i) {
            const auto t=corners(mesh,i);
            for (auto v:t) {lo=glm::min(lo,v);hi=glm::max(hi,v);}
            area+=area2(t)*.5;
            volume+=glm::dot(t[0],glm::cross(t[1],t[2]))/6;
        }
        return Json{{"area_m2",area},{"signed_volume_m3",volume},{"triangles",mesh.indices.size()/3}};
    };
    Json r{{"before",stats(*a)},{"after",stats(*b)}};
    const auto centre=(lo+hi)*.5;
    const auto diagonal=glm::length(hi-lo);
    if (!(diagonal>0)) throw Error("Compare","Degenerate bounds");
    const auto distance=[&](const Mesh& from,std::shared_ptr<const Mesh> to) {
        MeshSurface surface(to);
        std::vector<double> errors;
        const auto step=std::max<std::size_t>(1,(from.vertices.size()+8191)/8192);
        double total=0;
        for (std::size_t i=0;i<from.vertices.size();i+=step) {
            if (!(errors.size()%128)) cancel.check();
            auto hit=surface.nearest(from.vertices[i].position,float(diagonal*1.1));
            if (!hit) throw Error("Compare","No target triangle in model bounds");
            errors.push_back(hit->distance);
            total+=hit->distance;
        }
        std::sort(errors.begin(),errors.end());
        return Json{{"samples",errors.size()},{"mean_m",total/errors.size()},{"p95_m",errors[errors.size()*95/100]},
                    {"max_m",errors.back()}};
    };
    r["source_to_edit"]=distance(*a,b);
    r["edit_to_source"]=distance(*b,a);
    constexpr int views=7;
    const std::array<P,views> axes{{{0,-1,0},{1,0,0},{0,1,0},{-1,0,0},{0,0,1},{0,0,-1},{1,-1,.7}}};
    const char* names[]={"front","right","back","left","top","bottom","three_quarter"};
    const int width=size*views;
    std::vector<unsigned char> sheet(std::size_t(width)*size*9,28);
    double minimum=1,average=0;
    for (int view=0;view<views;++view) {
        auto z=glm::normalize(axes[view]),x=std::abs(z.z)>.99?P(1,0,0):glm::normalize(glm::cross(P(0,0,1),z));
        const auto y=glm::cross(x,z);
        const auto render=[&](const Mesh& mesh) {
            std::vector<P> points(mesh.vertices.size());
            for (std::size_t i=0;i<points.size();++i) {
                const auto d=P(mesh.vertices[i].position)-centre;
                points[i]={glm::dot(x,d)*size*.95/diagonal+size*.5,glm::dot(y,d)*size*.95/diagonal+size*.5,glm::dot(z,d)};
            }
            return rasterize(points,mesh.indices,size,size,cancel,250000000);
        };
        const auto shade=[&](const Mesh& mesh,const RasterBuffer& image,int pixel)->unsigned char {
            if (!image.covered(pixel)) return 0;
            const auto t=corners(mesh,image.triangle[pixel]);
            return static_cast<unsigned char>(52+195*std::abs(glm::dot(glm::normalize(glm::cross(t[1]-t[0],t[2]-t[0])),z)));
        };
        const auto old=render(*a),now=render(*b);
        int shared=0,gained=0,lost=0;
        double depth=0;
        for (int j=0;j<size*size;++j) {
            const int pos=(j/size*width+view*size+j%size)*3;
            const auto u=shade(*a,old,j),v=shade(*b,now,j);
            if (u && v) {++shared;depth+=std::abs(old.depth[j]-now.depth[j]);}
            if (u && !v) ++lost;
            if (!u && v) ++gained;
            for (int k=0;k<3;++k) {
                if (u) sheet[pos+k]=u;
                if (v) sheet[pos+k+3*size*width]=v;
                sheet[pos+k+6*size*width]=u && v?90:u?(k==0?251:73):v?(k==0?24:212):28;
            }
        }
        const int area=shared+lost+gained;
        const double overlap=area?double(shared)/area:0.;
        if (area) {minimum=std::min(minimum,overlap);average+=overlap;}
        r["views"][names[view]]={{"iou",area?Json(overlap):Json(nullptr)},{"gained_px",gained},{"lost_px",lost},
            {"mean_depth_change_m",shared?Json(depth/shared):Json(nullptr)}};
    }
    const auto measured=std::count_if(r["views"].begin(),r["views"].end(),[](const Json& j){return j["iou"].is_number();});
    if (!measured) throw Error("Compare","No visible triangle at this scale");
    r["min_iou"]=minimum;
    r["mean_iou"]=average/measured;
    r["view_order"]=names;
    r["metres_per_pixel"]=diagonal/(size*.95);
    const auto path=directory/"comparison.png";
    std::filesystem::create_directories(directory);
    std::ofstream file(path,std::ios::binary);
    const auto write=[](void* s,void* data,int n){static_cast<std::ofstream*>(s)->write(static_cast<const char*>(data),n);};
    const bool ok=stbi_write_png_to_func(write,&file,width,size*3,3,sheet.data(),width*3)!=0;
    file.close();
    if (!ok || !file) throw Error("Compare","Could not write comparison image");
    r["output"]=cymcp::path_utf8(path);
    return r;
}
