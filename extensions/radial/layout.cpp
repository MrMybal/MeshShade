// SPDX-License-Identifier: GPL-3.0-or-later
#include "meshshade/construction.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace meshshade {
namespace {
using namespace construction;
constexpr vec3 teal{.12f,.58f,.63f}, blue{.27f,.43f,.78f}, mint{.28f,.68f,.47f};
constexpr double rad=std::numbers::pi/180.;
void append_part(Mesh& dst,Mesh part,double angle,dvec3 offset={}) {
    const auto base=static_cast<unsigned>(dst.vertices.size());
    for (auto v : part.vertices) {
        v.position=vec3(rotate_z(dvec3(v.position),angle)+offset);
        v.normal=vec3(rotate_z(dvec3(v.normal),angle));
        dst.vertices.push_back(v);
    }
    for (auto i:part.indices) dst.indices.push_back(i+base);
}
void radial_box(Mesh& dst,double a,dvec3 size,dvec3 centre) {
    append_part(dst,box(size),a,rotate_z(centre,a));
}
void quad(Mesh& m,dvec3 a,dvec3 b,dvec3 c,dvec3 d) {
    const auto first=static_cast<unsigned>(m.vertices.size());
    const auto n=vec3(glm::normalize(glm::cross(b-a,c-a)));
    m.vertices.push_back({vec3(a),n,{0,0}});
    m.vertices.push_back({vec3(b),n,{1,0}});
    m.vertices.push_back({vec3(c),n,{1,1}});
    m.vertices.push_back({vec3(d),n,{0,1}});
    for (unsigned i:{0u,1u,2u,0u,2u,3u}) m.indices.push_back(first+i);
}
// A solid sector of a 24-sided floor. Coordinates are apothems.
void sector(Mesh& m,double a,double r,double R,double z,double t,bool hatch=false) {
    const auto wedge=[&](double l,double h,int side) {
        double f=std::tan(7.5*rad);
        const auto p=[&](double x,int s) {
            double y=s*x*f;
            if (side && side!=s) y=side*8.;
            return rotate_z({x,y,z},a);
        };
        dvec3 up{0,0,t},q[]={p(l,-1),p(h,-1),p(h,1),p(l,1)};
        quad(m,q[0],q[1],q[2],q[3]);
        quad(m,q[3]-up,q[2]-up,q[1]-up,q[0]-up);
        for (int i=0;i<4;i++) {
            const auto u=q[i],v=q[(i+1)%4];
            quad(m,u-up,v-up,v,u);
        }
    };
    if (hatch) {wedge(r,65,0);wedge(65,77,1);wedge(65,77,-1);wedge(77,R,0);}
    else wedge(r,R,0);
}

void build_core(Layout& b,Station& station) {
    const auto& cfg=b.spec.at("core");
    const double opening=number(cfg.at("width"),5,110),height=number(cfg.at("height"),10,42);
    const auto& craft=cfg.at("craft");
    const dvec3 size{number(craft.at(0),1,200),number(craft.at(1),1,200),number(craft.at(2),1,100)};
    const double altitude=number(cfg.at("elevation"),-40,30);
    auto point=[](double a,double x,double y=0.,double z=-40.) {return rotate_z({x,y,z},a);};
    auto walk=[&](std::string id,std::string kind,std::string arm,dvec3 a,dvec3 end,double width) {
        WalkLeg leg{id,kind,arm,a,end,width};
        if (kind=="bridge" && a.z>0) {leg.platform="liftPlatform";leg.platform_delta=66.;}
        if (kind=="watch") {leg.platform="expressPlatform";leg.platform_delta=56.;}
        station.walks.push_back(std::move(leg));
    };
    auto put=[&](std::string key,std::string role,Mesh m,vec3 color) {
        b.put("core."+key,"Noyau/"+role,role,std::move(m),dvec3(0),color);
    };
    auto disk=[&](double radius,double z,double thick) {
        std::vector<vec2> rim;
        for (int i=0;i<48;i++) rim.emplace_back(radius*std::cos(i*7.5*rad),radius*std::sin(i*7.5*rad));
        Mesh m;
        append_part(m,extrude(std::move(rim),thick),0,{0,0,z-thick*.5});
        return m;
    };
    Mesh hall,ring,separation,mark,lower,cap,floor,aprons,posts,lights,roof,bridge,shaft,upper,rails,express,instruments;
    Mesh collar,inlays,ports;
    const auto u=std::tan(7.5*rad);
    for (int j=0;j<24;++j) {
        const double a=j*15*rad;
        const int rel=j%8;
        const auto tag=std::to_string(j);
        sector(hall,a,6.14,90,-40,.45);
        sector(ring,a,90,100,-40,.45);
        sector(cap,a,1,100,-34.55,.45,rel==4);
        sector(floor,a,1,101,-26,.55,rel==4);
        sector(mark,a,94.35,95.65,-39.96,.04);
        const bool access=rel==0 || rel==2 || rel==6;
        for (double s:{-1.,1.}) {
            double lo=access?2.5:0,hi=90*u;
            radial_box(separation,a,{.4,hi-lo,1.15},{90,s*(hi+lo)*.5,-39.425});
            radial_box(separation,a,{.4,.4,5},{90,s*(hi-.3),-37.5});
            lo=rel==0?6:0;hi=100*u;
            radial_box(separation,a,{.32,hi-lo,5},{100.16,s*(hi+lo)*.5,-37.5});
            if (access) radial_box(mark,a,{4,.35,.08},{90,2.1*s,-39.96});
        }
        walk("ring."+tag,"ring","",point(a,95,-95*u),point(a,95,95*u),2.4);
        if (access) walk("access."+tag,"access","",point(a,85),point(a,95),3.7);
        if (rel==4) {
            Mesh lift;
            for (double s:{-1.,1.}) {
                radial_box(lift,a,{12,.36,8.5},{71,s*8.18,-30.75});
                radial_box(lift,a,{.36,16.72,8.5},{71+s*6.18,0,-30.75});
            }
            put("shaft"+tag,"shaft",std::move(lift),steel);
            Mesh hatch;
            radial_box(hatch,a,{11.99,15.99,.55},{71,0,-26.275});
            put("hatch"+tag,"deck",std::move(hatch),saffron);
            b.f.cuts.push_back({{"slab","core.deck"},{"reservation","core.shaft"+tag},
                {"yaw_deg",j*15},{"local_bounds",{65,-8,77,8}},{"z",{-35,-26}}});
        }
        if (rel==0 || rel==1 || rel==7) {
            radial_box(posts,a,{1,202*u,43},{101.5,0,-4.5});
            radial_box(lights,a,{.5,201*u,1},{100.65,0,9});
        }
    }
    append_part(floor,disk(1.02,-26,.55),0);
    append_part(cap,disk(1.02,-34.55,.45),0);
    put("hall","hall",std::move(hall),steel);
    put("ring","ring",std::move(ring),ivory);
    put("barriers","barrier",std::move(separation),steel);
    put("guides","guides",std::move(mark),teal);
    put("hallRoof","canopy",std::move(cap),ivory);
    put("deck","deck",std::move(floor),steel);
    put("roof","crown",disk(105,20,3.55),ivory);
    Mesh lookout,car;
    for (int j=0;j<24;++j) {
        sector(lookout,j*15*rad,4.5,50.,82,.65);
        sector(car,j*15*rad,.1,4.4996,26,.36);
    }
    append_part(car,disk(.102,26,.36),0);
    put("lookout","lookout",std::move(lookout),steel);
    put("expressCar","expressPlatform",std::move(car),saffron);
    put("lookoutRoof","crown",disk(52,90,1.35),ivory);
    for (int j=0;j<3;j++) {
        const auto arm=b.spec.at("arms").at(j).at("id").get<std::string>();
        const double a=120*j*rad,g=a+60*rad;
        const auto entry=60+120*j;
        for (int k=0;k<3;++k) if (k!=j) {
            const auto exit=60+120*k;
            station.flights.push_back({"flight."+std::to_string(entry)+"."+std::to_string(exit),
                double(entry),double(exit),altitude,630.,number(cfg.at("seconds"),1,600),size});
        }
        radial_box(aprons,g,{66,110,.6},{117,0,-26.3});
        radial_box(roof,g,{63,110,3.55},{118.5,0,18.225});
        for (double s:{-1.,1.}) {
            const double w=(114.-opening)*.5;
            radial_box(posts,g,{54,w,42.4},{123,s*(opening+w)*.5,-4.8});
            radial_box(lights,g,{2,w,42.4},{151,s*(opening+w)*.5,-4.8});
            radial_box(lights,g,{47,1.3,.09},{124,s*(opening*.5-2),-25.955});
        }
        radial_box(roof,g,{55,114,46-height},{123,0,-25.6+height+(46-height)*.5});
        radial_box(ports,g,{62,opening,.4},{121,0,-25.8});
        for (double s:{-1.,1.}) {
            radial_box(collar,a,{29,29,39},{106,s*31.5,-4.5});
            radial_box(collar,a,{30,26,4},{106,s*30.,17.});
            radial_box(inlays,a,{19,5,1.3},{108,s*23.,19.5});
            for (int n=0;n<6;n++) {
                radial_box(inlays,g,{3.5,5,.3},{104.+n*8,s*46.,20.6});
                radial_box(inlays,g,{2,76,.8},{104.+n*8,0,20.35});
            }
        }
        radial_box(lights,g,{2,114,46-height},{151,0,-25.6+height+(46-height)*.5});
        radial_box(lower,a,{107,12,.45},{153.5,0,-40.225});
        radial_box(lower,a,{6,1,.45},{110,6.5,-40.225});
        Mesh platform;
        radial_box(platform,a,{5.9992,5.9992,.45},{110,10,-40.225});
        put("car"+std::to_string(j),"liftPlatform",std::move(platform),saffron);
        radial_box(bridge,a,{70,12,.4},{135,0,-33.8});
        radial_box(upper,a,{114,8,.35},{57,0,25.825});
        radial_box(upper,a,{6,3,.35},{110,5.5,25.825});
        for (double sign:{-1.,1.}) {
            for (double z:{-40.,26.}) {
                const double start=z<0?100:7,end=z<0?170:114,w=z<0?6:4;
                radial_box(rails,a,{107-start,.36,1.2},{(107+start)*.5,sign*(w+.18),z+.6});
                radial_box(rails,a,{end-113,.36,1.2},{(113+end)*.5,sign*(w+.18),z+.6});
            }
            radial_box(shaft,a,{.4,6,71},{110+3.2*sign,10,-4.5});
            radial_box(shaft,a,{.4,.4,71},{110+2.7*sign,12.5,-4.5});
        }
        radial_box(shaft,a,{6,.3,71},{110,13.15,-4.5});
        radial_box(shaft,a,{6,.3,60},{110,6.85,-4});
        radial_box(express,a,{.5,6.9,51},{6,0,56.5});
        radial_box(express,g,{.5,6.9,62},{6,0,57});
        radial_box(instruments,g,{8,14,2},{36,0,83});
        walk(arm+".hall","branch",arm,point(a,95),point(a,185),3.6);
        walk(arm+".lower","bridge",arm,point(a,110),point(a,110,10),2.4);
        walk(arm+".lift","elevator",arm,point(a,110,10),point(a,110,10,26),2.4);
        walk(arm+".upper","bridge",arm,point(a,110,10,26),point(a,110,0,26),2.4);
        walk(arm+".sky","gallery",arm,point(a,110,0,26),point(a,0,0,26),2.4);
        walk(arm+".watch","watch",arm,point(a,0,0,82),point(a,46,0,82),2.4);
    }
    for (int j=0;j<36;++j) {
        radial_box(instruments,j*10*rad,{1,1,7.2},{50,0,85.6});
        radial_box(instruments,j*10*rad,{2,8.6,1},{49,0,82.5});
        radial_box(roof,j*10*rad,{5,12,1.8},{82,0,20.9});
    }
    walk("core.express","elevator","",{0,0,26},{0,0,82},3.6);
    put("branch","bridge",std::move(lower),ivory);
    put("collar","hull",std::move(collar),steel);
    put("signal","crown",std::move(inlays),saffron);
    put("thresholds","deck",std::move(ports),dark);
    put("branchRoof","canopy",std::move(bridge),steel);
    put("rails","barrier",std::move(rails),teal);
    put("shafts","accessLift",std::move(shaft),saffron);
    put("sky","sky",std::move(upper),teal);
    put("express","tower",std::move(express),ivory);
    put("control","tower",std::move(instruments),teal);
    put("aprons","deck",std::move(aprons),steel);
    put("portals","portal",std::move(posts),dark);
    put("beacons","beacon",std::move(lights),saffron);
    put("fascia","crown",std::move(roof),steel);
}

bool shared(const std::string& id) {
    return id=="feed" || id.starts_with("feed.") || id=="lift" || id=="align" ||
           id=="pickup" || id=="base" || id=="upper" || id=="tri";
}

Json& property_owner(Json& model,const std::string& id,const std::string& field) {
    static const std::map<std::string,std::set<std::string>> allowed{
        {"openings",{"width","center_from_start","height","sill","open"}},
        {"links",{"enabled","offset","width"}},{"walls",{"thickness","height"}},
        {"nodes",{"x","y","extension","trim_x","trim_y"}},{"profiles",{"x","y","height"}},
        {"routes",{"seconds"}},{"rooms",{"thickness","height","bounds"}},{"slabs",{"thickness","bounds"}}};
    for (const auto& [collection,keys] : allowed) if (keys.contains(field))
        for (auto& obj : model.at(collection)) if (obj.at("id")==id) return obj;
    throw Error("InvalidPlan","Unsupported template property "+id+"."+field);
}

void change_station(Json& def,const Json& changes) {
    for (const auto& change:changes) {
        const auto key=change.at("id").get<std::string>();
        const auto sep=key.find('.');
        const auto local=key.substr(sep+1);
        auto& model=def.at("template");
        need(change.size()>1,"Empty station change");
        for (const auto& [field,value]:change.items()) if (field!="id") {
            if (key=="core") {
                need(field=="width" || field=="height" || field=="seconds" || field=="elevation","Invalid core setting");
                def.at("core")[field]=value;
            } else if (sep==std::string::npos) {
                property_owner(model,local,field)[field]=value;
            } else {
                auto& arms=def.at("arms");
                auto arm=std::ranges::find_if(arms,[&](const Json& a){return a.at("id")==key.substr(0,sep);});
                need(arm!=arms.end() && !shared(local),"Unknown arm or shared central equipment");
                auto& overrides=arm->at("overrides");
                if (field=="reset") {
                    const auto name=value.get<std::string>();
                    property_owner(model,local,name);
                    need(overrides.contains(local) && overrides.at(local).contains(name),"Override not found");
                    overrides.at(local).erase(name);
                    if (overrides.at(local).empty()) overrides.erase(local);
                } else {
                    property_owner(model,local,field);
                    overrides[local][field]=value;
                }
            }
        }
    }
}

struct ArmBuilder {
    Layout& b;
    const Json& arm;
    std::string id,label;
    double angle;
    vec3 color;
    std::map<std::string,std::shared_ptr<const Mesh>>& prototypes;

