// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "walk_topology.hpp"

namespace meshshade {
struct WalkIntegrity {
    using Json=cymcp::Json;
    using P=glm::dvec3;
    using Triangle=std::array<P,3>;
    struct Pair {unsigned a,b;bool coplanar;};
    using Hits=std::vector<Pair>;
    // Only positive-area overlaps or transverse intersections count. A shared
    // vertex, an edge in common or a tangent contact alone is not a crossing.
    static Hits crossings(const std::vector<Triangle>& triangles);
    static void validate_skin(const Json& data,const Json& source);
    static Json inspect(const WalkTopology& g,const Json& item);
    static Json correction(const WalkTopology& g,const Json& item,const Json& request);
};
} // namespace meshshade
