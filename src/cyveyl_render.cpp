// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/session.hpp"
#include <cyveyl/Cyveyl.h>
#include <cyprisme/cook/Cooker.h>
#include "meshshade/workers.hpp"
#include <cymcp/process.hpp>
#include <cyveyl/scene/TextureManager.h>
#include <stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>

namespace {
using namespace meshshade;
using namespace cyveyl;
using cymcp::Json;
using Clock = std::chrono::steady_clock;
using Mode = renderer::RenderMode;
namespace fs = std::filesystem;

template<class Result>
auto take(Result result) {
    if (!result.isOk()) throw std::runtime_error(result.status().message);
    return result.takeValue();
}

void check(const Status& status) {
    if (!status.isOk()) throw std::runtime_error(status.message);
}

double ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// MeshShade: right-handed metres. Cyveyl: left-handed centimetres, +Z up.
// Reflect Y consistently for geometry, winding, normals, lights and camera.
cyskalyr::DVec3 world(glm::vec3 v) { return {100.0*v.x, -100.0*v.y, 100.0*v.z}; }

// A cutout participates in both ray traversal and shadows. For partial opacity,
// distribute coverage in texture space so it stays stable as the camera moves.
TextureImage decal_coverage(const TextureImage& src, float opacity) {
    TextureImage out;
    out.width=std::max(256u,src.width);
    out.height=std::max(256u,src.height);
    out.rgba.resize(std::size_t(out.width)*out.height*4);
    constexpr int bayer[]{0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    for (u32 y=0;y<out.height;++y) for (u32 x=0;x<out.width;++x) {
        const auto sx=std::size_t(x)*src.width/out.width, sy=std::size_t(y)*src.height/out.height;
        const auto p=&src.rgba[4*(sy*src.width+sx)];
        auto q=&out.rgba[4*(std::size_t(y)*out.width+x)];
        std::copy_n(p,3,q);
        q[3]=opacity*p[3]*16.f/255.f > bayer[4*(y%4)+x%4]+.5f ? 255 : 0;
    }
    return out;
}

struct HostBinding { u32 material; cyskalyr::DVec3 center; };

struct Bridge {
    scene::GpuScene& scene;
    scene::TextureManager& textures;
    using TileKey = std::pair<decltype(TextureSet::images), std::vector<float>>;
    std::map<TileKey, std::array<u32, 4>> maps;
    std::size_t triangles{}, batches{}, baked_coatings{};

    std::vector<HostBinding>& bindings;
    std::size_t decals{}, skipped{};

    float linear_image(const TextureImage& image) {
        const auto h=take(textures.createTextureRgba8(image.width,image.height,image.rgba,false,true,false));
        return float(textures.bindlessIndex(h));
    }

    // One point-sampled metadata tile per layered material. The descriptor
    // remains valid across camera changes, only its camera-relative origin moves.
    void host_layers(scene::MaterialBuilder& builder, const Material& m, const Mesh& mesh, glm::vec3& center) {
        const auto& p=m.parallax;
        const bool pom=p.depth>0 && m.textures && m.texture_files && m.texture_files->contains("height");
        const bool smart=m.shaderixel && m.shaderixel->at("layers").size()>1;
        if ((!pom && !smart) || mesh.vertices.empty()) return;
        auto lo=mesh.vertices.front().position, hi=lo;
        for (const auto& v:mesh.vertices) {
            lo=glm::min(lo,v.position);
            hi=glm::max(hi,v.position);
        }
        center=(lo+hi)*.5f;
        float radius=1e-8f;
        for (const auto& v:mesh.vertices) radius=std::max(radius,glm::length(v.position-center));
        using Row=std::array<float,4>;
        std::vector<Row> data(3);
        data[0]={pom?linear_image(*m.textures->images[8]):0.f,pom?p.depth:0.f,float(p.min_steps),float(p.max_steps)};
        const auto half=(hi-lo)*(.5f/radius);
        data[1]={smart && m.textures ? linear_image(*m.textures->images[4]) : -1.f,0.f,.01f/radius,0.f};
        data[2]={half.x,half.z,half.y,0.f};
        if (smart) {
            const auto& layers=m.shaderixel->at("layers");
            for (std::size_t i=1;i<std::min<std::size_t>(32,layers.size());++i) {
                const auto& l=layers[i];
                auto mask=l.value("mask",Json::object());
                const int type=mask.value("type",7);
                if (type>7 && type!=11 && type!=12) continue;
                auto rgb=l.at("color").get<std::array<float,3>>();
                data.push_back({rgb[0],rgb[1],rgb[2],l.at("rough").get<float>()});
                data.push_back({l.at("metal").get<float>(),float(type),mask.value("invert",false)?1.f:0.f,mask.value("dir",0.f)});
                data.push_back({mask.value("amount",.5f),mask.value("contrast",4.f),mask.value("noise",.3f),mask.value("scale",6.f)});
                data.push_back({mask.value("seed",0.f),0,0,0});
                data[1][1]+=1.f;
            }
        }
        const auto bytes=std::span<const u8>(reinterpret_cast<const u8*>(data.data()),data.size()*sizeof(Row));
        auto h=take(textures.createTextureRgba8(4,static_cast<u32>(data.size()),bytes,false,false,false));
        builder.sampler(textures.defaultPbrSamplerIndex()).hostMaterial(1);
        builder.mat.thinFilmParams.x=float(textures.bindlessIndex(h));
    }

    scene::GpuMaterial material(const Material& m,const Mesh& mesh,const std::optional<Decal>& decal,glm::vec3& center) {
        const auto color = m.coating ? glm::vec3(1) : m.render_color();
        scene::MaterialBuilder builder;
        builder.baseColor(color.r, color.g, color.b)
            .roughness(m.coating ? 1.f : m.render_roughness()).metallic(m.coating ? 1.f : m.render_metallic());
        if (m.textures) {
            // Different instances of a parent can share textures but have different parameters.
            const float glow = m.coating ? std::max(1.f, m.coating->values.back()) : 1.f;
            TileKey key{m.textures->images, {}};
            if (m.coating) {
                const auto& c = *m.coating;
                const auto tint = m.render_color();
                key.second = {tint.r, tint.g, tint.b, m.render_roughness(), m.render_metallic(),
                              c.alloy.r, c.alloy.g, c.alloy.b, c.oxide.r, c.oxide.g, c.oxide.b, c.vertex_wear};
                key.second.insert(key.second.end(), c.values.begin(), c.values.end());
            }
            if (decal) key.second.push_back(decal->opacity);
            auto [entry, fresh] = maps.try_emplace(std::move(key));
            auto& indices = entry->second;
            if (fresh) {
                if (m.coating) ++baked_coatings;
                const auto tile = m.coating ? flatten_coating(m, {}, glow) : *m.textures;
                const auto& images = tile.images;
                for (u32 i = 0; i < indices.size(); ++i) {
                    if (!images[i]) continue;
                    std::optional<TextureImage> coverage;
                    if (decal && i==0) coverage=decal_coverage(*images[i],decal->opacity);
                    const auto& img = coverage?*coverage:*images[i];
                    // MeshShade samples the image with 1-v but builds its tangent frame
                    // from v. Cyveyl derives both from the flipped UV, reversing B.
                    std::vector<std::uint8_t> flipped;
                    if (i == 1) {
                        flipped = img.rgba;
                        for (std::size_t green = 1; green < flipped.size(); green += 4)
                            flipped[green] = 255 - flipped[green];
                    }
                    const auto& pixels = i == 1 ? flipped : img.rgba;
                    auto handle = take(textures.createTextureRgba8(img.width, img.height, pixels,
                                                                  i == 0 || i == 3, true, false));
                    indices[i] = textures.bindlessIndex(handle);
                }
            }
            builder.sampler(textures.defaultPbrSamplerIndex());
            builder.albedoTexture(indices[0]);
            builder.normalTexture(indices[1]);
            builder.ormTexture(indices[2]);
            builder.emission(glow, glow, glow).emissiveTexture(indices[3]);
        }
        if (decal) builder.flags(cyprisme::SurfaceFlags::AlphaMasked | cyprisme::SurfaceFlags::DoubleSided);
        host_layers(builder,m,mesh,center);
        return builder.build();
    }

    void add(const Object& object) {
        if (!object.visible) return;
        if (object.decal && (!object.material.textures || object.decal->opacity<=0)) return;
        if (object.decal) ++decals;
        const auto& mesh = *render_mesh(object);
        std::vector<std::vector<u32>> groups(object.material_count());
        std::size_t start = 0;
        for (std::size_t f = 0; f < mesh.face_count(); ++f) {
            auto& group = groups.at(mesh.slot(f));
            const auto end = start + mesh.face_width(f);
            group.insert(group.end(), mesh.indices.begin() + start, mesh.indices.begin() + end);
            start = end;
        }
        std::vector<u32> remap(mesh.vertices.size(), UINT32_MAX);
        for (std::size_t slot = 0; slot < groups.size(); ++slot) {
            const auto& group = groups[slot];
            if (group.empty()) continue;
            glm::vec3 center{};
            const auto descMaterial=material(object.material_at(slot),mesh,object.decal,center);
            const auto mat=scene.addMaterial(descMaterial);
            cyprisme::RawMesh raw;
            raw.indices.reserve(group.size());
            for (const auto index : group) {
                auto& local = remap.at(index);
                if (local == UINT32_MAX) {
                    local = static_cast<u32>(raw.positions.size());
                    const auto& v = mesh.vertices[index];
                    auto p=v.position;
                    if (object.decal) {
                        // Projectors already include their physical bias. Independent
                        // mesh decals get the same offset along their surface normals.
                        const auto& d=*object.decal;
                        p+=v.normal*((d.target?0.f:d.offset)+std::clamp(d.order,-100,100)*1e-6f);
                    }
                    raw.positions.push_back({100*p.x,-100*p.y,100*p.z});
                    raw.normals.push_back({v.normal.x, -v.normal.y, v.normal.z});
                    raw.uv0.push_back({v.uv.x, 1.f - v.uv.y});
                }
                raw.indices.push_back(local);
            }
            for (auto index : group) remap[index] = UINT32_MAX;
            for (std::size_t i = 0; i < group.size(); i += 3) std::swap(raw.indices[i+1], raw.indices[i+2]);
            if (object.decal) {
                raw.materials.push_back({"Decal",cyprisme::SurfaceFlags::AlphaMasked | cyprisme::SurfaceFlags::DoubleSided});
                raw.submeshes.push_back({0,0,static_cast<u32>(raw.indices.size())});
            }
            cyprisme::CookSettings cook{};
            // The default drops triangles below half a square millimetre and leaves holes in small fillets.
            cook.clean.degenerateAreaEpsilon = 0;
            cook.buildRtMetadata = true;
            cook.workerThreadCount = group.size() < 30000 ? 1u : 0u;
            auto cooked = take(cyprisme::cookMesh(raw, cook));
            skipped += std::size_t(cooked.cleanStats.removedDegenerateTriangles) + cooked.cleanStats.removedInvalidTriangles;
            auto asset = std::move(cooked.asset);
            const auto handle = take(scene.uploadAsset(asset, object.name));
            ++batches;
            triangles += group.size() / 3 * object.array_count;
            for (u32 copy = 0; copy < object.array_count; ++copy) {
                scene::InstanceDesc desc{};
                desc.mesh = handle;
                desc.worldPos = world(object.position + static_cast<float>(copy) * object.array_step);
                desc.materialIndex = mat;
                if ((descMaterial.surfaceFlags>>16u)==1u) {
                    if (copy) desc.materialIndex=scene.addMaterial(descMaterial);
                    bindings.push_back({desc.materialIndex,world(center+object.position+float(copy)*object.array_step)});
                }
                take(scene.addInstance(desc));
            }
        }
    }

    void lights(const Scene& source) {
        scene::GpuSkyParams sky{};
        sky.zenithColorAndScale.w = source.sky;
        sky.sunDirAndIntensity.w = 0;
        for (const auto& l : source.lights) {
            if (l.kind == "off" || l.intensity <= 0) continue;
            scene::LightDesc light{};
            light.intensity = l.intensity;
            light.color = {l.color.r, l.color.g, l.color.b};
            light.castShadows = true;
            if (l.kind == "sun") {
                light.type = scene::LightType::Directional;
                light.direction = {l.vector.x, -l.vector.y, l.vector.z};
                if (sky.sunDirAndIntensity.w == 0)
                    sky.sunDirAndIntensity = {l.vector.x, -l.vector.y, l.vector.z, l.intensity};
            } else {
                light.type = l.kind == "area" ? scene::LightType::AreaSphere : scene::LightType::Point;
                light.radius = std::max(0.01f, l.radius * 100);
                light.worldPos = world(l.vector);
            }
            scene.addLight(light);
        }
        scene.setSkyParams(sky);
    }
};

void save_png(const fs::path& path, int width, int height, const void* pixels) {
    auto tmp = path;
    tmp += "." + cymcp::random_token(16) + ".tmp";
    try {
        std::ofstream output(tmp, std::ios::binary);
        auto write = [](void* stream, void* bytes, int size) {
            static_cast<std::ofstream*>(stream)->write(static_cast<const char*>(bytes), size);
        };
        bool ok = stbi_write_png_to_func(write, &output, width, height, 4, pixels, width*4) != 0;
        output.close();
        if (!ok || !output) throw std::runtime_error("Cannot write PNG");
        fs::rename(tmp, path);
    } catch (...) {
        std::error_code ec;
        fs::remove(tmp, ec);
        throw;
    }
}

struct Engine {
    std::unique_ptr<rhi::Device> device;
    shader::ShaderSystem shaders;
    renderer::Renderer renderer;
    std::unique_ptr<scene::TextureManager> textures;
    scene::GpuScene scene;
    std::vector<HostBinding> bindings;
    std::size_t triangles{}, batches{}, map_count{}, baked_coatings{}, decals{}, skipped{};

    static auto open_device() {
        rhi::DeviceDesc desc{};
        desc.applicationName = "MeshShade Cyveyl";
        desc.enableValidation = false;
        desc.headless = true;
        auto gpu = take(rhi::createVulkanDevice(desc));
        if (!gpu->capabilities().hasRayQuery)
            throw std::runtime_error("Cyveyl requires Vulkan ray queries. Use MeshShade Path tracing with software BVH.");
        return gpu;
    }

    explicit Engine(const fs::path& spv)
        : device(open_device()), shaders(device.get()), scene(*device) {
        check(renderer.initialize(*device, shaders, {spv, spv, 512u}));
    }
};

Json render(std::unique_ptr<Engine>& engine, const fs::path& resources, const Json& options) {
    const auto start = Clock::now();
    const auto mode = options.at("mode").get<std::string>();
    const bool realtime = mode == "cyveyl_rt";
    if (!realtime && mode != "cyveyl_pt") throw std::invalid_argument("Unknown Cyveyl renderer");
    const auto path = path_of(options.at("path"));
    const int width = options.value("width", 1280), height = options.value("height", 720);
    const int samples = options.value("samples", realtime ? 4 : 16);
    const int bounces = options.value("bounces", realtime ? 2 : 4);
    const bool viewport=options.value("viewport",false);
    if (path.extension() != (viewport?".rgba":".png") || width < 64 || height < 64 || width > 4096 || height > 4096 ||
        samples < 1 || samples > 64 || bounces < 1 || bounces > 8)
        throw std::invalid_argument("Invalid Cyveyl render settings");
    const auto w = static_cast<u32>(width), h = static_cast<u32>(height);
    Session session(resources);
    const bool reuse = !options.contains("document");
    if (reuse && !engine) throw std::runtime_error("No Cyveyl scene in this session");
    if (!reuse) session.tools().invoke("scene.open", {{"path", options.at("document")}});
    session.tools().invoke("view.set", options.at("view"));
    const auto view = session.viewport();
    const auto loaded = Clock::now();

    const bool warm = !!engine;
    if (!engine) engine = std::make_unique<Engine>(resources / "cyveyl");
    auto& device = engine->device;
    auto& renderer = engine->renderer;
    auto& scene = engine->scene;
    renderer.resetTemporalHistory();
    const auto initialized = Clock::now();
    if (!reuse) {
        scene.clear();
        engine->textures = std::make_unique<scene::TextureManager>(*device);
        check(engine->textures->initialize());
        engine->bindings.clear();
        Bridge bridge{scene, *engine->textures, {},0,0,0,engine->bindings};
        const auto source = session.snapshot();
        for (const auto& object : source.objects) bridge.add(object);
        if (!bridge.triangles) throw std::invalid_argument("Cyveyl needs a visible mesh");
        bridge.lights(source);
        engine->triangles = bridge.triangles;
        engine->skipped = bridge.skipped;
        engine->batches = bridge.batches;
        engine->decals = bridge.decals;
        engine->baked_coatings = bridge.baked_coatings;
        engine->map_count = bridge.maps.size();
    }
    const auto eye = view.target + view.distance * glm::vec3{std::cos(view.yaw)*std::cos(view.pitch),
        std::sin(view.yaw)*std::cos(view.pitch), std::sin(view.pitch)};
    const auto cameraOrigin=world(eye);
    for (const auto& binding:engine->bindings) {
        auto mat=scene.materials().at(binding.material);
        const auto& c=binding.center;
        mat.fuzzColorWeight={float(c.x-cameraOrigin.x),float(c.y-cameraOrigin.y),float(c.z-cameraOrigin.z),0.f};
        scene.updateMaterial(binding.material,mat);
    }
    scene::Camera cam;
    cam.setPerspective(37.f*3.14159265f/180.f, w, h, std::min(2.f, view.distance * 10));
    cam.lookAt(world(eye), world(view.target));

    rhi::TextureDesc color{};
    color.extent = {w, h, 1};
    color.format = rhi::Format::RGBA8_UNORM;
    color.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::TransferSrc;
    const auto target = take(device->createTexture(color));
    rhi::BufferDesc read{};
    read.size = static_cast<u64>(w)*h*4u;
    read.usage = rhi::BufferUsage::TransferDst;
    read.memory = rhi::MemoryUsage::GpuToCpu;
    read.registerBindless = false;
    const auto buffer = take(device->createBuffer(read));
    renderer::RenderTargetDesc rt{};
    rt.colorTarget = target;
    rt.extent = {w, h};
    rt.format = color.format;
    rt.finalLayout = rhi::TextureLayout::TransferSrc;

    renderer::RenderSettings settings{};
    settings.mode = realtime ? Mode::PathTraceRealtime : Mode::PathTraceOffline;
    settings.realtimePathTracer = renderer::RealtimePathTracer::RestirPt;
    settings.maxBounces = static_cast<u32>(bounces);
    settings.restirPtFireflyClamp = 8.f;
    settings.enableSvgf = realtime && options.value("denoise", true);
    settings.enableTaa = realtime;
    settings.enableAutoExposure = false;
    // The same display curve as the raster and path renderers. AgX lifts dark tones and holds back bright ones.
    settings.toneMapper = options.value("tone", "aces") == "agx" ? renderer::ToneMapOperator::AgX : renderer::ToneMapOperator::ACES;
    settings.enableBloom = false;
    settings.enableGtao = false;
    settings.enableShadows = false;
    settings.enableLocalShadows = false;
    settings.enableScreenSpaceRefraction = false;
    const auto ready = Clock::now();
    int frames = 0;
    for (int done = 0; done < samples; ) {
        settings.resetAccumulation = done == 0;
        settings.samplesPerPixel = realtime ? 1u : static_cast<u32>(std::min(samples - done, 16));
        check(renderer.renderFrame(scene, cam, rt, settings));
        if (renderer.lastFrameGraphStats().effectiveMode != settings.mode)
            throw std::runtime_error("Cyveyl could not activate the requested path tracer. Check GPU and shaders.");
        done += static_cast<int>(settings.samplesPerPixel);
        ++frames;
    }
    if (!realtime && renderer.pathTraceAccumulatedSamples() != static_cast<u32>(samples))
        throw std::runtime_error("Cyveyl accumulation reset unexpectedly");
    const auto traced = Clock::now();
    auto cmd = take(device->beginCommandList(rhi::QueueType::Graphics));
    rhi::BufferTextureCopyRegion region{};
    region.textureExtent = color.extent;
    cmd->copyTextureToBuffer(target, rhi::TextureLayout::TransferSrc, buffer, region);
    check(device->submitAndWait(std::move(cmd)));
    const auto* mapped = static_cast<const std::byte*>(take(device->bufferInfo(buffer)).mappedData);
    if (!mapped) throw std::runtime_error("Cannot map Cyveyl framebuffer");
    // Mapped memory can be uncached. Encoding straight from it is tens of times slower.
    const std::vector<std::byte> pixels(mapped, mapped + read.size);
    if (viewport) {
        std::ofstream out(path,std::ios::binary|std::ios::trunc);
        out.write(reinterpret_cast<const char*>(pixels.data()),read.size);
        out.close();
        if (!out) throw std::runtime_error("Cannot transfer Cyveyl viewport frame");
    } else save_png(path, width, height, pixels.data());
    device->destroyBuffer(buffer);
    device->destroyTexture(target);
    auto elapsed = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const auto& stats = renderer.lastFrameGraphStats();
    return {{"path", cymcp::path_utf8(path)}, {"gpu", device->capabilities().deviceName},
        {"width", w}, {"height", h}, {"samples", samples}, {"frames", frames}, {"bounces", bounces},
        {"triangles", engine->triangles}, {"skipped_triangles", engine->skipped}, {"batches", engine->batches}, {"texture_sets", engine->map_count},
        {"decals", engine->decals}, {"host_materials", engine->bindings.size()}, {"scene_reused", reuse}, {"baked_coatings", engine->baked_coatings},
        {"denoised", settings.enableSvgf}, {"warm", warm},
        {"backend", realtime ? (stats.usedRestirPt ? "cyveyl-restir-pt" : "cyveyl-restir-di-gi") :
                               (stats.usedHardwareRtPipeline ? "cyveyl-offline-rt" : "cyveyl-offline-ray-query")},
        {"timing_ms", {{"load", elapsed(start, loaded)}, {"init", elapsed(loaded, initialized)},
                       {"prepare", elapsed(initialized, ready)}, {"frames", elapsed(ready, traced)},
                       {"readback_png", ms(traced)}, {"total", ms(start)}}}};
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 2 || fs::path(argv[1]) != "--render-stream") return 2;
    const auto resources = fs::absolute(argv[0]).parent_path() / "resources";
    std::unique_ptr<Engine> engine;
    std::string line;
    while (std::getline(std::cin, line)) {
        Json response;
        try {
            response["result"] = render(engine, resources, cymcp::parse_json(line));
        } catch (const std::exception& e) {
            response["error"] = to_utf8(e.what());
        }
        std::cout << "MeshShadeResult " << response.dump() << std::endl;
        if (response.contains("error")) return 1;
    }
    return 0;
}
