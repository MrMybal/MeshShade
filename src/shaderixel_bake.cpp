// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/textures.hpp"
#include "meshshade/geometry.hpp"
#include "meshshade/session.hpp"
#include "meshshade/surface.hpp"
#include <algorithm>
#include "mesh/MeshBake.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <atomic>
#include <cmath>
#include <fstream>
#include <thread>

namespace meshshade {

namespace {

struct BakeFrame {
    glm::vec3 center;
    float radius;
};

BakeFrame reference_frame(const Mesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty())
        throw cymcp::Error("MeshBake", "Select a mesh with UV coordinates");
    auto low = mesh.vertices.front().position, high = low;
    std::size_t outside = 0;
    glm::vec2 first(0);
    for (const auto& vertex : mesh.vertices) {
        low = glm::min(low, vertex.position);
        high = glm::max(high, vertex.position);
        if (glm::any(glm::lessThan(vertex.uv, glm::vec2(0))) || glm::any(glm::greaterThan(vertex.uv, glm::vec2(1)))) {
            if (!outside++) first = vertex.uv;
        }
    }
    if (outside)
        throw cymcp::Error("MeshBake", std::to_string(outside) + " vertices have UVs outside the 0–1 tile, the first at (" + std::to_string(first.x) +
            ", " + std::to_string(first.y) + "). A bake needs a layout that never repeats. Add one with mesh.unwrap, on uv1 to keep these UVs, "
            "then bake with channel=uv1");
    const auto center = (low + high) * 0.5f;
    float radius = 0;
    for (const auto& vertex : mesh.vertices) radius = std::max(radius, glm::length(vertex.position - center));
    if (radius < 1e-8f) throw cymcp::Error("MeshBake", "The mesh has no surface");
    return {center, radius};
}

sx::MeshData convert_mesh(const Mesh& mesh, const BakeFrame& frame, glm::vec3 offset) {
    const auto& [center, radius] = frame;
    const auto point = [](glm::vec3 v) { return sx::float3{v.x, v.z, -v.y}; };
    sx::MeshData source;
    source.indices = mesh.indices;
    source.vertices.reserve(mesh.vertices.size());
    auto minimum = mesh.vertices.front().position, maximum = minimum;
    const auto transform = [&](glm::vec3 p) { return point((p + (offset - center)) / radius); };
    for (const auto& vertex : mesh.vertices) {
        minimum = glm::min(minimum, vertex.position);
        maximum = glm::max(maximum, vertex.position);
        source.vertices.push_back({transform(vertex.position), point(vertex.normal), {vertex.uv.x, 1.f - vertex.uv.y}});
    }
    const auto a = transform(minimum), b = transform(maximum);
    source.boundsMin = {a.x, a.y, b.z};
    source.boundsMax = {b.x, b.y, a.z};
    return source;
}

std::jthread watch_bake(const cymcp::Cancellation& cancellation, std::atomic_bool& cancelled) {
    return std::jthread([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            if (cancellation.cancelled() || cymcp::Clock::now() >= cancellation.deadline) {
                cancelled.store(true);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    });
}

void write_map(const std::filesystem::path& output, const std::vector<float>& values, int size, int channels,
               const cymcp::Cancellation& cancellation) {
    cancellation.check();
    std::vector<std::uint8_t> pixels;
    pixels.reserve(values.size());
    for (const auto value : values)
        pixels.push_back(static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f)));
    auto temporary = output;
    temporary += "." + cymcp::random_token(16) + ".tmp";
    try {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        const auto write = [](void* context, void* data, int count) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
        };
        const bool written = stbi_write_png_to_func(write, &file, size, size, channels, pixels.data(), size * channels);
        file.close();
        if (!written || !file) throw cymcp::Error("MeshBake", "Could not write the mesh-map PNG");
        cancellation.check();
        std::filesystem::rename(temporary, output);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

// Sample the same high-poly triangle and barycentric weights as the normal bake.
// Image rows start at the top. Base color filtering is done in linear light.
glm::vec4 sample_transfer(const TextureImage& image, glm::vec2 uv, bool srgb) {
    const auto at = [](int v,int side){return (v%side+side)%side;};
    const auto x=glm::fract(uv.x)*image.width-.5f, y=glm::fract(1.f-uv.y)*image.height-.5f;
    const auto ix=int(std::floor(x)), iy=int(std::floor(y));
    const auto pixel=[&](int a,int b) {
        const auto* p=image.rgba.data()+4*(std::size_t(at(b,image.height))*image.width+at(a,image.width));
        glm::vec4 c=glm::vec4(p[0],p[1],p[2],p[3])/255.f;
        if (srgb) for (int k=0;k<3;++k)
            c[k]=c[k]<=.04045f?c[k]/12.92f:std::pow((c[k]+.055f)/1.055f,2.4f);
        return c;
    };
    return glm::mix(glm::mix(pixel(ix,iy),pixel(ix+1,iy),x-ix),
                    glm::mix(pixel(ix,iy+1),pixel(ix+1,iy+1),x-ix),y-iy);
}

struct Transfer {
    std::vector<std::uint32_t> slots;
    std::vector<float> color,orm,masks,rgba,emission;
    void prepare(const Object& source, const Mesh& mesh, sx::BakeOptions& options) {
        const auto pixels=std::size_t(options.size)*options.size;
        bool need_uv=false, has_masks=false, emissive=false, normals=false;
        for (std::size_t f=0;f<mesh.face_count();++f)
            slots.insert(slots.end(),mesh.face_width(f)/3,mesh.slot(f));
        for (std::size_t i=0;i<source.material_count();++i) {
            if (std::ranges::find(slots,i)==slots.end()) continue;
            const auto& m=source.material_at(i);
            if (m.coating || (m.texture_files && !m.unpainted_textures))
                throw cymcp::Error("MeshBake","Flatten coatings and resolve missing images before PBR transfer");
            if (m.gltf && m.gltf->contains("bindings")) {
                for (const auto& [key,ref]:m.gltf->at("bindings").items()) {
                    const auto sampler=ref.value("sampler",cymcp::Json::object());
                    if (ref.value("texCoord",0)!=0 || ref.contains("extensions") ||
                        sampler.value("wrapS",10497)!=10497 || sampler.value("wrapT",10497)!=10497)
                        throw cymcp::Error("MeshBake","PBR transfer requires repeat sampling on untransformed UV0");
                }
            }
            need_uv |= bool(m.textures);
            emissive |= m.textures && m.textures->files.contains("emissive");
            normals |= m.textures && m.textures->files.contains("normal");
            has_masks |= m.textures && m.textures->files.contains("mesh_maps");
        }
        if (need_uv && !mesh.uv_present && !std::ranges::any_of(mesh.vertices,[](const auto& v){return v.uv!=glm::vec2{};}))
            throw cymcp::Error("MeshBake","Textured high poly has no UVs");
        const auto allocate=[&](std::vector<float>& layer) {
            layer.resize(pixels*4);
            options.projectedLayers.push_back(&layer);
        };
        allocate(color);
        allocate(orm);
        if (emissive) allocate(emission);
        if (normals) options.detailNormal=[this,&mesh,&source](std::uint32_t tri,float a,float b,float c,sx::float3 normal) {
            const auto& m=source.material_at(slots[tri]);
            if (!m.textures || !m.textures->files.contains("normal")) return normal;
            const auto* i=mesh.indices.data()+std::size_t(tri)*3;
            const auto& v=mesh.vertices[i[0]];
            const auto& u=mesh.vertices[i[1]];
            const auto& w=mesh.vertices[i[2]];
            const auto uv=a*v.uv+b*u.uv+c*w.uv;
            const auto du=u.uv-v.uv,dv=w.uv-v.uv;
            const float det=du.x*dv.y-du.y*dv.x;
            if (std::abs(det)<1e-14f) return normal;
            const glm::vec3 N(normal.x,-normal.z,normal.y);
            const auto e=u.position-v.position,f=w.position-v.position;
            auto T=(e*dv.y-f*du.y)/det;
            T-=N*glm::dot(N,T);
            if (glm::dot(T,T)<1e-16f) return normal;
            T=glm::normalize(T);
            auto B=glm::cross(N,T);
            if (glm::dot(B,(f*du.x-e*dv.x)/det)<0) B=-B;
            const auto sample=glm::vec3(sample_transfer(*m.textures->images[1],uv,false))*2.f-1.f;
            const auto d=T*sample.x+B*sample.y+N*sample.z;
            if (glm::dot(d,d)<1e-16f) return normal;
            const auto q=glm::normalize(d);
            return sx::float3{q.x,q.z,-q.y};
        };
        if (has_masks) allocate(masks);
        if (!mesh.colors.empty()) allocate(rgba);
        options.project=[this,&mesh,&source](std::size_t pixel,std::uint32_t tri,float a,float b,float c) {
            const auto& m=source.material_at(slots[tri]);
            const auto* i=mesh.indices.data()+std::size_t(tri)*3;
            const auto uv=a*mesh.vertices[i[0]].uv+b*mesh.vertices[i[1]].uv+c*mesh.vertices[i[2]].uv;
            const auto put=[&](auto& image,glm::vec4 value){
                for (int k=0;k<4;++k) image[4*pixel+k]=value[k];
            };
            auto albedo=m.textures?sample_transfer(*m.textures->images[0],uv,true):glm::vec4(1);
            albedo*=glm::vec4(m.render_color(),1);
            for (int k=0;k<3;++k) albedo[k]=albedo[k]<=.0031308f?12.92f*albedo[k]:1.055f*std::pow(albedo[k],1.f/2.4f)-.055f;
            put(color,albedo);
            if (!emission.empty()) {
                auto value=m.textures?sample_transfer(*m.textures->images[3],uv,true):glm::vec4(0,0,0,1);
                for (int k=0;k<3;++k) value[k]=value[k]<=.0031308f?12.92f*value[k]:1.055f*std::pow(value[k],1.f/2.4f)-.055f;
                put(emission,value);
            }
            auto packed=m.textures?sample_transfer(*m.textures->images[2],uv,false):glm::vec4(1);
            put(orm,packed*glm::vec4(1,m.render_roughness(),m.render_metallic(),1));
            if (!masks.empty()) put(masks,m.textures?sample_transfer(*m.textures->images[4],uv,false):glm::vec4(1,0,0,1));
            if (!rgba.empty()) put(rgba,a*mesh.colors[i[0]]+b*mesh.colors[i[1]]+c*mesh.colors[i[2]]);
        };
    }
};

} // namespace

