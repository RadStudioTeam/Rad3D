// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <rad3d/solid.hpp>
#include <optional>
#include <string>

namespace rad3d {

enum class AdvancedIssue {
    None,
    EmptySketch,
    InvalidSection,
    InvalidPath,
    PathDiscontinuous,
    Orientation,
    KernelFailure
};
struct AdvancedOutcome {
    bool ok=false;
    std::optional<Solid> solid;
    AdvancedIssue issue=AdvancedIssue::None;
    int contour=-1;       // 1-based contour index when relevant
    int edge=-1;          // 1-based edge/segment index when relevant
    std::string message;
};

// R19 two-section loft between one closed profile from each sketch. The
// sketches may lie on different planes. Supported sections are a single
// circle profile or a single closed chain (arcs allowed) with no inner
// contours. Mismatched profile kinds (e.g. circle vs rectangle), open or
// self-intersecting sections, or unusable results return a non-ok outcome with
// a diagnosed issue; they never throw for user-level geometry problems.
AdvancedOutcome loft(const Sketch& sectionA,const Sketch& sectionB);

// R19 single-path sweep of one closed section profile along one continuous
// path chain from the path sketch (straight/arc segments, open or closed).
// The path chain must not contain restarts (disconnected runs) and the path
// sketch must contain exactly one profile; discontinuities report
// PathDiscontinuous with the 1-based edge index. The section is placed at the
// path start perpendicular to the initial tangent. Invalid geometry returns a
// diagnosed non-ok outcome.
AdvancedOutcome sweep(const Sketch& section,const Sketch& path);

} // namespace rad3d
