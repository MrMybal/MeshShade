// SPDX-License-Identifier: GPL-3.0-or-later
// Inside namespace meshshade in walk_sync.cpp. Inspect the actual cut and
// bent surfaces, after deck offsets, including joints between modules.
cymcp::Json Walk::check_hull(const std::string& module) const {
    using Report=cymcp::Json;
    if (!layout || !layout->building || !layout->building->envelope)
        throw std::runtime_error("Aucune coque associée à la visite.");
    const auto& env=*layout->building->envelope;
    struct Ref {unsigned module,part,triangle,face;};
    const bool referenceFrame=env.connections && layout->building->items==layout->building->source;
    std::vector<const WalkSculpt::Assembly*> contracts;
    std::vector<std::string> names;
    std::vector<WalkIntegrity::Triangle> geometry;
    std::vector<Ref> refs;
    env.each([&](auto& key,const Report& item){
        if (item.at("kind")!="hull" || (!module.empty() && module!=key)) return;
        auto id=unsigned(names.size());
        names.push_back(key);
        const auto* model=referenceFrame && !env.edits.contains(key)?&env.models->get(item):nullptr;
        contracts.push_back(model?model->assembly.get():nullptr);
        unsigned material=0;
        for (auto& index:item.at("parts")) {
            unsigned first=model?model->offsets.at(material)/3:0;
            ++material;
            auto slot=index.get<unsigned>();
            auto& obj=scene.objects.at(slot);
            if (parts.at(slot).hidden || !obj.mesh) continue;
            const auto& mesh=*obj.mesh;
            auto rot=glm::dquat(object_orientation(obj.rotation));
            for (unsigned j=0;j+2<mesh.indices.size();j+=3) {
                WalkIntegrity::Triangle t;
                for (unsigned k=0;k<3;++k) {
                    auto p=mesh.vertices.at(mesh.indices[j+k]).position;
                    if (model) {
                        auto at=3*first+j+k;
                        if (at>=model->corners.size() || glm::vec3(model->points[model->corners[at]])!=p)
                            throw std::runtime_error("Le registre de coque ne correspond pas à la visite.");
                    }
                    t[k]=glm::dvec3(obj.position)+rot*glm::dvec3(obj.scale*p);
                }
                geometry.push_back(t);refs.push_back({id,slot,j/3,first+j/3});
            }
        }
    });
    Report examples=Report::array(),external=Report::array();
    std::map<std::pair<unsigned,unsigned>,unsigned> joints;
    std::vector<unsigned> self(names.size());
    std::size_t crossings=0,overlaps=0,between=0;
    std::size_t matched=0,sameBody=0,joined=0;
    Report review=Report::array();
    for (auto hit:WalkIntegrity::crossings(geometry)) {
        auto a=refs[hit.a],b=refs[hit.b];
        const bool same=a.module==b.module;
        if (same) {
            ++self[a.module];
            if (auto* registry=contracts[a.module]) {
                if (registry->accepts(a.face,b.face)) ++matched;
                else {
                    if (registry->body.at(a.face)==registry->body.at(b.face)) ++sameBody;
                    if (review.size()<32)
                        review.push_back({{"id",names[a.module]},{"faces",{a.face,b.face}},
                                          {"bodies",{registry->body.at(a.face),registry->body.at(b.face)}}});
                }
            }
            if (hit.coplanar) ++overlaps; else ++crossings;
        } else {++between;++joints[std::minmax(a.module,b.module)];}
        auto& samples=same?examples:external;
        if (samples.size()<40) {
            auto describe=[&](Ref r){return Report{{"module",names[r.module]},{"part",r.part},{"triangle",r.triangle}};};
            samples.push_back({{"a",describe(a)},{"b",describe(b)},{"coplanar",hit.coplanar}});
        }
    }
    Report out={{"triangles",geometry.size()},{"modules",names.size()},{"crossings",crossings},
        {"overlaps",overlaps},{"within_modules",crossings+overlaps},{"between_modules",between},
        {"examples",std::move(examples)},{"joint_examples",std::move(external)}};
    if (module.empty()) {
        for (auto& [pair,n]:joints) out["joints"][names[pair.first]][names[pair.second]]=n;
        for (unsigned i=0;i<names.size();++i) out["counts"][names[i]]=self[i];
    }
    if (env.connections) {
        for (auto& [pair,n]:joints) {
            auto [i,j]=pair;
            if (contracts[i] && contracts[j] && env.connections->contains(names[i]) &&
                env.connections->at(names[i]).value(names[j],0u)==n) joined+=n;
        }
        out["assembly_pairs"]=matched;
        out["same_body_pairs"]=sameBody;
        out["registered_module_pairs"]=joined;
        out["unclassified_pairs"]=crossings+overlaps+between-matched-joined;
        out["review"]=std::move(review);
    }
    return out;
}
