// SPDX-License-Identifier: GPL-3.0-or-later
// Included next to the mesh integrity checks. An indexed, oriented reference
// skin has exactly two opposite uses of each seam, except at declared ports.
void WalkIntegrity::validate_skin(const Json& data,const Json& source) {
    auto require=[](bool pass) { if (!pass) throw cymcp::Error("InvalidWall","Raccord de coque ou ouverture de référence invalide."); };
    const auto& points=data.at("points"),&faces=data.at("faces"),&ports=data.at("ports"),&samples=data.at("samples");
    require(points.is_array() && points.size()<=100000 && faces.is_array() && !faces.empty() && faces.size()<=200000 &&
        ports.is_array() && ports.size()<=512 && samples.is_array() && !samples.empty() && samples.size()<=1024);
    auto xyz=[&](const Json& row,int start) {
        require(row.is_array() && row.size()==3u+start);
        for (int i=start;i<start+3;++i)
            require(row[i].is_number() && std::abs(row[i].get<double>())<=10000);
    };
    for (auto& p:points) xyz(p,0);
    for (auto& p:samples) {xyz(p,1);require(p[0].is_string());}
    using Edge=std::pair<unsigned,unsigned>;
    std::set<Edge> border,seen;
    std::set<std::string> owners;
    auto vertex=[&](const Json& k) {require(k.is_number_unsigned() && k<points.size());return k.get<unsigned>();};
    for (auto& f:faces) {
        require(f.is_array() && f.size()==4 && f[0].is_string());
        auto id=f[0].get<std::string>();
        require(source.contains(id) && source.at(id).at("kind")=="hull" && source.at(id).at("lining")=="sealed");
        owners.insert(id);
        unsigned a=vertex(f[3]);
        for (int i=1;i<=3;++i) {
            unsigned b=vertex(f[i]);
            require(a!=b && seen.emplace(a,b).second);
            if (!border.erase({b,a})) border.emplace(a,b);
            a=b;
        }
    }
    for (auto& [id,v]:source.items()) require(v.contains("lining")==owners.contains(id));
    std::set<unsigned> rim;
    for (auto& entry:ports) {
        require(entry.is_array() && entry.size()==2 && entry[0].is_string());
        auto& loop=entry[1];
        require(loop.is_array() && loop.size()>=3 && loop.size()<=4096);
        unsigned a=vertex(loop.back());
        for (auto& n:loop) {
            unsigned b=vertex(n);
            require(rim.insert(b).second && (border.erase({a,b}) || border.erase({b,a})));
            a=b;
        }
    }
    require(border.empty());
}
