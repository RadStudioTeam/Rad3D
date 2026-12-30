// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "evolution.hpp"
#include "occt_display.hpp"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <cmath>

namespace rad3d {
const std::vector<std::vector<int>>& Solid::splitCorners(const Evolution& record) {
    return record.splitCorners;
}

std::vector<Solid::FaceImage> Solid::faceImages(const Evolution& record) {
    using Type=FaceImage::Type;
    using Role=Evolution::Role;
    using Change=Evolution::Change;
    std::vector<FaceImage> images;
    if (record.steps.size()!=record.recordedSteps) return images;
    for (const auto& step:record.steps) {
        if (step.kind!=Evolution::Kind::Face) continue;
        if (step.operand==1 && step.change!=Change::Generated) {
            const auto type=step.change==Change::Unknown ? Type::Unknown :
                            step.change==Change::Deleted ? Type::Removed : Type::Continuation;
            images.push_back({step.source,step.slot,step.output,type,0,0});
        } else if (step.element && step.output &&
                   (step.role==Role::Wall || step.role==Role::Start || step.role==Role::End)) {
            const auto type=step.role==Role::Wall?Type::Wall:step.role==Role::Start?Type::Start:Type::End;
            images.push_back({0,step.slot,step.output,type,step.element,step.segment});
        }
    }
    return images;
}

std::vector<Solid::Link> Solid::topologyLinks(const Evolution& history) {
    std::vector<Link> result;
    using State=Link::State;
    for (const auto& input:history.inputs) {
        const bool vertex=input.kind==Evolution::Kind::Vertex;
        if (input.faces.size()<(vertex?3u:2u)) continue;
        auto relation=history.trace(input.kind,1,input.source);
        const auto state=!relation.complete?State::Unknown:relation.deleted()?State::Deleted:
                         relation.split() || relation.merged?State::Multiple:State::Unique;
        result.push_back({vertex,input.faces,state});
    }
    return result;
}

namespace {
template<class T> Point point(const T& p) { return {p.X(),p.Y(),p.Z()}; }
using Map=NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher>;
std::vector<int> children(const TopoDS_Shape& parent,TopAbs_ShapeEnum type,const Map& map) {
    std::vector<int> result;
    for (TopExp_Explorer it(parent,type);it.More();it.Next()) result.push_back(map.FindIndex(it.Current()));
    std::sort(result.begin(),result.end());
    result.erase(std::unique(result.begin(),result.end()),result.end());
    return result;
}
}

std::vector<Solid::Topology> Solid::topology() const {
    using Type=Topology::Type;
    if (isMesh()) return {};
    const auto shape=OcctDisplay::shape(*this);
    Map faces,edges,vertices;
    TopExp::MapShapes(shape,TopAbs_FACE,faces);
    TopExp::MapShapes(shape,TopAbs_EDGE,edges);
    TopExp::MapShapes(shape,TopAbs_VERTEX,vertices);
    std::vector<std::vector<int>> sides(edges.Extent()+1),corners(vertices.Extent()+1);
    std::vector<Topology> facts;
    for (int i=1;i<=faces.Extent();++i) {
        const auto f=TopoDS::Face(faces(i));
        auto border=children(f,TopAbs_EDGE,edges);
        for (int id:border) sides[id].push_back(i);
        for (int id:children(f,TopAbs_VERTEX,vertices)) corners[id].push_back(i);
        BRepAdaptor_Surface surface(f);
        GProp_GProps props;
        BRepGProp::SurfaceProperties(f,props);
        if (surface.GetType()==GeomAbs_Plane) {
            const auto plane=facePlane(i);
            facts.push_back({Type::Plane,i,point(props.CentreOfMass()),plane.normal,props.Mass(),
                             0,1,{i},border});
        } else if (surface.GetType()==GeomAbs_Cylinder) {
            auto cylinder=surface.Cylinder();
            // Project the face centroid to its own axis, independent of seam placement.
            auto axis=cylinder.Axis();
            auto center=axis.Location().Translated(gp_Vec(axis.Direction())*
                gp_Vec(axis.Location(),props.CentreOfMass()).Dot(gp_Vec(axis.Direction())));
            facts.push_back({Type::Cylinder,i,point(center),point(axis.Direction()),cylinder.Radius(),
                surface.LastUParameter()-surface.FirstUParameter(),
                f.Orientation()==TopAbs_REVERSED?-1:1,{i},border});
        } else {
            facts.push_back({Type::Unsupported,i,{},{},0,0,0,{i},border});
        }
    }
    std::vector<std::vector<int>> incident(vertices.Extent()+1);
    for (int i=1;i<=edges.Extent();++i) {
        auto e=TopoDS::Edge(edges(i));
        if (BRep_Tool::Degenerated(e) || sides[i].size()!=2) continue;
        for (int vertex:children(e,TopAbs_VERTEX,vertices)) incident[vertex].push_back(i);
        BRepAdaptor_Curve curve(e);
        if (curve.GetType()!=GeomAbs_Line && curve.GetType()!=GeomAbs_Circle) continue;
        const bool line=curve.GetType()==GeomAbs_Line;
        GProp_GProps props;
        BRepGProp::LinearProperties(e,props);
        if (props.Mass()<=1e-7) continue;
        facts.push_back({line?Type::Line:Type::Circle,i,point(props.CentreOfMass()),
            line?point(curve.Line().Direction()):point(curve.Circle().Axis().Direction()),
            props.Mass(),curve.LastParameter()-curve.FirstParameter(),1,sides[i],
            children(e,TopAbs_VERTEX,vertices)});
    }
    for (int i=1;i<=vertices.Extent();++i) {
        if (corners[i].size()<3) continue; // exclude periodic seam artefacts
        facts.push_back({Type::Vertex,i,point(BRep_Tool::Pnt(TopoDS::Vertex(vertices(i)))),
                         {},0,0,1,corners[i],incident[i]});
    }
    return facts;
}
}