    Object& place(const std::string& key,std::string role,Mesh m,vec3 tint,dvec3 pos={},Json design=Json::object()) {
        const bool common=shared(key);
        const auto occurrence=common?key:id+"."+key;
        design["frame"]=common?"core":id;
        design["prototype"]=key;
        if (role=="wall" && design.contains("openings")) {
            auto& door=design["openings"][0];
            door["name"]=id+"."+door.at("name").get<std::string>();
        }
        auto& obj=b.put(occurrence,(common?"Noyau/":label+"/")+role,role,std::move(m),
                        rotate_z(pos,common?0:angle),tint,std::move(design));
        obj.rotation.z=static_cast<float>(common?0:angle/rad);
        auto [it,first]=prototypes.emplace(key,obj.mesh);
        // A reloaded occurrence may have an independent but identical mesh.
        // Keep its identity when put() retained both the mesh and the pose.
        if (!first && !obj.pose_mesh && obj.mesh!=it->second && obj.mesh->indices==it->second->indices &&
            std::ranges::equal(obj.mesh->vertices,it->second->vertices,[](const auto& a,const auto& v){
                return a.position==v.position && a.normal==v.normal && a.uv==v.uv;
            })) obj.mesh=it->second;
        if (!obj.pose_mesh) update_pose_mesh(obj);
        return obj;
    }

