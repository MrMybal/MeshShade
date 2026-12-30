// SPDX-License-Identifier: GPL-3.0-or-later
#include "walk_lining.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

int main() try {
    using Boundary=meshshade::FineBoundary;
    // Unlabelled triangle soup in an oblique plane, hundreds of metres
    // from the origin. No editor, cut operation or defect flag is involved.
    auto p=[](double x,double y) {
        return glm::dvec3(glm::vec3(528+.6*x,-305+.8*x,22+y));
    };
    Boundary audit;
    auto patch=[&](double l,double b,double r,double t,int sign) {
        audit.add({p(l,b),p(r,b),p(r,t)},sign);
        audit.add({p(l,b),p(r,t),p(l,t)},sign);
    };
    for (double width:{.001,.005,.075,.49,.95}) {
        audit=Boundary{};
        patch(0,0,10,5,1);
        patch(0,0,3,5,-1);
        patch(3+width,0,10,5,-1);
        patch(3,0,3+width,1,-1);
        patch(3,3,3+width,5,-1);
        auto gaps=audit.measure();
        if (gaps.size()!=1 || !gaps[0].closed || std::abs(gaps[0].width-width)>.0001 ||
            std::abs(gaps[0].area-width*2)>.0002) throw std::runtime_error("Missed narrow open boundary");
        patch(3,1,3+width,3,-1);
        if (!audit.measure().empty()) throw std::runtime_error("False leak at split edges");
    }
    audit=Boundary{};
    patch(0,0,20,10,1);
    patch(0,0,20,10,-1);
    // A disconnected missing triangle next to a legitimate cap.
    audit.add({p(5,2),p(5.01,2),p(5,2.4)},1);
    audit.add({p(5.1,2),p(6,2),p(6,4)},1);
    audit.add({p(5.1,2),p(6,2),p(6,4)},-1);
    auto result=audit.measure();
    if (result.size()!=1 || std::abs(result[0].area-.002)>.00002)
        throw std::runtime_error("Incorrect cancellation near a cap");
    // The test tool clips real triangles, including a protected opening
    // squeezed between two voids at a distance beyond the float resolution.
    using Surface=meshshade::LiningSurface;
    using P=Boundary::Point;
    const P x(.6,.8,0),y(0,0,1),z=glm::cross(x,y);
    const auto frame=glm::transpose(glm::dmat3(x,y,z));
    for (P center:{P(0),P(539.36,-305.03,85.5),P(-9200.003,8200.004,-7200.005)}) {
        Surface::Faces reference{{center-x-y,center+x-y,center+x+y},{center-x-y,center+x+y,center-x+y}};
        auto measure=[&](Surface& skin) {
            Boundary vertices(Boundary::preciseTolerance),scan(Boundary::preciseTolerance);
            skin.weld(vertices,0,reference);
            for (auto& f:reference) scan.add(f,1);
            for (auto& f:skin.physical) scan.add(f,-1);
            for (auto& f:skin.caps) scan.add(f,-1);
            return scan.measure();
        };
        for (double width:{1.e-6,5.e-6,.00005,.000149,.000151,.000999}) {
            Surface skin{reference,{}};
            skin.trim(center,frame,{width*.5,.0625,.1},false);
            auto found=measure(skin);
            if (found.size()!=1 || !found[0].closed || std::abs(found[0].width-width)>1.e-9 ||
                std::abs(found[0].area-width*.125)>1.e-10) throw std::runtime_error("Missed slit across a diagonal");
        }
        Surface skin{reference,{}};
        skin.trim(center,frame,{.0000015,.03,.1},true);
        if (!measure(skin).empty() || skin.caps.empty()) throw std::runtime_error("Incorrect intentional closure");
        skin.trim(center-x*.000005,frame,{.0000025,.03,.1},false);
        skin.trim(center+x*.000006,frame,{.0000035,.03,.1},false);
        auto gaps=measure(skin);
        if (gaps.size()!=2 || std::abs(gaps[0].width+gaps[1].width-.000012)>1.e-9)
            throw std::runtime_error("Merged nearby slits");
    }
    // Nanometre rims without any editing metadata, then real trim operations
    // straddling a split edge at three different world coordinate scales.
    for (P center:{P(0),P(539.36,-305.03,85.5),P(-9200.003,8200.004,-7200.005)}) {
        constexpr double nm=1.e-9,eps=Boundary::nanoTolerance;
        Surface::Faces reference{{center-x-y,center+x-y,center+x+y},{center-x-y,center+x+y,center-x+y}};
        auto measure=[&](Surface skin) {
            Boundary vertices(eps),scan(eps);
            skin.weld(vertices,0,reference);
            for (auto& f:reference) scan.add(f,1);
            for (auto& f:skin.physical) scan.add(f,-1);
            for (auto& f:skin.caps) scan.add(f,-1);
            return scan.measure();
        };
        Surface raw;
        auto fill=[&](double l,double b,double r,double t) {
            P a=center+l*x+b*y,c=center+r*x+t*y;
            raw.physical.push_back({a,center+r*x+b*y,c});
            raw.physical.push_back({a,c,center+l*x+t*y});
        };
        fill(-1,-1,0,1);fill(nm,-1,1,1);
        fill(0,-1,nm,0);fill(0,nm,nm,1);
        auto pin=measure(raw);
        if (pin.size()!=1 || !pin[0].closed || std::abs(pin[0].area-nm*nm)>eps*nm)
            throw std::runtime_error("Missed unlabelled square nanometre");
        fill(0,0,nm,nm);
        if (!measure(raw).empty()) throw std::runtime_error("Residual after filling square");
        for (double width:{nm,2*nm,5*nm,25*nm,100*nm,999*nm}) for (double length:{width,.125,1.9}) {
            Surface skin{reference,{}};
            skin.trim(center,frame,{width*.5,length*.5,.1},false);
            auto found=measure(skin);
            if (found.size()!=1 || !found[0].closed || std::abs(found[0].width-width)>eps ||
                std::abs(found[0].area-width*length)>eps*length)
                throw std::runtime_error("Missed nanometre cut at seam");
        }
        Surface skin{reference,{}};
        skin.trim(center,frame,{1.5*nm,.03,.1},true);
        if (!measure(skin).empty() || skin.caps.empty()) throw std::runtime_error("Protected nano vent");
        skin.trim(center-x*(5*nm),frame,{2.5*nm,.03,.1},false);
        skin.trim(center+x*(6*nm),frame,{3.5*nm,.03,.1},false);
        auto pair=measure(skin);
        if (pair.size()!=2 || std::abs(pair[0].width+pair[1].width-12*nm)>eps)
            throw std::runtime_error("Merged nano slits");
    }
    // Test both panel-local coordinates and translated world coordinates.
    // In the latter case the two sides can round to the same binary64 value.
    using V=Boundary::Vertex;
    // Adjacent signed offsets at both limits must remain a yoctometre apart.
    using R=Boundary::Real;
    // At station scale a recurring quotient fills the high components.
    // A one-step translation must survive cancellation against that centre.
    for (double coordinate:{-539.36,121.83,539.36}) {
        const auto centre=R(coordinate)/R(3.);
        for (unsigned power:{63u,66u,69u,72u}) {
            const auto step=meshshade::lining::decimalMetres(R(1.),power);
            for (auto delta:{step,-step}) {
                const auto measured=(centre+delta)-centre;
                if (std::abs((measured-delta).hi)>step.hi*1.e-12)
                    throw std::runtime_error("Lost a signed step at a translated centre");
            }
        }
    }
    // All F8 scales must survive repeated conversion on successive frames.
    for (auto [power,scale]:{std::pair{27u,1.e3},std::pair{30u,1.e6},std::pair{33u,1.e9},
                            std::pair{36u,1.e12},std::pair{39u,1.e15},std::pair{42u,1.e18},std::pair{45u,1.e21},std::pair{48u,1.e24},std::pair{51u,1.e27},std::pair{54u,1.e30},std::pair{57u,1.e33},std::pair{60u,1.e36},std::pair{63u,1.e39},std::pair{66u,1.e42},std::pair{69u,1.e45},std::pair{72u,1.e48}}) {
        for (auto [qm,m]:{std::pair{1.e-48,1.e-78},std::pair{1.e-45,1.e-75},std::pair{1.e-42,1.e-72},std::pair{1.e-39,1.e-69},std::pair{1.e-36,1.e-66},std::pair{1.e-33,1.e-63},std::pair{1.e-30,1.e-60},std::pair{1.e-27,1.e-57},std::pair{1.e-24,1.e-54},std::pair{1.e-21,1.e-51},std::pair{1.e-18,1.e-48},std::pair{1.e-15,1.e-45},std::pair{1.e-12,1.e-42},
                          std::pair{1.e-9,1.e-39},std::pair{1.e-6,1.e-36},std::pair{.001,1.e-33},
                          std::pair{1.,1.e-30},std::pair{1.e3,1.e-27},std::pair{1.e6,1.e-24},
                          std::pair{1.e9,1.e-21},std::pair{1.e12,1.e-18},std::pair{1.2e29,.12}}) {
            if (qm*scale<.999999) continue;
            const double original=qm;
            for (int i=0;i<3;++i)
                if (meshshade::lining::inputMetres(qm,meshshade::lining::stepsPerQm(power),power)!=m || qm!=original)
                    throw std::runtime_error("Rounded F8 dimension during conversion");
        }
    }
    constexpr long long limit=1000000000000000000LL;
    for (long long sign:{-1LL,1LL}) {
        auto edge=meshshade::lining::metres(R::integer(sign*limit),limit);
        auto next=meshshade::lining::metres(R::integer(sign*(limit-1)),limit);
        if (edge.hi!=sign*1.e-6 || std::abs((edge-next).hi-sign*1.e-24)>1.e-35)
            throw std::runtime_error("Rounded a signed yoctometre displacement");
    }
    for (unsigned power:{21u,24u,27u,30u,33u,36u,39u,42u,45u,48u,51u,54u,57u,60u,63u,66u,69u,72u}) for (std::string sign:{"","-"}) {
        auto edge=meshshade::lining::decimalOffset(sign+"1"+std::string(power,'0'),power);
        auto next=meshshade::lining::decimalOffset(sign+std::string(power,'9'),power);
        const double unit=power==72?1.e-78:power==69?1.e-75:power==66?1.e-72:power==63?1.e-69:power==60?1.e-66:power==57?1.e-63:power==54?1.e-60:power==51?1.e-57:power==48?1.e-54:power==45?1.e-51:power==42?1.e-48:power==39?1.e-45:power==36?1.e-42:power==33?1.e-39:power==30?1.e-36:power==27?1.e-33:power==24?1.e-30:1.e-27;
        if (std::abs(std::abs((edge-next).hi)-unit)>1.e-14*unit || std::abs(edge.hi)!=1.e-6)
            throw std::runtime_error("Rounded a signed sub-yoctometre displacement");
    }
    // Area vectors close to the clipping threshold should keep the same
    // length under a change of scale, even if the squared norm is subnormal.
    for (double scale:{1.e-150,1.e-155,1.e-156,1.e-161,1.e-163}) {
        const auto measured=length(V{3.,-4.,0.}*scale);
        if (std::abs((measured/R(scale)-5.).hi)>1.e-80)
            throw std::runtime_error("Tiny area lost precision during normalization");
    }
    // A contour edge may be split by a neighbouring cut. The sum of
    // its fragments must retain the same weight in the rim centroid.
    {
        const V v{.058,.09,.032};
        const auto part=v*R(.4389);
        const auto whole=length(v);
        const auto pieces=length(part)+length(v-part);
        if (std::abs((whole-pieces).hi)>1.e-90 ||
            std::abs((whole*whole-dot(v,v)).hi)>1.e-90)
            throw std::runtime_error("Splitting an edge changed its length");
    }
    // Even across the full two-micron span, the tangent frame must
    // preserve the step and lie on the plane of the unrounded edges.
    {
        const V u{3.9,1.81,-.74},v{1.7,-2.14,.91};
        const meshshade::lining::Frame tilted(u,v,V{.37,.895,.31});
        const auto limitM=meshshade::lining::decimalOffset("1"+std::string(72,'0'),72);
        const auto almost=meshshade::lining::decimalOffset(std::string(72,'9'),72);
        const auto span=tilted.x*(limitM+limitM);
        if (std::abs(dot(span,normalized(cross(u,v))).hi)>1.e-60 ||
            std::abs((length(span)-limitM*2.).hi)>1.e-60 ||
            std::abs(length(tilted.x*limitM-tilted.x*almost).hi-1.e-78)>1.e-90)
            throw std::runtime_error("Inclined face lost a signed step");
        // Project both centres before subtracting. A shared origin near a
        // real panel must not consume the last significant digits of a step.
        V origin{3.9,-1.7,.91};
        V p=origin+tilted.x*limitM, q=origin+tilted.x*almost;
        if (std::abs(length(p-q).hi-1.e-78)>1.e-90)
            throw std::runtime_error("Inclined offset lost precision after translation");
    }
    for (double unit:{1.e-12,1.e-15,1.e-18,1.e-21,1.e-24,1.e-27,1.e-30,1.e-33,1.e-36,1.e-39,1.e-42,1.e-45,1.e-48,1.e-51,1.e-54,1.e-57,1.e-60,1.e-63,1.e-66,1.e-69,1.e-72,1.e-75,1.e-78})
    for (P anchor:{P(539.36,-305.03,85.5),P(-9200.003,8200.004,-7200.005)}) {
        const double eps=unit==1.e-78?Boundary::e78Tolerance:
                         unit==1.e-75?Boundary::e75Tolerance:
                         unit==1.e-72?Boundary::e72Tolerance:
                         unit==1.e-69?Boundary::e69Tolerance:
                         unit==1.e-66?Boundary::e66Tolerance:
                         unit==1.e-63?Boundary::e63Tolerance:
                         unit==1.e-60?Boundary::e60Tolerance:
                         unit==1.e-57?Boundary::e57Tolerance:
                         unit==1.e-54?Boundary::e54Tolerance:
                         unit==1.e-51?Boundary::e51Tolerance:
                         unit==1.e-48?Boundary::e48Tolerance:
                         unit==1.e-45?Boundary::e45Tolerance:
                         unit==1.e-42?Boundary::e42Tolerance:
                         unit==1.e-39?Boundary::fineStepTolerance:
                         unit==1.e-36?Boundary::stepTolerance:
                         unit==1.e-33?Boundary::subquectoTolerance:
                         unit==1.e-30?Boundary::quectoTolerance:
                         unit==1.e-27?Boundary::rontoTolerance:unit==1.e-24?Boundary::yoctoTolerance:
                         unit==1.e-21?Boundary::zeptoTolerance:unit==1.e-18?Boundary::attoTolerance:
                         unit==1.e-15?Boundary::femtoTolerance:Boundary::picoTolerance;
        V base=unit<=1.e-15?anchor:P(0);
        const V dx(x),dy(y);
        Surface::Faces reference{{base-dx-dy,base+dx-dy,base+dx+dy},{base-dx-dy,base+dx+dy,base-dx+dy}};
        auto measure=[&](Surface skin) {
            Boundary vertices(eps),scan(eps);
            skin.weld(vertices,0,reference);
            for (auto& f:reference) scan.add(f,1);
            for (auto& f:skin.physical) scan.add(f,-1);
            for (auto& f:skin.caps) scan.add(f,-1);
            return scan.measure();
        };
        Surface raw;
        auto fill=[&](double l,double b,double r,double t) {
            V a=base+dx*l+dy*b,c=base+dx*r+dy*t;
            raw.physical.push_back({a,base+dx*r+dy*b,c});
            raw.physical.push_back({a,c,base+dx*l+dy*t});
        };
        fill(-1,-1,0,1);fill(unit,-1,1,1);
        fill(0,-1,unit,0);fill(0,unit,unit,1);
        auto pin=measure(raw);
        if (pin.size()!=1 || !pin[0].closed || std::abs(pin[0].area-unit*unit)>eps*unit)
            throw std::runtime_error("Missed unlabelled square fine");
        fill(0,0,unit,unit);
        if (!measure(raw).empty()) throw std::runtime_error("Residual after filling fine pinhole");
        for (double width:{unit,2*unit,5*unit,25*unit,100*unit,999*unit}) for (double length:{width,.125,1.9}) {
            Surface skin{reference,{}};
            skin.trim(base,frame,{width*.5,length*.5,.1},false);
            auto found=measure(skin);
            if (found.size()!=1 || !found[0].closed || std::abs(found[0].width-width)>eps ||
                std::abs(found[0].area-width*length)>eps*length)
                throw std::runtime_error("Missed fine cut at seam");
        }
        Surface skin{reference,{}};
        skin.trim(base,frame,{1.5*unit,.03,.1},true);
        if (!measure(skin).empty() || skin.caps.empty()) throw std::runtime_error("Protected fine vent");
        skin.trim(base-dx*(5*unit),frame,{2.5*unit,.03,.1},false);
        skin.trim(base+dx*(6*unit),frame,{3.5*unit,.03,.1},false);
        auto pair=measure(skin);
        if (pair.size()!=2 || std::abs(pair[0].width+pair[1].width-12*unit)>eps)
            throw std::runtime_error("Merged fine slits");
    }
    // A long thin triangle ends beside the ray. Reversing its winding
    // must not change the result. A 1e-78 m cover does obstruct it.
    for (double d:{1.e-78,1.e-75,1.e-72,1.e-69,1.e-66,1.e-63,1.e-60,1.e-57,1.e-54,1.e-51,1.e-48,1.e-45,1.e-42,1.e-39,1.e-36,1.e-33,1.e-30,1.e-27,1.e-24,1.e-21,1.e-18,1.e-15,1.e-12,1.e-9,1.e-6}) {
        double tolerance=d<1.e-75?Boundary::e78Tolerance:
                         d<1.e-72?Boundary::e75Tolerance:
                         d<1.e-69?Boundary::e72Tolerance:
                         d<1.e-66?Boundary::e69Tolerance:
                         d<1.e-63?Boundary::e66Tolerance:
                         d<1.e-60?Boundary::e63Tolerance:
                         d<1.e-57?Boundary::e60Tolerance:
                         d<1.e-54?Boundary::e57Tolerance:
                         d<1.e-51?Boundary::e54Tolerance:
                         d<1.e-48?Boundary::e51Tolerance:
                         d<1.e-45?Boundary::e48Tolerance:
                         d<1.e-42?Boundary::e45Tolerance:
                         d<1.e-39?Boundary::e42Tolerance:
                         d<1.e-36?Boundary::fineStepTolerance:
                         d<1.e-33?Boundary::stepTolerance:
                         d<1.e-30?Boundary::subquectoTolerance:
                         d<1.e-27?Boundary::quectoTolerance:
                         d<1.e-24?Boundary::rontoTolerance:d<1.e-21?Boundary::yoctoTolerance:
                         d<1.e-18?Boundary::zeptoTolerance:d<1.e-15?Boundary::attoTolerance:
                         d<1.e-12?Boundary::femtoTolerance:Boundary::picoTolerance;
        auto ray=glm::normalize(P(.6,-.2,1.));
        Boundary::Face open{{{-4.,-3.,0.},{d*.5,-d*.5,0.},{-d*.5,-d*.5,0.}}};
        Boundary::Face cap{{{-d*.5,-d*.5,0.},{d*.5,-d*.5,0.},{0.,d*.5,0.}}};
        for (int i=0;i<2;++i) {
            if (Boundary::blocks(open,ray,1.,tolerance) ||
                !Boundary::blocks(cap,ray,1.,tolerance))
                throw std::runtime_error("Incorrect ray clearance at pinhole");
            std::swap(open[1],open[2]);
            std::swap(cap[1],cap[2]);
        }
    }
    std::cout<<"Fine boundaries and split junctions verified\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