cymcp::Json bake_shaderixel_maps(const Mesh& mesh, const std::filesystem::path& output, int resolution, int rays,
                                 const cymcp::Cancellation& cancellation, double edge_radius, double ao_distance) {
    if (output.extension() != ".png") throw cymcp::Error("ImageFormat", "Choose a .png mesh-map output");
    cancellation.check();
    const auto frame = reference_frame(mesh);
    const auto source = convert_mesh(mesh, frame, {});
    sx::MeshMapsOptions options;
    options.size = resolution;
    options.aoRays = rays;
    if (edge_radius > 0) options.edgeWidth = static_cast<float>(edge_radius / frame.radius);
    if (ao_distance > 0) options.aoDistance = static_cast<float>(ao_distance / frame.radius);
    std::atomic_bool cancelled{};
    auto watch = watch_bake(cancellation, cancelled);
    const auto maps = sx::BakeMeshMaps(source, options, nullptr, &cancelled);
    watch.request_stop();
    cancellation.check();
    if (!maps.ok) throw cymcp::Error("MeshBake", maps.error);
    write_map(output, maps.rgba, maps.size, 4, cancellation);
    return {{"edge_radius", options.edgeWidth * frame.radius}, {"ao_distance", options.aoDistance * frame.radius}};
}

// Both inputs are evaluated meshes. Use one low-poly reference frame so
// independent origins, nonuniform scales and small relief remain meaningful.
cymcp::Json bake_high_to_low(const Mesh& low, const Object& source, glm::vec3 offset,
                             const std::filesystem::path& directory, const cymcp::Json& params,
                             const cymcp::Cancellation& cancellation) {
    namespace fs = std::filesystem;
    using cymcp::Error;
    cancellation.check();
    const auto& high=*effective_mesh(source);
    if (low.indices.empty() || high.indices.empty()) throw Error("MeshBake", "Select two nonempty surfaces");
    if (fs::exists(directory) && (!fs::is_directory(directory) || !fs::is_empty(directory)))
        throw Error("MeshBake", "Choose a new or empty bake directory");
    const auto frame = reference_frame(low);
    const auto target = convert_mesh(low, frame, {});
    const auto detail = convert_mesh(high, frame, offset);
    sx::BakeOptions options;
    options.size = params.value("resolution", 1024);
    options.aoRays = params.value("rays", 16);
    options.front = params.value("front", .05f * frame.radius) / frame.radius;
    options.back = params.value("back", .05f * frame.radius) / frame.radius;
    if (params.contains("edge_radius")) options.edgeWidth = params.at("edge_radius").get<float>() / frame.radius;
    if (params.contains("ao_distance")) options.aoDistance = params.at("ao_distance").get<float>() / frame.radius;
    options.padding = params.value("padding", 16);
    options.strictUV = true;
    options.stabilizeNormals=params.value("stabilize_normals",false);
    Transfer transfer;
    if (params.value("transfer_material",false)) transfer.prepare(source,high,options);
    std::vector<float> misses;
    options.missMask=&misses;
    const auto distance=params.value("nearest_distance",0.f);
    std::unique_ptr<MeshSurface> nearby;
    std::vector<float> recovered;
    if (distance>0) {
        nearby=std::make_unique<MeshSurface>(effective_mesh(source));
        recovered.resize(std::size_t(options.size)*options.size);
        options.recover=[&](std::size_t texel,sx::float3& p,std::uint32_t& tri,float& a,float& b,float& c) {
            const auto pos=glm::vec3(p.x,-p.z,p.y)*frame.radius+(frame.center-offset);
            const auto hit=nearby->nearest(pos,distance);
            if (!hit) return false;
            const auto q=(hit->vertex.position+(offset-frame.center))/frame.radius;
            p={q.x,q.z,-q.y};
            tri=hit->triangle;
            a=hit->weights.x; b=hit->weights.y; c=hit->weights.z;
            recovered[texel]=1;
            return true;
        };
    }
    const bool directx = params.value("directx_normal", true);
    std::atomic_bool cancelled{};
    auto watch = watch_bake(cancellation, cancelled);
    auto maps = sx::BakeMeshes(target, &detail, options, nullptr, &cancelled);
    watch.request_stop();
    cancellation.check();
    if (!maps.ok) throw Error("MeshBake", maps.error);
    if (maps.misses == maps.texels)
        throw Error("MeshBake", "All projection rays missed. Check alignment, low-poly normals and front/back distances");
    if (!directx)
        for (std::size_t i = 1; i < maps.normal.size(); i += 3) maps.normal[i] = 1.f - maps.normal[i];

    cymcp::Json files = cymcp::Json::object();
    fs::create_directories(directory);
    const auto stage = directory / (".bake-" + cymcp::random_token(16));
    if (!fs::create_directory(stage)) throw Error("MeshBake", "Cannot create bake staging directory");
    std::vector<fs::path> published;
    try {
        const auto save = [&](const char* name, const std::vector<float>& data, int channels) {
            const auto leaf = std::string(name) + ".png";
            write_map(stage / leaf, data, maps.size, channels, cancellation);
            files[name] = cymcp::path_utf8(directory / leaf);
        };
        save("normal", maps.normal, 3);
        save("curvature", maps.curvature, 1);
        save("ao", maps.ao, 1);
        save("height", maps.height, 1);
        save("thickness", maps.thickness, 1);
        save("mesh_maps", maps.maps, 4);
        save("miss_mask", misses, 1);
        if (params.value("review_mask",false)) {
            // Shaderixel RGB mask. The blue channel compares matched triangle
            // areas only when the high and low still have identical connectivity.
            std::vector<float> review(misses.size()*3);
            for (std::size_t i=0;i<misses.size();++i) {
                review[3*i]=misses[i];
                if (!recovered.empty()) review[3*i+1]=recovered[i];
            }
            if (low.indices==high.indices) {
                const int size=maps.size;
                std::size_t samples=0;
                for (std::size_t j=0;j<low.indices.size();j+=3) {
                    if (!(j%4096)) cancellation.check();
                    auto area=[&](const Mesh& m) {
                        const auto v=[&](int k){return glm::dvec3(m.vertices[m.indices[j+k]].position);};
                        return glm::length(glm::cross(v(1)-v(0),v(2)-v(0)));
                    };
                    const auto a=area(low),b=area(high);
                    if (std::max(a,b)<=1.25*1.25*std::min(a,b)) continue;
                    auto texel=[&](int k) {
                        auto uv=low.vertices[low.indices[j+k]].uv;
                        return glm::dvec2(uv.x,1.-uv.y)*double(size);
                    };
                    const auto u=texel(0),v=texel(1),w=texel(2);
                    const auto det=[](auto p,auto q){return p.x*q.y-p.y*q.x;};
                    const double den=det(v-u,w-u);
                    if (!den) continue;
                    const auto lo=glm::clamp(glm::min(u,glm::min(v,w)),0.,double(size));
                    const auto hi=glm::clamp(glm::max(u,glm::max(v,w)),0.,double(size));
                    for (int y=int(lo.y);y<=int(hi.y)&&y<size;++y) for (int x=int(lo.x);x<=int(hi.x)&&x<size;++x) {
                        if (++samples>600000000) throw Error("MeshBake","Review mask exceeds raster budget");
                        const glm::dvec2 p(x+.5,y+.5);
                        const double s=det(v-p,w-p)/den,t=det(w-p,u-p)/den;
                        if (std::min({s,t,1-s-t})>=0) review[3*(y*size+x)+2]=1;
                    }
                }
            }
            save("review",review,3);
        }
        if (!recovered.empty()) save("nearest_mask",recovered,1);
        if (!transfer.emission.empty()) save("emissive",transfer.emission,4);
        if (!transfer.color.empty()) {
            save("base_color",transfer.color,4);
            save("orm",transfer.orm,4);
            if (!transfer.masks.empty()) save("source_mesh_maps",transfer.masks,4);
            if (!transfer.rgba.empty()) save("vertex_colors",transfer.rgba,4);
        }
        for (const auto& [key, file] : files.items()) {
            cancellation.check();
            const auto leaf = key + ".png";
            // copy_file fails on collisions, including a concurrent second bake.
            fs::copy_file(stage / leaf, directory / leaf);
            published.push_back(directory / leaf);
        }
        fs::remove_all(stage);
    } catch (...) {
        std::error_code ignored;
        for (const auto& file : published) fs::remove(file, ignored);
        fs::remove_all(stage, ignored);
        throw;
    }
    const auto mask=files.at("miss_mask");
    files.erase("miss_mask");
    return {{"maps", files}, {"miss_mask",mask}, {"resolution", maps.size}, {"texels", maps.texels}, {"misses", maps.misses},
            {"miss_ratio",double(maps.misses)/maps.texels},{"nearest_texels",std::count(recovered.begin(),recovered.end(),1.f)},
            {"front", options.front * frame.radius}, {"back", options.back * frame.radius},
            {"channel", params.value("channel", "uv")}, {"edge_radius", options.edgeWidth * frame.radius}, {"ao_distance", options.aoDistance * frame.radius},
            {"directx_normal", directx}, {"attached", false}, {"low_triangles", low.indices.size() / 3},
            {"high_triangles", high.indices.size() / 3}};
}

} // namespace meshshade