    void freight() {
        auto model=b.spec.at("template");
        need(model.at("version")==2,"Expected an arm template");
        const auto& overrides=arm.at("overrides");
        need(overrides.is_object(),"Expected an override table");
        for (const auto& [key,items]:overrides.items()) {
            need(!shared(key) && items.is_object() && !items.empty(),"Cannot override common equipment");
            for (const auto& [field,v]:items.items()) property_owner(model,key,field)[field]=v;
        }
        Scene local;
        std::atomic<std::uint64_t> next{1};
        construct_facility(local,model,&next);
        const auto& src=*local.plan->facility;
        need(src.deliveries.size()==2 && src.stairs.empty() && src.cuts.empty(),"Expected two arm docks");
        for (const auto& o:local.objects) {
            if (angle && shared(o.name)) continue;
            auto& target=place(o.name,o.design->at("role"),*o.mesh,o.material.color,dvec3(o.position),*o.design);
            target.sockets=o.sockets;
        }
        for (auto trip:src.deliveries) {
            auto& p=trip.bay;
            const auto prefix=id+".";
            p.route=prefix+p.route;
            p.wall=prefix+p.wall;
            p.opening=prefix+p.opening;
            p.level=prefix+p.level;
            p.frame=id;
            p.start=rotate_z(p.start,angle);
            p.yaw=arm.at("yaw_deg");
            p.object=b.f.ids.at(p.wall);
            trip.name=label+" / "+trip.name;
            need(trip.legs.size()>3 && trip.legs[0].id=="feed" && trip.legs[1].id=="lift" &&
                 trip.legs[2].id=="align" && trip.legs[2].a==dvec3(0,0,-54),"Expected the common turntable");
            double total=0;
            for (auto& leg:trip.legs) {
                leg.local_frame=!shared(leg.id);
                if (!shared(leg.id)) leg.id=prefix+leg.id;
                if (!shared(leg.from)) leg.from=prefix+leg.from;
                if (!shared(leg.to)) leg.to=prefix+leg.to;
                leg.begin=total;
                total+=leg.kind=="lift"?49.:leg.kind=="align"?(angle?35.:5.):leg.id=="feed"?41.:glm::distance(leg.a,leg.b)+7.;
                leg.end=total;
            }
            for (auto& leg:trip.legs) {
                leg.begin*=trip.duration/total;
                leg.end*=trip.duration/total;
            }
            trip.legs.back().end=trip.duration;
            b.f.deliveries.push_back(std::move(trip));
        }
    }

