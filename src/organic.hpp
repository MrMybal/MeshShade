// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meshshade/deformation.hpp"
#include <cymcp/core.hpp>
#include <filesystem>

namespace meshshade {
cymcp::Json production_graph(const std::filesystem::path&,const cymcp::Json&,const cymcp::CallContext&);
// Weights replace the box when they are given, one per vertex.
cymcp::Json organic_edit(const DeformationIndex&,Mesh&,const cymcp::Json&,std::shared_ptr<const Mesh> guide,
                         const DeformationOptions&,std::span<const float> weights,const cymcp::Cancellation&);
cymcp::Json organic_bridge(Mesh&,const cymcp::Json&,const cymcp::Cancellation&);
cymcp::Json compare_views(std::shared_ptr<const Mesh>,std::shared_ptr<const Mesh>,int,
                          const std::filesystem::path&,const cymcp::Cancellation&);
}
