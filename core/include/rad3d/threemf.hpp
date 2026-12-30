// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/document.hpp>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace rad3d::exchange {

struct ThreeMfObject {
    std::wstring name;
    std::string material;
    std::string color; // #RRGGBB
    std::size_t triangles=0;
    std::array<double,3> min_mm{};
    std::array<double,3> max_mm{};
};
struct ThreeMfSummary {
    std::string unit;
    std::vector<ThreeMfObject> objects;
    std::size_t triangles=0;
};

// Serialize visible bodies (exact solids meshed at fine deflection or
// reference meshes as-is) into a 3MF OPC package. Object names, base material
// names and sRGB colors are carried in the model. Throws if there is no
// visible body or a body mesh/triangulation is empty.
std::string write3mf(const Document& doc);

// Read back a package produced by write3mf: validates ZIP/OPC entries, the
// 3D model namespace/unit, mesh indices, basematerials/pid/pindex object
// colors and materials; returns per-object triangle counts and bounds.
// Throws std::runtime_error on malformed archives.
ThreeMfSummary inspect3mf(const std::string& bytes);

} // namespace rad3d::exchange