    void programme(Station& station) {
        int shops=0,rooms=0,beds=0,tech=0;
        Mesh street,trim,lower,bedroom;
        add_box(street,{330,64,.55},{335,0,-.275});
        add_box(trim,{320,2,.08},{333,0,.04});
        add_box(lower,{330,25,.5},{335,-42.5,-25.25});
        for (double x:{190.,327.,486.}) {
            for (double s:{-1.,1.}) add_box(trim,{7,5,6.3},{x,s*8.6,3.15});
            add_box(trim,{1,11.8,.12},{x,0,.06});
        }
        place("street","public",std::move(street),steel);
        place("stripe","public",std::move(trim),color);
        place("service","technical",std::move(lower),steel);
        const auto& units=arm.at("units");
        need(units.is_array() && units.size()<=64,"Invalid arm programme");
        int index=0;
        for (const auto& item:units) {
            const auto kind=item.at("kind").get<std::string>();
            const auto name=item.at("name").get<std::string>();
            const auto key="unit"+std::to_string(++index);
            const auto v=rect(item.at("bounds"));
            const auto z=number(item.at("z"));
            if (kind=="freight" || kind=="hall") continue;
            const double x=(v.x+v.z)*.5,y=(v.y+v.w)*.5,w=v.z-v.x,h=v.w-v.y,sign=y<0?-1.:1.;
            need(w>=5 && h>=5,"Room smaller than doorway");
            Mesh walls;
            const auto facade=[&](double X,double W,double Y,double s,double depth,double door) {
                for (double side:{-1.,1.}) {
                    add_box(walls,{.18,depth,5.6},{X+side*(W*.5-.09),Y+s*depth*.5,2.8});
                    add_box(walls,{(W-door)*.5,.20,5.6},{X+side*(W+door)*.25,Y,2.8});
                }
                add_box(walls,{door,.20,2.2},{X,Y,4.5});
                add_box(walls,{W,.22,5.6},{X,Y+s*depth,2.8});
            };
            if (kind=="cabins") {
                const int count=item.at("cabins").get<int>(),bunks=item.at("bunks").get<int>();
                need(count>=2 && count<=24 && count%2==0 && (bunks==1 || bunks==2) && w*2/count>=4,"Invalid cabins");
                rooms+=count;
                beds+=count*bunks;
                const double pitch=w*2/count;
                for (int i=0;i<count/2;i++) for (double s:{-1.,1.}) {
                    const double p=(i+.5)*pitch-w*.5;
                    facade(p,pitch,sign*(18+s*2-y*sign),sign*s,s<0?10.:11.,2.5);
                    for (int k=0;k<bunks;k++)
                        add_box(bedroom,{1.52,2.48,.5},{p+x+(k?1.:-1.)*(pitch*.5-1.6),sign*(s<0?8.:29.),.25});
                }
            } else {
                if (kind=="technical") ++tech;
                if (kind=="shop") ++shops;
                const double side=kind=="technical"?-1.:sign;
                facade(0,w,-side*h*.5,side,h,4.);
                if (z==-40) add_box(walls,{w,h,.45},{0,0,-.225});
            }
            const auto role=kind=="technical"?"technical":z==-40?"arrival":"public";
            auto& obj=place(key,role,std::move(walls),kind=="shop"?color:kind=="cabins"?mint:ivory,
                            {x,y,z},{{"programme",item},{"label",name}});
            obj.name=label+" / "+name;
        }
        need(rooms>0 && beds>0,"Missing residential programme");
        place("beds","public",std::move(bedroom),saffron);
        station.arms.push_back({{"id",id},{"name",label},{"yaw_deg",arm.at("yaw_deg")},{"shops",shops},{"cabins",rooms},
            {"beds",beds},{"technical",tech},{"docks",2},{"overrides",arm.at("overrides")}});
    }

