// The editor keeps picking, gizmos and other overlays in its own Vulkan
// context. Only an up-to-date Cyveyl color buffer replaces the raster backing.
struct CyveylPreview {
    PaintCanvasTexture canvas;
    static constexpr int side=1536;
    struct Key {
        std::uint64_t stamp, revision, display;
        int w,h,animation,physics;
        std::string workspace;
        vec3 target;
        float yaw,pitch,distance;
        bool operator==(const Key&) const = default;
    };
    cymcp::Cancellation stop;
    std::future<std::shared_ptr<TextureImage>> pending;
    std::optional<Key> active, complete, failed;
    int submitted{}, ready{};
    ~CyveylPreview(){stop.cancel();}

    bool draw(Session& session,const Scene& scene,const ViewportState& view,const ViewRect& rect,
              bool enabled,bool wait,std::string& error) {
        if (!enabled || rect.width<64 || rect.height<64) {
            complete.reset();
            failed.reset();
            if (pending.valid()) stop.cancel();
            return false;
        }
        const float scale=std::min(1.f,side/std::max(rect.width,rect.height));
        const int w=std::max(64,int(rect.width*scale)), h=std::max(64,int(rect.height*scale));
        Key key{scene.document_stamp,scene.content_revision,scene.display_revision,w,h,view.animation_frame,
                view.physics_frame,view.workspace,view.target,view.yaw,view.pitch,view.distance};
        for (;;) {
            if (pending.valid() && (wait || pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)) {
                try {
                    const auto image=pending.get();
                    if (active==key && !stop.cancelled()) {
                        canvas.attach(side);
                        auto& tex=canvas.texture;
                        auto* pixels=static_cast<std::uint8_t*>(tex.GetPixels());
                        for (int y=0;y<h;++y)
                            std::copy_n(image->rgba.data()+4*w*y,4*w,pixels+4*side*y);
                        if (tex.Status==ImTextureStatus_Destroyed) tex.SetStatus(ImTextureStatus_WantCreate);
                        if (tex.Status!=ImTextureStatus_WantCreate) ImTextureDataQueueUpload(&tex,0,0,w,h);
                        complete=key;
                        ready=submitted;
                    }
                } catch (const std::exception& e) {
                    if (active==key && !stop.cancelled()) {
                        error=std::string("Cyveyl: ")+e.what();
                        failed=key;
                    }
                }
            }
            if (failed==key) {
                if (wait) throw std::runtime_error(error);
                return false;
            }
            if (pending.valid() || (complete==key && ready>=8)) break;
            submitted=wait || complete==key ? 8 : 1;
            active=key;
            stop={};
            pending=std::async(std::launch::async,[&session,scene,view,w,h,n=submitted,token=stop]() mutable {
                return session.cyveyl_frame(std::move(scene),view,w,h,n,token);
            });
            if (!wait) break;
        }
        if (complete!=key) return false;
        ImGui::GetBackgroundDrawList()->AddImage(canvas.texture.GetTexRef(),{rect.x,rect.y},
            {rect.x+rect.width,rect.y+rect.height},{.5f/side,.5f/side},{(w-.5f)/side,(h-.5f)/side});
        return true;
    }
};
