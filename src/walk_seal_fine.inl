// SPDX-License-Identifier: GPL-3.0-or-later
// Inside VerticalFrame. Preserve small differences by using a local origin
// near the cut for GPU vertices. Rasterize from the original world doubles.
void append_lining(Walk& w,Layer& layer,const LiningSurface::Display& surface,Point origin) {
    FrameMesh block(Footprint({0,0},{1,1},{1,0}));
    auto& mesh=*block.mesh;
    mesh.indices.reserve(3*surface.size());
    mesh.vertices.reserve(3*surface.size());
    for (auto& t:surface) {
        auto n=glm::cross(t[1]-t[0],t[2]-t[0]);
        n=glm::length(n)>LiningSurface::minCross?glm::normalize(n):Point(0,0,1);
        for (auto p:t) {
            mesh.indices.push_back(unsigned(mesh.vertices.size()));
            mesh.vertices.push_back({glm::vec3(p-origin),glm::vec3(n),{.13f,.29f},.35f,1.f});
        }
    }
    append(w,block);
    auto& object=w.scene.objects[w.parts.size()-1];
    object.position=glm::vec3(origin);
    object.decal.emplace();
    layer.geometry=block.mesh;
    Raster{w.map,layer,{}}.apply({},false,true,std::nullopt,&surface);
}