    void hull() {
        Mesh plates,belts,paint,keel;
        const auto& frames=b.spec.at("sections");
        need(frames.is_array() && frames.size()>=2 && frames.size()<=64,"Missing hull sections");
        double last=0;
        for (std::size_t j=0;j<frames.size();++j) {
            const auto& row=frames[j];
            need(row.is_array() && row.size()==7,"Invalid hull section");
            double x=number(row[0],110,600),w=number(row[1],20,100),a=number(row[2],10,55),z=number(row[3]),
                   skirt=number(row[4]),h=number(row[5]),bottom=number(row[6],10,55);
            need(x>last && w>a && h<skirt && skirt<z,"Invalid rib");
            last=x;
            if (j==0) continue;
            const auto& prev=frames[j-1];
            const double X=number(prev[0]),W=number(prev[1]),A=number(prev[2]),Z=number(prev[3]),
                         B=number(prev[4]),H=number(prev[5]),K=number(prev[6]);
            auto span=[&](Mesh& dst,double y0,double z0,double y1,double z1,double Y0,double Z0,double Y1,double Z1) {
                quad(dst,{X,Y0,Z0},{x,y0,z0},{x,y1,z1},{X,Y1,Z1});
            };
            span(plates,-a,z,a,z,-A,Z,A,Z);
            span(keel,bottom,h,-bottom,h,K,H,-K,H);
            for (double s:{-1.,1.}) {
                span(plates,s*a,z,s*w,skirt,s*A,Z,s*W,B);
                span(belts,s*w,skirt,s*w,skirt-2,s*W,B,s*W,B-2);
                span(keel,s*bottom,h,s*(w-5),h+4,s*K,H,s*(W-5),H+4);
                if (s<0 || x<=221 || (X>=309 && x<=351) || X>=463)
                    span(belts,s*(w-5),h+4,s*w,skirt-2,s*(W-5),H+4,s*W,B-2);
                span(paint,s*(a-5),z+.16,s*(a-1),z+.16,s*(A-5),Z+.16,s*(A-1),Z+.16);
            }
            const double width=std::min(A,a)*1.3;
            add_box(belts,{1.7,width,1.35},{x,0,z+.35});
            int count=std::max(1,int((x-X)/14.));
            for (int i=0;i<count;i++) {
                const double t=(i+.5)/count;
                add_box(belts,{(x-X)*.69/count,7,.6},{X+t*(x-X),0,Z+t*(z-Z)+.6});
            }
        }
        for (auto [x,y,z,w,h]:{std::array<double,5>{265,77.52,-54,88,38},{407,83.52,-57,112,46}}) {
            for (double s:{-1.,1.}) add_box(paint,{2.4,4,h+4},{x+s*(w*.5+1.2),y,z+h*.5});
            for (double q:{z-1,z+h+1}) add_box(belts,{w,4,2},{x,y,q});
            for (int i=0;i<8;i++) add_box(paint,{4,1,1.5},{x+w*(i-3.5)/8,y+2,z+h+1});
        }
        add_box(belts,{1,94,58},{547.5,0,-38});
        add_box(paint,{2,86,3},{547,0,-12});
        // Recessed service panels on the two upper shoulders.
        for (std::size_t j=1;j<frames.size();j++) {
            const auto& left=frames[j-1];const auto& right=frames[j];
            const double x=number(left[0]),end=number(right[0]);
            if (end-x<16) continue;
            const double z=(number(left[3])+number(right[3]))*.5;
            const double slope=(number(right[3])-number(left[3]))/(end-x);
            for (double side:{-1.,1.}) for (int i=0;i<3;i++) {
                const double centre=x+(end-x)*(i+.5)/3.;
                const double top=z+slope*(centre-(x+end)*.5);
                add_box(belts,{(end-x)*.27,8,.95},{centre,side*16.,top+.35});
                add_box(plates,{(end-x)*.23,6,.83},{centre,side*16.,top+.93});
                if (i==1) add_box(paint,{(end-x)*.18,1.1,.38},{centre,side*16.,top+1.5});
            }
        }
        place("roof","hull",std::move(plates),ivory);
        place("panels","hull",std::move(belts),dark);
        place("bands","hull",std::move(paint),color);
        place("keel","keel",std::move(keel),steel);
    }
};

void build_station(Layout& b) {
    auto station=std::make_shared<Station>();
    auto& spec=b.spec;
    need(spec.at("schema")=="meshshade.plan" && spec.at("unit")=="m" && spec.at("up")=="Z" &&
         spec.at("arms").is_array() && spec.at("arms").size()==3,"Expected three station arms in metres, Z up");
    std::map<std::string,std::shared_ptr<const Mesh>> prototypes;
    // Parameter edits can change the core, the inherited freight network or
    // local overrides. Programme, ribs and frame transforms are immutable here.
    const auto* previous=b.previous;
    const auto* old=previous?previous->facility.get():nullptr;
    const bool shared_edit=!old || previous->definition.at("template")!=spec.at("template");
    int index=0;
    for (const auto& arm:spec.at("arms")) {
        const auto id=arm.at("id").get<std::string>();
        need(!id.empty() && id.size()<=24 && id.find_first_of("./\\")==std::string::npos && id!="core" &&
             arm.at("yaw_deg")==index*120,"Invalid station frame");
        ArmBuilder instance{b,arm,id,arm.at("name"),index*120*rad,index==0?teal:index==1?saffron:blue,prototypes};
        if (shared_edit || previous->definition.at("arms")[index].at("overrides")!=arm.at("overrides"))
            instance.freight();
        else for (const auto& trip:old->deliveries)
            if (trip.bay.frame==id) b.f.deliveries.push_back(trip);
        if (old) {
            auto info=old->station->arms.at(index);
            info["overrides"]=arm.at("overrides");
            station->arms.push_back(std::move(info));
        } else {
            instance.programme(*station);
            instance.hull();
        }
        ++index;
    }
    if (!old || previous->definition.at("core")!=spec.at("core")) build_core(b,*station);
    else {
        station->walks=old->station->walks;
        station->flights=old->station->flights;
        b.f.cuts=old->cuts;
    }
    if (old) b.f.ids.insert(old->ids.begin(),old->ids.end());
    b.f.station=std::move(station);
}

constexpr LayoutProvider provider{build_station,change_station};
[[maybe_unused]] const bool installed=[] {station_layout=&provider;return true;}();
} // namespace

