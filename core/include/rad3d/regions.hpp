// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <string>
#include <vector>

namespace rad3d::regions {

// Analysis of all closed contours in one sketch. Regions are bounded areas
// after evaluating the containment hierarchy: even-depth contours are outer
// boundaries and their immediate odd-depth children are holes. This supports
// disjoint regions, nested islands and holes inside islands.
enum class IssueKind { None, Empty, Open, Degenerate, SelfIntersection, Overlap, Invalid };

struct Issue {
    IssueKind kind=IssueKind::None;
    int contour=-1;        // zero-based contour index of the first involved element
    int edge=-1;           // zero-based segment index, or -1 for a contour-level issue
    int otherContour=-1;   // Overlap/SelfIntersection second contour (same for self)
    int otherEdge=-1;
    std::string message;
    // Chinese diagnostic preserving contour/edge indices, conflict kind and the
    // stable English message. Never replaces `message` for existing callers.
    std::string diagnostic() const;
};

struct Region {
    int outer=-1;          // zero-based contour index of the outer boundary
    std::vector<int> holes;// zero-based contour indices of immediate holes
    double area=0;         // signed-positive area in square millimetres
};

struct Result {
    std::vector<Region> regions;
    std::vector<Issue> issues;
    std::vector<int> parents; // direct container for every contour, -1 at root, -2 standalone point, -3 construction
    // Additive partial hierarchy used only when ok()==false: indexed by contour
    // index, holds {outer, directHoles...} for clean closed contours disjoint
    // from every reported defect, or empty when that contour cannot form.
    // `regions` stays empty on failure so legacy callers never treat a partial
    // solve as a complete analysis.
    std::vector<std::vector<int>> partialCells;
    std::vector<int> cell(int outer) const;
    bool ok() const { return issues.empty(); }
};

// Cell-level selection result shared by preview, query and forming. Selection
// and forming use the exact same contour index set. `reason` is Chinese and
// explains open / self-intersecting / overlapping / reference-only rejections.
struct CellSelection {
    bool ok=false;
    int outer=-1;
    std::vector<int> contours;
    std::vector<int> holes;
    double area=0;
    std::string reason;
};

CellSelection selectCell(const Result& analysis, int outer);
CellSelection selectCell(const std::vector<Profile>& profiles, int outer);

// Accepts empty/open/invalid input and reports the first problem with a
// contour and edge location. Open contours are valid for saving but not forming.
Result analyze(const std::vector<Profile>& profiles);

} // namespace rad3d::regions
