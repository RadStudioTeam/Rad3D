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
    std::vector<int> cell(int outer) const;
    bool ok() const { return issues.empty(); }
};

// Accepts empty/open/invalid input and reports the first problem with a
// contour and edge location. Open contours are valid for saving but not forming.
Result analyze(const std::vector<Profile>& profiles);

} // namespace rad3d::regions