void display_aircraft(Scene& scene,const Flight& f,const LoadPose& pose) {
    // Study proxy. All surfaces are contained in the tested box, with the
    // forward axis along +X. These temporary parts never reach the document.
    const auto part=[&](dvec3 size,dvec3 centre,vec3 color,double taper=1.,double sweep=0.) {
        Object o;
        const auto scale=f.size/dvec3(79.6,70.7,31.2);
        o.source="box";
        o.dimensions=vec3(size*scale);
        auto m=make_primitive({"box",o.dimensions});
        for (auto& v:m.vertices) {
            if (v.position.x>0) {
                v.position.y*=static_cast<float>(taper);
                v.position.z*=static_cast<float>(taper);
            }
            v.position.x+=static_cast<float>(sweep*v.position.y*scale.x/scale.y);
        }
        o.mesh=std::make_shared<Mesh>(std::move(m));
        o.material.color=color;
        o.rotation.z=static_cast<float>(glm::degrees(pose.heading));
        o.position=vec3(pose.origin+rotate_z(centre*scale,pose.heading));
        update_pose_mesh(o);
        scene.objects.push_back(std::move(o));
    };
    const vec3 bone{.82f,.81f,.75f},slate{.11f,.22f,.33f},gold{.94f,.43f,.07f};
    part({77,24,18},{1.3,0,-1},bone,.42);
    part({24,9,6},{14,0,5},slate,.46);
    part({25,4,12},{-24,0,9.6},gold,.20);
    part({28,10,9},{-18,0,-11.1},slate,.48);
    for (double s:{-1.,1.}) {
        part({26,27.35,4},{-7,21.675*s,-3},bone,1,-.8*s);
        part({10,24,4.2},{-14,21*s,-3},gold,1,-.8*s);
        part({28,6,7},{-24,31*s,-3},slate,.6);
        part({2,5,5},{-38.8,31*s,-3},gold);
    }
}

} // namespace meshshade
