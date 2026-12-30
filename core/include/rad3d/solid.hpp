// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <iosfwd>
class TopoDS_Shape;

namespace rad3d {
namespace refs { class Snapshot; }
struct Plane;
struct Profile;
enum class Form;
struct Point { double x{}, y{}, z{}; };
struct MeshTopology {
    struct Segment { Point a, b; int edge; };
    std::vector<int> faces; // one local face index per triangle
    std::vector<Segment> segments;
    std::vector<float> normals; // shaded views only, xyz per triangle corner
};
enum class BooleanOp { Fuse, Cut, Common };
enum class ToolKind { Move, Rotate, Copy, Mirror, Linear, Circular, Fillet, Chamfer, Shell, PushPull, RotateEdge, Split, OffsetFaces, Scale, Align };
struct ToolParams {
    ToolKind kind=ToolKind::Move;
    // Split uses a nonzero plane normal, Scale uses positive XYZ factors. Zero retains axis/uniform mode.
    Point vector{}; // displacement, array step, point on axis/plane in mm, or PushPull outward normal
    int axis=2; // X=0, Y=1, Z=2
    double value=0; // radians for rotation/array step, mm for modifiers
    int count=2; // includes source
    std::vector<int> elements; // Align stores target body ID, optionally followed by source and target face IDs
    bool keep=false;
};
struct Metrics {
    std::array<double, 3> size_mm;
    double volume_mm3;
    int solid_count;
};
struct EdgeFingerprint {
    Point midpoint{};
    double length=0;
    Point start{};
    Point end{};
    bool straight=false;
};
// Planar face reference used by sketch supports. `anchor` is the centre of
// the face's world bounds projected to the plane, expressed in world
// coordinates. Sliding a prismatic face along its normal leaves the anchor
// unchanged, while cutting holes inside the face does not move its bounds.
struct FaceFingerprint {
    int index=0;                  // one-based TopExp face index
    Point normal{};               // outward unit normal
    Point planeOrigin{};          // projection of the world origin onto the plane
    Point right{};                // canonical in-plane X direction
    Point anchor{};               // tangential reference point on the plane
};

// Immutable handles keep OCCT types and ownership inside the library.
class Solid {
public:
    static Solid box(double x_mm, double y_mm, double z_mm, Point corner = {});
    static Solid cylinder(double radius, double height, Point base = {});
    static Solid sphere(double radius, Point center = {});
    // Wrap an already-built OCCT shape (used by advanced geometry operations).
    static Solid fromShape(const TopoDS_Shape& shape);
    Solid combine(BooleanOp operation, const Solid& tool) const;
    static Solid mounting_plate();
    static Solid form(const Plane&,const Profile&,Form,double amount);
    static Solid form(const Plane&,const std::vector<Profile>&,Form,double amount,
                      const std::vector<int>& selectedRegions={});
    // Builds an exact prism that spans the target along the sketch normal.
    // direction=+1 goes along the normal, -1 along its reverse. The start is
    // moved just outside the target so through cuts do not rely on coplanar
    // start faces. Throws if the requested direction does not meet the target.
    static Solid formThrough(const Plane&,const std::vector<Profile>&,int direction,
                             const Solid& target,const std::vector<int>& selectedRegions={});
    Plane facePlane(int face) const;
    static Solid read_step(const std::string& path);
    void write_step(const std::string& path) const;
    Metrics metrics() const;
    // Returns fingerprints for every planar face in one-based topology order.
    std::vector<FaceFingerprint> planarFaceFingerprints() const;
    // Return the unique matching curved face in this solid, or zero on loss/ambiguity.
    int matchCurvedFace(const Solid& previous,int previousIndex) const;
    // Stable-reference helpers for feature history. Edge indices use the same
    // one-based TopExp map order as ToolParams::elements.
    int edgeCount() const;
    EdgeFingerprint edgeFingerprint(int oneBasedIndex) const;
    // Conservative payload estimate for undo-history budgeting (topology
    // counts or triangle count; not a byte-exact BRep size).
    std::size_t estimatedBytes() const;
    Point center() const;
    Solid placed(Point pivot,Point axis,double radians,Point destination) const;
    std::vector<Solid> evaluate(const ToolParams&) const;
    bool isMesh() const;
    int triangles() const;
    static Solid readMesh(std::istream&, double scale=1);
    // Local indices are scoped to this exact serialization, never to later edits.
    struct ArchiveShape {
        int kind,local,shape,orientation,geometryType;
        std::vector<double> geometry;
        std::vector<std::array<int,2>> children;
    };
    static Solid readBrep(std::istream&,std::vector<ArchiveShape>* mapping=nullptr);
    void writeBrep(std::ostream&,std::vector<ArchiveShape>* mapping=nullptr) const;
    static std::vector<Solid> importStep(std::istream&);
    static void exportStep(std::ostream&,const std::vector<Solid>&);
    static void exportStl(std::ostream&,const std::vector<Solid>&,bool fine);
    // World-space triangulation in millimetres for exchange formats (3MF).
    // Exact shapes are meshed (fine: 0.03 mm, standard: 0.1 mm); reference
    // meshes reuse their existing triangulation.
    std::vector<std::array<Point,3>> meshTriangles(bool fine=false, MeshTopology* topology=nullptr, bool shaded=false) const;

private:
    static Solid checked(const TopoDS_Shape&);
    friend struct OcctDisplay;
    friend struct Evolution;
    friend class Document;
    Solid isolatedOperand() const;
    friend class refs::Snapshot;
    static int winding(const Profile&);
    struct FaceImage {
        int source, slot, output;
        enum class Type { Continuation, Start, End, Wall, Removed, Unknown } type;
        std::uint64_t element, segment;
    };
    static std::vector<FaceImage> faceImages(const struct Evolution&);
    static const std::vector<std::vector<int>>& splitCorners(const Evolution&);
    struct Link {
        bool vertex;
        std::vector<int> faces;
        enum class State { Unknown, Deleted, Unique, Multiple } state;
    };
    static std::vector<Link> topologyLinks(const Evolution&);
    struct Topology {
        enum class Type { Plane, Cylinder, Line, Circle, Vertex, Unsupported };
        Type type;
        int index;
        Point center, direction;
        double measure, span;
        int orientation;
        std::vector<int> faces;
        std::vector<int> boundaries;
    };
    std::vector<Topology> topology() const;
    static std::size_t traceBytes(const std::shared_ptr<const struct Evolution>&);
    std::shared_ptr<const struct Evolution> evolution_;
    struct Impl;
    explicit Solid(std::shared_ptr<const Impl> data);
    std::shared_ptr<const Impl> data_;
};
} // namespace rad3d
