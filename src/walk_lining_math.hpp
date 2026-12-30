// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <glm/glm.hpp>
#include <charconv>
#include <cmath>
#include <compare>
#include <string_view>

// Local coordinates for the lining only. A binary64 metre coordinate can
// round two sides of a subquectometre gap to the same value. Carry five error
// terms through clipping, welding and ray predicates, even far from zero.
// Requires round-to-nearest, without reassociation of floating-point sums.
namespace meshshade::lining {
struct Real {
    double hi{},lo{},tail{},guard{},extra{},remainder{};
    Real()=default;
    Real(double x):hi(x) {}
    static Real sum(double a,double b) {
        Real r(a+b);
        double v=r.hi-a;
        r.lo=(a-(r.hi-v))+(b-v);
        return r;
    }
    // Every half fits exactly in a double. Casting the whole 10^18
    // yoctometre displacement first could move an edge by dozens of units.
    static Real integer(long long n) {
        constexpr long long radix=1LL<<32;
        return sum(double(n/radix)*double(radix),double(n%radix));
    }
    // Carry overlapping residuals up from the smallest term, then pack
    // them from the largest down. A cancellation can leave empty slots.
    static Real normalize(double a,double b,double c,double d,double e,double f) {
        auto ef=sum(e,f);
        auto de=sum(d,ef.hi);
        auto cd=sum(c,de.hi);
        auto bc=sum(b,cd.hi);
        auto ab=sum(a,bc.hi);
        double terms[6]{};
        unsigned n=0;
        double q=ab.hi;
        for (double v:{ab.lo,bc.lo,cd.lo,de.lo,ef.lo}) {
            auto t=sum(q,v);
            if (t.lo!=0.) {
                terms[n++]=t.hi;
                q=t.lo;
            } else q=t.hi;
        }
        terms[n]=q;
        Real r(terms[0]);
        r.lo=terms[1];r.tail=terms[2];r.guard=terms[3];r.extra=terms[4];r.remainder=terms[5];
        return r;
    }
    bool single() const {return !lo && !tail && !guard && !extra && !remainder;}
    friend Real operator+(Real a,Real b) {
        auto h=sum(a.hi,b.hi);
        if (a.single() && b.single()) return h;
        auto m=sum(a.lo,b.lo);
        auto l=sum(a.tail,b.tail);
        auto carry=sum(h.lo,m.hi);
        auto residual=sum(m.lo,carry.lo);
        auto third=sum(l.hi,residual.hi);
        auto fourth=sum(a.guard,b.guard);
        auto fifth=sum(a.extra,b.extra);
        double last=a.remainder+b.remainder+fifth.lo;
        auto addFifth=[&](double value) {
            fifth=sum(fifth.hi,value);
            last+=fifth.lo;
        };
        addFifth(fourth.lo);
        for (double v:{l.lo,residual.lo,third.lo}) {
            fourth=sum(fourth.hi,v);
            addFifth(fourth.lo);
        }
        return normalize(h.hi,carry.hi,third.hi,fourth.hi,fifth.hi,last);
    }
    friend Real operator-(Real a) {
        a.hi=-a.hi;a.lo=-a.lo;a.tail=-a.tail;a.guard=-a.guard;a.extra=-a.extra;a.remainder=-a.remainder;
        return a;
    }
    friend Real operator-(Real a,Real b) {return a+(-b);}
    static Real product(double x,double y) {
        Real r(x*y);
        r.lo=std::fma(x,y,-r.hi);
        return r;
    }
    friend Real operator*(Real a,Real b) {
        auto p=product(a.hi,b.hi);
        if (a.single() && b.single()) return p;
        // Accumulate by order, carrying the exact product errors down
        // through fifth order. Round only the final residual directly.
        auto x=product(a.hi,b.lo),y=product(a.lo,b.hi);
        auto cross=sum(x.hi,y.hi);
        auto second=sum(p.lo,cross.hi);
        auto u=product(a.hi,b.tail),v=product(a.tail,b.hi),w=product(a.lo,b.lo);
        auto t=sum(u.hi,v.hi);
        double fourth=0.,fifth=0.;
        double last=a.hi*b.remainder+a.remainder*b.hi+a.lo*b.extra+a.extra*b.lo+
                    a.tail*b.guard+a.guard*b.tail;
        auto accumulateFifth=[&](double value) {
            auto s=sum(fifth,value);
            fifth=s.hi;
            last+=s.lo;
        };
        for (auto v5:{product(a.hi,b.extra),product(a.extra,b.hi),product(a.lo,b.guard),
                      product(a.guard,b.lo),product(a.tail,b.tail)}) {
            accumulateFifth(v5.hi);
            last+=v5.lo;
        }
        auto accumulate=[&](double v) {
            auto s=sum(fourth,v);
            fourth=s.hi;
            accumulateFifth(s.lo);
        };
        for (double v4:{t.lo,u.lo,v.lo,w.lo}) accumulate(v4);
        for (auto v4:{product(a.hi,b.guard),product(a.guard,b.hi),
                      product(a.lo,b.tail),product(a.tail,b.lo)}) {
            accumulate(v4.hi);
            accumulateFifth(v4.lo);
        }
        for (double value:{w.hi,x.lo,y.lo,cross.lo,second.lo}) {
            t=sum(t.hi,value);
            accumulate(t.lo);
        }
        return normalize(p.hi,second.hi,t.hi,fourth,fifth,last);
    }
    friend Real operator/(Real a,Real b) {
        double q=a.hi/b.hi;
        auto remainder=a-b*q;
        double q2=remainder.hi/b.hi;
        remainder=remainder-b*q2;
        double q3=remainder.hi/b.hi;
        remainder=remainder-b*q3;
        double q4=remainder.hi/b.hi;
        remainder=remainder-b*q4;
        double q5=remainder.hi/b.hi;
        return normalize(q,q2,q3,q4,q5,(remainder-b*q5).hi/b.hi);
    }
    auto operator<=>(const Real&) const=default;
};

// Form the divisor in extended precision too. 10^24 is not an exact double.
inline Real metres(Real count,long long perMicron) {
    return count/(Real::integer(perMicron)*1.e6);
}

// An offset of one micron is 10^72 steps at 1e-78 m. Build the
// numerator and the scale without rounding through binary64 or int64.
inline Real decimalMetres(Real count,unsigned powerPerMicron) {
    Real scale(1.e6);
    for (unsigned i=0;i<powerPerMicron;++i) scale=scale*10.;
    return count/scale;
}
// Validated integer digits, optionally prefixed by a minus sign.
inline Real decimalOffset(std::string_view text,unsigned powerPerMicron) {
    const bool negative=text.front()=='-';
    if (negative) text.remove_prefix(1);
    Real count;
    for (char c:text) count=count*10.+double(c-'0');
    return decimalMetres(negative?-count:count,powerPerMicron);
}

// 10^24 cannot be represented exactly by a single double. Use the same
// divisor for the input increment and for recovering qm from whole steps.
inline Real stepsPerQm(unsigned powerPerMicron) {
    Real scale(1.);
    for (unsigned i=24;i<powerPerMicron;++i) scale=scale*10.;
    return scale;
}

// Convert a positive F8 input in qm to the nearest whole project step.
// Multiplying in binary64 first can round 1e9 qm (1 zm) to the wrong
// neighbour at 1e27 steps. Use the shortest decimal round-trip instead.
inline double inputMetres(double& qm,Real perQm,unsigned powerPerMicron) {
    const double minimum=(Real(1.)/perQm).hi;
    if (!std::isfinite(qm) || qm<minimum) qm=minimum;
    char digits[48];
    auto end=std::to_chars(digits,digits+sizeof(digits),qm,std::chars_format::scientific).ptr;
    const auto mantissa=std::string_view(digits,end-digits);
    auto e=mantissa.find('e');
    int exponent=0;
    std::from_chars(digits+e+2,end,exponent);
    if (digits[e+1]=='-') exponent=-exponent;
    // One digit precedes the point. A qm is 10^(powerPerMicron-24) steps.
    int remaining=1+exponent+int(powerPerMicron)-24;
    Real steps;
    for (char c:mantissa.substr(0,e)) {
        if (c=='.') continue;
        if (!remaining) {
            if (c>='5') steps=steps+1.;
            break;
        }
        steps=steps*10.+double(c-'0');
        --remaining;
    }
    while (remaining-- > 0) steps=steps*10.;
    qm=(steps/perQm).hi;
    return decimalMetres(steps,powerPerMicron).hi;
}

struct Vec {
    Real x,y,z;
    Vec()=default;
    Vec(Real a,Real b,Real c):x(a),y(b),z(c) {}
    Vec(glm::dvec3 p):x(p.x),y(p.y),z(p.z) {}
    glm::dvec3 rounded() const {return {x.hi,y.hi,z.hi};}
    Real& operator[](int i) {return i==0?x:i==1?y:z;}
    bool operator==(const Vec&) const=default;
    friend Vec operator+(Vec a,Vec b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
    friend Vec operator-(Vec a,Vec b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
    friend Vec operator*(Vec a,Real s) {return {a.x*s,a.y*s,a.z*s};}
    friend Vec operator/(Vec a,Real s) {return {a.x/s,a.y/s,a.z/s};}
};

inline Real dot(Vec a,Vec b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec cross(Vec a,Vec b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline Real lengthUnscaled(Vec a) {
    auto squared=dot(a,a);
    if (squared.hi<=0.) return 0.;
    double root=std::sqrt(squared.hi);
    auto estimate=Real::sum(root,(squared-Real(root)*root).hi/(2.*root));
    // Refine the divisor too. A fixed binary64 root would limit the last
    // correction and bias the centroid when an edge is subdivided.
    estimate=estimate+(squared-estimate*estimate)/(estimate*2.);
    return estimate+(squared-estimate*estimate)/(estimate*2.);
}
inline Real length(Vec a) {
    // Squaring an area vector near 1e-155 loses its low terms, or even
    // underflows. Shift by an exact power of two before forming the norm.
    if (std::abs(a.x.hi)<0x1p-340 && std::abs(a.y.hi)<0x1p-340 && std::abs(a.z.hi)<0x1p-340) {
        if (!a.x.hi && !a.y.hi && !a.z.hi) return 0.;
        return lengthUnscaled(a*0x1p512)*0x1p-512;
    }
    return lengthUnscaled(a);
}
inline Vec normalized(Vec a) {return a/length(a);}
// The supplied rotation is in binary64. Re-orthogonalize the axes before
// clipping: a tiny scale error in a 120 mm tool affects lengths in fm.
struct Frame {
    Vec x,y,z;
    Frame(const glm::dmat3& basis) {
        auto axes=glm::transpose(basis);
        x=normalized(axes[0]);
        y=normalized(Vec(axes[1])-x*dot(x,axes[1]));
        z=cross(x,y);
        if (dot(z,axes[2])<0.) z=z*(-1.);
    }
    // A normal rounded to binary64 tilts the cutting plane. Over a long
    // offset the intersection with the actual face then stretches distances.
    // Keep the requested heading but resolve its tangent on the source face.
    Frame(Vec edgeU,Vec edgeV,Vec heading) {
        z=normalized(cross(edgeU,edgeV));
        y=normalized(cross(z,heading));
        x=cross(y,z);
    }
    Vec project(Vec p) const {return {dot(x,p),dot(y,p),dot(z,p)};}
};
} // namespace meshshade::lining
