// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <rad3d/solid.hpp>
#include <cstdint>
#include <string>
#include <vector>
#include <tuple>

namespace rad3d {

namespace refs {
enum class Target { Region, Vertex, Edge, Plane, Surface };
enum class Role { Profile, Start, End, Wall, Boundary, Intersection };
enum class Geometry { Polygon, Circle, Ellipse, Curve, Planar, Cylindrical, Corner, Line };
enum class Quantity { Single, OrderedSet };
enum class Verdict { Unique, Invalid, Stale, Unsupported, Missing, Ambiguous };

struct Origin {
    int producer=0, slot=0, body=0, sketch=0;
    std::uint64_t element=0, branch=0;
    Role role=Role::Profile;
    std::vector<Origin> incident;
    bool operator<(const Origin& rhs) const {
        return std::tie(producer,slot,body,sketch,element,branch,role) <
               std::tie(rhs.producer,rhs.slot,rhs.body,rhs.sketch,rhs.element,rhs.branch,rhs.role);
    }
    bool operator==(const Origin&) const = default;
};
struct Witness {
    Geometry geometry{};
    Plane frame{};
    int direction=1, winding=1;
    std::vector<std::uint64_t> adjacent;
    double first=0, last=1;
    int toleranceVersion=1;
    size_t boundaries=0;
    std::vector<std::uint64_t> holes;
    std::vector<Origin> border;
    Point axis{};
};
struct Binding { Origin origin; Witness evidence; };
}

enum class FeatureKind : unsigned char { SketchForm=0, ToolApply=1, Loft=2, Sweep=3 };
enum class FeatureOp : unsigned char { NewBody=0, Merge=1, CutDepth=2, ThroughCut=3 };

// Stable reference for a fillet/chamfer/shell edge. originalIndex is the
// one-based TopExp edge index at feature creation; midpoint/length are the
// geometric fingerprint used to remap the reference after upstream rebuilds.
struct EdgeReference {
    int originalIndex=0;
    Point midpoint{};
    double length=0;
    Point start{};
    Point end{};
    bool straight=false;
};

struct Feature {
    int id=0;
    FeatureKind kind=FeatureKind::SketchForm;
    std::wstring name;

    // SketchForm: references a sketch (current geometry in Document::sketches())
    // and records the operation that created/modified targetBodyId.
    int sketchId=0;
    int form=0;                    // 0 Extrude, 1 RevolveU, 2 RevolveV
    FeatureOp operation=FeatureOp::NewBody;
    double extent=0;               // signed mm (unused for ThroughCut)
    bool reverse=false;            // ThroughCut direction; CutDepth flips signed extent direction
    std::vector<int> regions;      // chosen region indices

    // ToolApply: params applied to targetBodyId. For modifiers (Fillet,
    // Chamfer, Shell), edgeRefs parallels tool.elements and is used to remap
    // edges on rebuild; for other tools tool.elements is used as-is.
    ToolParams tool{};
    std::vector<EdgeReference> edgeRefs;

    int targetBodyId=0;            // 0 for NewBody; target for merge/cut/tool
    int resultBodyId=0;            // result body id (last created body for copies)

    // Rebuild diagnostics. broken/error are updated by updateFeature/rebuild.
    bool broken=false;
    std::string error;
    std::vector<int> cell; // explicit outer profile followed by its direct holes
    // Loft: two sections. Sweep: section then path. profileA/profileB are zero-based
    // contour indices in sketchId/sketchIdB; the feature creates resultBodyId.
    int sketchIdB=0;
    int profileA=0;
    int profileB=0;
    // In operation order, including the retained half of a split.
    std::vector<int> outputBodies;
    bool createdSketch=false;
    // Runtime only. Local indices refer to this operation and its output slots.
    std::shared_ptr<const struct Evolution> evolution;
    // Ordered semantic inputs. Empty means that the original operation could
    // not prove lineage. Numeric tool indices alone do not authorize replay.
    std::vector<refs::Binding> selection;
};

struct SketchFeatureRequest {
    Sketch sketch;                 // id==0 creates a sketch; id>0 replaces that sketch
    FeatureOp operation=FeatureOp::NewBody;
    int form=0;
    double extent=0;
    bool reverse=false;
    std::vector<int> regions;
    int targetBodyId=0;
    std::wstring name;
    // Sketch objects are independent document objects.  Desktop preview tools
    // hide the source sketch after forming; the iPad workspace keeps it
    // editable and visible on the canvas after the feature is committed.
    bool keepSketchVisible=false;
    std::vector<int> cell;
};

} // namespace rad3d
