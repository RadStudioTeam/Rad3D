// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include "references.hpp"
#include "../sketch/edit_tools.hpp"
#include <rad3d/advanced.hpp>
#include <rad3d/regions.hpp>
#include <Standard_Failure.hxx>
#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <sstream>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace rad3d {
namespace {
constexpr double kEdgeTolerance = 0.05;
constexpr double kSupportPlaneTolerance = 1e-3;
constexpr double kSupportAnchorTolerance = 1e-2;

std::string toUtf8(std::wstring_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i=0;i<text.size();++i) {
        std::uint32_t cp=static_cast<std::uint16_t>(text[i]);
        if (cp>=0xD800 && cp<=0xDBFF && i+1<text.size()) {
            const std::uint32_t low=static_cast<std::uint16_t>(text[i+1]);
            if (low>=0xDC00 && low<=0xDFFF) {
                ++i;
                cp=0x10000+((cp-0xD800)<<10)+(low-0xDC00);
            }
        }
        if (cp<0x80) out.push_back(static_cast<char>(cp));
        else if (cp<0x800) {
            out.push_back(static_cast<char>(0xC0|(cp>>6)));
            out.push_back(static_cast<char>(0x80|(cp&0x3F)));
        } else if (cp<0x10000) {
            out.push_back(static_cast<char>(0xE0|(cp>>12)));
            out.push_back(static_cast<char>(0x80|((cp>>6)&0x3F)));
            out.push_back(static_cast<char>(0x80|(cp&0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0|(cp>>18)));
            out.push_back(static_cast<char>(0x80|((cp>>12)&0x3F)));
            out.push_back(static_cast<char>(0x80|((cp>>6)&0x3F)));
            out.push_back(static_cast<char>(0x80|(cp&0x3F)));
        }
    }
    return out;
}

std::string occtFailureText(const Standard_Failure& error) {
    const char* text=nullptr;
    try { text=error.what(); } catch (...) {}
    if (!text || !*text) return {};
    try { return std::string(text); } catch (...) { return {}; }
}

bool isFaceIndexTool(ToolKind kind) {
    return kind==ToolKind::Shell || kind==ToolKind::PushPull || kind==ToolKind::OffsetFaces;
}

bool finitePoint(Point p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
Point subtract(Point a,Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
double dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
double lengthOf(Point a) { return std::sqrt(dot(a,a)); }
double distanceBetween(Point a,Point b) { return lengthOf(subtract(a,b)); }

// Locates the planar face that continues a captured support face. Prismatic
// faces keep their outward normal and tangential bounds centre when they
// slide along their normal (an upstream extrusion height change), while holes
// cut inside the face do not move its bounds. A same-plane + same-anchor
// candidate is preferred; otherwise a unique same-anchor candidate is used.
// A missing or ambiguous mapping fails instead of silently picking a face.
bool matchSupportFace(const Body& body,const SketchSupport& support,FaceFingerprint& resolved,
                      std::string& error) {
    if (body.solid.isMesh()) {
        error="support body is not an exact solid";
        return false;
    }
    if (!finitePoint(support.normal) || !finitePoint(support.anchor) ||
        !finitePoint(support.origin) || std::abs(lengthOf(support.normal)-1)>1e-8) {
        error="invalid support fingerprint";
        return false;
    }
    const Point n=support.normal;
    const auto faces=body.solid.planarFaceFingerprints();
    auto planeOffset=[&](const FaceFingerprint& face) {
        return std::abs(dot(subtract(face.planeOrigin,support.origin),n));
    };
    auto anchorDistance=[&](const FaceFingerprint& face) {
        const Point delta=subtract(face.anchor,support.anchor);
        const double along=dot(delta,n);
        return lengthOf(Point{delta.x-n.x*along,delta.y-n.y*along,delta.z-n.z*along});
    };
    std::vector<const FaceFingerprint*> anchored, exact, samePlane;
    for (const auto& face:faces) {
        if (dot(face.normal,n)<1.0-1e-6) continue;
        const double anchor=anchorDistance(face);
        const double offset=planeOffset(face);
        if (offset<=kSupportPlaneTolerance) samePlane.push_back(&face);
        if (anchor<=kSupportAnchorTolerance) {
            anchored.push_back(&face);
            if (offset<=kSupportPlaneTolerance) exact.push_back(&face);
        }
    }
    if (exact.size()==1) {
        resolved=*exact.front();
        return true;
    }
    if (exact.size()>1 || anchored.size()>1) {
        error="support face is ambiguous after rebuild";
        return false;
    }
    if (anchored.size()==1) {
        resolved=*anchored.front();
        return true;
    }
    error=samePlane.empty() ? "support face was lost" : "support face changed shape; reselect it";
    return false;
}

// Remaps a captured planar face fingerprint (normal, plane origin, anchor) onto
// planar faces of a rebuilt solid using the same tolerances as matchSupportFace:
// same normal and tangential anchor within kSupportAnchorTolerance, preferring an
// exact plane offset match and otherwise allowing a unique slide along the normal.
// Ambiguous or missing matches return false so callers fail explicitly instead of
// applying to a wrong face index.
bool matchFaceFingerprint(const FaceFingerprint& refFace,
                          const std::vector<FaceFingerprint>& faces,
                          FaceFingerprint& resolved) {
    const Point n=refFace.normal;
    if (!finitePoint(n) || std::abs(lengthOf(n)-1.0)>1e-3 ||
        !finitePoint(refFace.anchor) || !finitePoint(refFace.planeOrigin))
        return false;
    std::vector<const FaceFingerprint*> exact, anchored;
    for (const auto& face:faces) {
        if (dot(face.normal,n)<1.0-1e-5) continue;
        const Point delta=subtract(face.anchor,refFace.anchor);
        const double along=dot(delta,n);
        const double anchor=lengthOf(Point{delta.x-n.x*along,delta.y-n.y*along,delta.z-n.z*along});
        if (anchor>kSupportAnchorTolerance) continue;
        anchored.push_back(&face);
        if (std::abs(dot(subtract(face.planeOrigin,refFace.planeOrigin),n))<=kSupportPlaneTolerance)
            exact.push_back(&face);
    }
    if (exact.size()==1) {
        resolved=*exact.front();
        return true;
    }
    if (exact.size()>1 || anchored.size()>1) {
        // Several faces share the same normal and tangential anchor. Index
        // numbers are not identities across an upstream topology change (an
        // inserted similar face can reuse the old number), so require a
        // unique geometric match and otherwise force a reselection.
        return false;
    }
    if (anchored.size()==1) {
        resolved=*anchored.front();
        return true;
    }
    return false;
}

Point crossProduct(Point a,Point b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}

// A dimension edit moves a rectangular extrusion's cap centre by half the
// corner displacement. Derive the correspondence from the two sketches, not
// from the closest face or a persistent interpretation of the old face index.
struct RectangularCapResize {
    Point normal;
    Point shift;
};

std::optional<RectangularCapResize> rectangularCapResize(const Sketch& before,const Sketch& after) {
    const auto& plane=before.plane;
    if (before.id!=after.id || before.support.faceBound() || after.support.faceBound() ||
        before.support.datum!=after.support.datum || before.profiles.size()!=1 || after.profiles.size()!=1 ||
        distanceBetween(plane.origin,after.plane.origin)>1e-9 ||
        distanceBetween(plane.right,after.plane.right)>1e-9 ||
        distanceBetween(plane.normal,after.plane.normal)>1e-9 ||
        std::abs(lengthOf(plane.normal)-1)>1e-9 || std::abs(lengthOf(plane.right)-1)>1e-9 ||
        std::abs(dot(plane.normal,plane.right))>1e-9) return {};
    const auto& a=before.profiles.front();
    const auto& b=after.profiles.front();
    if (!a.rectangleShape() || !b.rectangleShape() || a.construction || b.construction ||
        a.start.u!=b.start.u || a.start.v!=b.start.v) return {};
    const UV old=a.chain[1].end, next=b.chain[1].end;
    if ((old.u-a.start.u)*(next.u-b.start.u)<=0 ||
        (old.v-a.start.v)*(next.v-b.start.v)<=0) return {};
    const double du=(next.u-old.u)/2, dv=(next.v-old.v)/2;
    const Point u=plane.right,v=crossProduct(plane.normal,u);
    return RectangularCapResize{plane.normal,{du*u.x+dv*v.x,du*u.y+dv*v.y,du*u.z+dv*v.z}};
}

Point rotateAround(Point p,Point center,Point axis,double angle) {
    const Point rel=subtract(p,center);
    const Point turned=crossProduct(axis,rel);
    const double c=std::cos(angle), s=std::sin(angle);
    const double along=dot(axis,rel)*(1.0-c);
    return {center.x+rel.x*c+turned.x*s+axis.x*along,
            center.y+rel.y*c+turned.y*s+axis.y*along,
            center.z+rel.z*c+turned.z*s+axis.z*along};
}
Point reflectPoint(Point p,Point center,Point normal) {
    const double along=2.0*dot(subtract(p,center),normal);
    return {p.x-normal.x*along,p.y-normal.y*along,p.z-normal.z*along};
}
Point reflectVector(Point v,Point normal) {
    const double along=2.0*dot(v,normal);
    return {v.x-normal.x*along,v.y-normal.y*along,v.z-normal.z*along};
}
Point axisVector(int axis) {
    return axis==0 ? Point{1,0,0} : (axis==1 ? Point{0,1,0} : Point{0,0,1});
}

struct FacePlacement {
    Point from,to,axis;
    double angle;
};
FacePlacement facePlacement(const Solid& source,const Solid& target,const ToolParams& tool) {
    auto plane=[](const Solid& solid,int id) {
        auto faces=solid.planarFaceFingerprints();
        auto it=std::ranges::find(faces,id,&FaceFingerprint::index);
        if (it==faces.end()) throw std::invalid_argument("贴合需要两个有效平面引用，请重新指定 (Align planar face reference invalid)");
        return *it;
    };
    auto a=plane(source,tool.elements.at(1)), b=plane(target,tool.elements.at(2));
    Point n{-b.normal.x,-b.normal.y,-b.normal.z};
    Point axis=crossProduct(a.normal,n);
    double len=lengthOf(axis);
    axis=len<1e-12 ? a.right : Point{axis.x/len,axis.y/len,axis.z/len};
    return {a.anchor,b.anchor,axis,std::atan2(len,dot(a.normal,n))};
}

// Rigid tool transforms move the body; attached sketches must ride along.
// Face fingerprints are transformed with the same rigid map so the normal
// rebuild-time remap (which also handles sliding faces) resolves them exactly.
void transformBoundSupports(Document::Bodies& bodies,Document::Sketches& sketches,int bodyId,
                            const ToolParams& tool,const Solid& before) {
    const bool mate=tool.kind==ToolKind::Align && tool.elements.size()==3;
    FacePlacement placement{};
    if (mate) {
        auto target=std::ranges::find(bodies,tool.elements.front(),&Body::id);
        if (target==bodies.end()) throw std::invalid_argument("贴合目标失效");
        placement=facePlacement(before,target->solid,tool);
    } else if (tool.kind==ToolKind::Align) {
        auto after=std::ranges::find(bodies,bodyId,&Body::id);
        if (after==bodies.end()) throw std::invalid_argument("Aligned body missing");
        ToolParams move;
        move.vector=subtract(after->solid.center(),before.center());
        transformBoundSupports(bodies,sketches,bodyId,move,before);
        return;
    }
    const bool move=tool.kind==ToolKind::Move;
    const bool rotate=tool.kind==ToolKind::Rotate || tool.kind==ToolKind::RotateEdge;
    const bool mirror=tool.kind==ToolKind::Mirror && !tool.keep;
    if (!move && !rotate && !mirror && !mate) return;
    Point center{}, axis{}, normal{};
    if (move) {
        axis={};
    } else if (rotate) {
        if (tool.kind==ToolKind::Rotate) {
            center=tool.vector;
            axis=axisVector(tool.axis);
        } else {
            if (tool.elements.size()!=1) return;
            const EdgeFingerprint fp=before.edgeFingerprint(tool.elements.front());
            center=fp.start;
            Point direction=subtract(fp.end,fp.start);
            const double span=lengthOf(direction);
            if (!(span>1e-9)) return;
            direction={direction.x/span,direction.y/span,direction.z/span};
            const double first=std::abs(direction.x)>1e-8 ? direction.x :
                (std::abs(direction.y)>1e-8 ? direction.y : direction.z);
            axis=first<0 ? Point{-direction.x,-direction.y,-direction.z} : direction;
        }
    } else {
        center=tool.vector;
        normal=axisVector(tool.axis);
    }
    auto movePoint=[&](Point p) -> Point {
        if (mate) {
            auto v=rotateAround(subtract(p,placement.from),{},placement.axis,placement.angle);
            return {v.x+placement.to.x,v.y+placement.to.y,v.z+placement.to.z};
        }
        if (move) return {p.x+tool.vector.x,p.y+tool.vector.y,p.z+tool.vector.z};
        if (rotate) return rotateAround(p,center,axis,tool.value);
        return reflectPoint(p,center,normal);
    };
    auto moveVector=[&](Point v) -> Point {
        if (mate) return rotateAround(v,{},placement.axis,placement.angle);
        if (move) return v;
        if (rotate) return rotateAround(v,Point{},axis,tool.value);
        return reflectVector(v,normal);
    };
    for (auto& sketch:sketches) {
        if (!sketch.support.faceBound() || sketch.support.body!=bodyId) continue;
        const Plane old=sketch.plane;
        Point transformedNormal=moveVector(old.normal);
        const double scale=lengthOf(transformedNormal);
        if (!(scale>1e-12)) continue;
        transformedNormal={transformedNormal.x/scale,transformedNormal.y/scale,transformedNormal.z/scale};
        const Point sample=movePoint(old.origin);
        const double offset=dot(transformedNormal,sample);
        sketch.plane.origin={transformedNormal.x*offset,transformedNormal.y*offset,transformedNormal.z*offset};
        sketch.plane.normal=transformedNormal;
        sketch.plane.right=moveVector(old.right);
        sketch.support.origin=sketch.plane.origin;
        sketch.support.normal=transformedNormal;
        sketch.support.anchor=movePoint(sketch.support.anchor);
    }
}

Form formFromIndex(int form) {
    switch (form) {
    case 0: return Form::Extrude;
    case 1: return Form::RevolveU;
    case 2: return Form::RevolveV;
    default: throw std::invalid_argument("Unknown form");
    }
}

bool validSketchOperation(FeatureOp op) {
    return op==FeatureOp::NewBody || op==FeatureOp::Merge ||
           op==FeatureOp::CutDepth || op==FeatureOp::ThroughCut;
}

bool hasSketch(const Document& doc,int id) {
    return std::ranges::any_of(doc.sketches(),[id](const Sketch& s){ return s.id==id; });
}

std::wstring toolBaseName(ToolKind kind) {
    switch (kind) {
    case ToolKind::Move: return L"移动";
    case ToolKind::Rotate: return L"旋转";
    case ToolKind::RotateEdge: return L"绕边旋转";
    case ToolKind::Copy: return L"复制";
    case ToolKind::Mirror: return L"镜像";
    case ToolKind::Linear: return L"线性阵列";
    case ToolKind::Circular: return L"环形阵列";
    case ToolKind::Fillet: return L"圆角";
    case ToolKind::Chamfer: return L"倒角";
    case ToolKind::Shell: return L"抽壳";
    case ToolKind::Split: return L"分割";
    case ToolKind::OffsetFaces: return L"偏移";
    case ToolKind::Scale: return L"缩放";
    case ToolKind::Align: return L"对齐";
    case ToolKind::PushPull: return L"推拉面";
    }
    return L"工具";
}

// Builds the sweep solid for a sketch feature exactly as it is replayed later.
Solid buildSketchTool(const Document& scratch,const Sketch& s,FeatureOp op,int form,
                      double extent,bool reverse,const std::vector<int>& regions,int target,
                      const std::vector<int>& cell) {
    std::vector<Profile> picked;
    if (!cell.empty()) {
        if (!regions.empty() || regions::analyze(s.profiles).cell(cell.front())!=cell)
            throw std::invalid_argument("草图选区边界已改变，请重新选择区域");
        for (int i:cell) picked.push_back(s.profiles.at(i));
    }
    const auto& profiles=cell.empty()?s.profiles:picked;
    try {
        if (op==FeatureOp::ThroughCut) {
            const Body& body=scratch.get(target);
            if (!body.visible) throw std::invalid_argument("目标实体已隐藏 (Hidden target)");
            if (body.solid.isMesh()) throw std::invalid_argument("贯穿切除需要精确实体目标 (Through cut requires an exact target)");
            return Solid::formThrough(s.plane,profiles,reverse?1:-1,body.solid,regions);
        }
        // extent is stored signed along the sketch normal (CutDepth callers pass -abs by
        // default to cut along -normal); CutDepth reverse flips that signed extent so
        // creation and feature replay use the identical effective direction.
        if (!std::isfinite(extent) || std::abs(extent)<1e-7 || std::abs(extent)>1e6)
            throw std::invalid_argument("成型尺寸必须为非零有限值且不超过 1e6 mm (Zero or nonfinite extent)");
        const double signedExtent = (op==FeatureOp::CutDepth && reverse) ? -extent : extent;
        return Solid::form(s.plane,profiles,formFromIndex(form),signedExtent,regions);
    } catch (const std::invalid_argument& error) {
        throw std::invalid_argument(std::string("成型参数或轮廓区域无效 (Invalid form profile/region): ")+
                                    (error.what()?error.what():""));
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::string("成型几何构建失败 (Form failed): ")+
                                 (error.what()?error.what():""));
    }
}

Sketch closedSection(const Sketch& source,int profile,const char* label) {
    if (profile<0 || profile>=int(source.profiles.size()))
        throw std::invalid_argument(std::string(label)+" contour index is out of range");
    const auto analysis=regions::analyze(source.profiles);
    if (!analysis.ok())
        throw std::invalid_argument(std::string(label)+" sketch regions are invalid");
    const auto cell=analysis.cell(profile);
    if (cell.empty())
        throw std::invalid_argument(std::string(label)+" is not a closed region");
    if (cell.size()!=1)
        throw std::invalid_argument(std::string(label)+" must be a single closed contour without holes");
    Sketch section;
    section.name=source.name;
    section.plane=source.plane;
    section.profiles={source.profiles[size_t(profile)]};
    return section;
}

Solid buildProfilePair(FeatureKind kind,const Sketch& a,int profileA,const Sketch& b,int profileB) {
    if (kind==FeatureKind::Sweep) {
        if (a.id==b.id) throw std::invalid_argument("扫掠路径和截面须来自不同草图");
        if (profileB<0 || profileB>=int(b.profiles.size())) throw std::invalid_argument("扫掠路径已失效");
        const auto section=closedSection(a,profileA,"Sweep section");
        Sketch path;
        path.name=b.name;
        path.plane=b.plane;
        path.profiles={b.profiles.at(profileB)};
        auto outcome=sweep(section,path);
        if (!outcome.ok || !outcome.solid) {
            if (outcome.issue==AdvancedIssue::PathDiscontinuous)
                throw std::invalid_argument("扫掠路径在第 "+std::to_string(outcome.edge)+" 条边断开");
            throw std::invalid_argument("扫掠失败 "+outcome.message);
        }
        return *outcome.solid;
    }
    const Sketch sectionA=closedSection(a,profileA,"Section A");
    const Sketch sectionB=closedSection(b,profileB,"Section B");
    const AdvancedOutcome outcome=loft(sectionA,sectionB);
    if (!outcome.ok || !outcome.solid) {
        std::string detail=outcome.message;
        if (detail.empty()) detail="loft failed";
        throw std::invalid_argument("放样失败：截面无效或不兼容 (Loft failed): "+detail);
    }
    return *outcome.solid;
}

// True when a recorded feature depends on the sketch id (either as a sketch
// form source, a section or a path).
bool featureUsesSketch(const Feature& feature,int sketchId) {
    if (feature.kind==FeatureKind::SketchForm) return feature.sketchId==sketchId;
    if (feature.kind==FeatureKind::Loft || feature.kind==FeatureKind::Sweep)
        return feature.sketchId==sketchId || feature.sketchIdB==sketchId;
    return false;
}

// Matches one captured edge reference against a candidate fingerprint on the
// rebuilt target. Straight references are matched by support line (direction
// plus infinite-line distance) so upstream height changes keep the reference
// alive; curved references use midpoint and length within 0.05 mm.
bool matchEdgeReference(const EdgeReference& ref,const EdgeFingerprint& cand,double& score) {
    if (ref.straight!=cand.straight) return false;
    if (!finitePoint(ref.midpoint)||!finitePoint(ref.start)||!finitePoint(ref.end)||
        !std::isfinite(ref.length)||ref.length<0) return false;
    if (!finitePoint(cand.midpoint)||!finitePoint(cand.start)||!finitePoint(cand.end)||
        !std::isfinite(cand.length)) return false;
    if (!(cand.length>1e-9)) return false;
    if (ref.straight) {
        const Point refDir=subtract(ref.end,ref.start);
        const Point candDir=subtract(cand.end,cand.start);
        const double refSpan=lengthOf(refDir);
        const double candSpan=lengthOf(candDir);
        if (!(refSpan>1e-9) || !(candSpan>1e-9)) return false;
        // A captured straight reference stores length == endpoint distance.
        if (std::abs(ref.length-refSpan)>1e-3*std::max(1.0,refSpan)) return false;
        const Point rd{refDir.x/refSpan,refDir.y/refSpan,refDir.z/refSpan};
        const Point cd{candDir.x/candSpan,candDir.y/candSpan,candDir.z/candSpan};
        if (std::abs(dot(rd,cd))<1.0-1e-4) return false;
        const Point samples[3]={
            ref.start,
            {(ref.start.x+ref.end.x)*0.5,(ref.start.y+ref.end.y)*0.5,(ref.start.z+ref.end.z)*0.5},
            ref.end
        };
        double total=0;
        for (const Point& p:samples) {
            const Point rel=subtract(p,cand.start);
            const double along=dot(rel,cd);
            const Point perp=subtract(rel,{cd.x*along,cd.y*along,cd.z*along});
            const double perpDistance=lengthOf(perp);
            if (!(perpDistance<=kEdgeTolerance)) return false;
            double overshoot=0;
            if (along<0) overshoot=-along;
            else if (along>cand.length) overshoot=along-cand.length;
            total+=perpDistance+overshoot;
        }
        // A reference that spans past the candidate (for example after the
        // original edge was split into collinear fragments) is not a unique
        // continuation. Reject it before scoring can pick one fragment.
        if (total>kEdgeTolerance) return false;
        score=total;
        return true;
    }
    const double midpointDistance=distanceBetween(ref.midpoint,cand.midpoint);
    const double lengthDelta=std::abs(ref.length-cand.length);
    if (!(midpointDistance<=kEdgeTolerance) || !(lengthDelta<=kEdgeTolerance)) return false;
    score=midpointDistance+lengthDelta;
    return true;
}

// Maps stored edge references to current one-based edge indices on `solid`.
// Multiple geometric matches require explicit selection.
std::vector<int> mapEdgeReferences(const Solid& solid,const std::vector<EdgeReference>& refs) {
    const int count=solid.edgeCount();
    std::vector<int> mapped;
    mapped.reserve(refs.size());
    for (std::size_t index=0;index<refs.size();++index) {
        const EdgeReference& ref=refs[index];
        int best=0;

        for (int edge=1;edge<=count;++edge) {
            const EdgeFingerprint candidate=solid.edgeFingerprint(edge);
            double score=0;
            if (!matchEdgeReference(ref,candidate,score)) continue;
            if (best) throw std::runtime_error("Edge reference ambiguous: edgeRef["+std::to_string(index)+"]");
            best=edge;
        }
        if (best==0) {
            std::ostringstream message;
            message<<"Edge reference lost: edgeRef["<<index<<"] originalIndex="
                   <<ref.originalIndex<<" has no matching edge on the target body"
                   <<"；边引用已失效，请重新指定";
            throw std::runtime_error(message.str());
        }
        if (std::ranges::find(mapped,best)!=mapped.end()) throw std::runtime_error("Repeated edge input");
        mapped.push_back(best);
    }
    return mapped;
}

template<class T> auto findBody(T& bodies, int id) {
    auto it = std::ranges::find(bodies,id,&Body::id);
    if (it == bodies.end()) throw std::invalid_argument("未知实体 (Unknown body)");
    return it;
}
std::string makeIdentity() {
    static std::atomic<std::uint64_t> sequence{0};
    std::uint64_t high=0,low=0;
    try {
        std::random_device rd;
        high=(std::uint64_t(rd())<<32)|rd();
        low=(std::uint64_t(rd())<<32)|rd();
    } catch (...) {
        high=std::uint64_t(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    }
    low^=++sequence*0x9e3779b97f4a7c15ULL;
    std::ostringstream out;
    out<<std::hex<<std::setfill('0')<<std::setw(16)<<high<<std::setw(16)<<low;
    return out.str();
}
}

std::vector<std::vector<int>> Document::matchingEdgeSlots(int body,const std::vector<EdgeReference>& refs) const {
    const auto& solid=get(body).solid;
    const int count=solid.edgeCount();
    std::vector<std::vector<int>> result(refs.size());
    for (int edge=1;edge<=count;++edge) {
        const auto fingerprint=solid.edgeFingerprint(edge);
        for (size_t i=0;i<refs.size();++i) {
            double score=0;
            if (matchEdgeReference(refs[i],fingerprint,score)) result[i].push_back(edge);
        }
    }
    return result;
}

std::vector<int> Document::matchingEdges(int body,const EdgeReference& ref) const {
    const auto& solid=get(body).solid;
    const int count=solid.edgeCount();
    std::vector<int> matches;
    for (int edge=1;edge<=count;++edge) {
        double score=0;
        if (matchEdgeReference(ref,solid.edgeFingerprint(edge),score)) matches.push_back(edge);
    }
    return matches;
}

Document::Session::Session() {
    static std::atomic<std::uint64_t> next{0};
    value=++next;
}

Document::Document() : identity(makeIdentity()) {}

Document Document::independentCopy() const {
    requireDeliverableHistory();
    Document fork=*this;
    fork.identity=makeIdentity();
    fork.savedId.clear();
    fork.savedRevision=0;
    if (fork.identity==identity) throw std::runtime_error("Cannot allocate independent document ID");
    return fork;
}

namespace {
template<class Fn>
void visitElements(auto& sketch,Fn fn) {
    for (auto& profile:sketch.profiles) {
        fn(profile.elementId);
        for (auto& edge:profile.chain) fn(edge.elementId);
    }
}

// Preserve identities only within the same sketch. A newly inserted copy
// must not inherit its source's identity, even across an undo branch.
std::uint64_t assignElements(Document::Sketches& incoming,const Document::Sketches& previous,
                             std::uint64_t next,bool restoring) {
    std::set<std::uint64_t> seen;
    if (restoring) {
        for (const auto& sketch:incoming) visitElements(sketch,[&](auto id) {
            if (id==UINT64_MAX || (id && !seen.insert(id).second))
                throw std::invalid_argument("Invalid or duplicate sketch element identity");
            next=std::max(next,id+1);
        });
    }
    for (auto& sketch:incoming) {
        auto old=std::ranges::find(previous,sketch.id,&Sketch::id);
        std::map<std::uint64_t,std::uint64_t> owners;
        if (old!=previous.end()) for (const auto& p:old->profiles) {
            owners.emplace(p.elementId,0);
            for (const auto& edge:p.chain) owners.emplace(edge.elementId,p.elementId);
        }
        auto bind=[&](std::uint64_t& id,std::uint64_t owner) {
            if (id && restoring) return;
            if (id && old!=previous.end()) {
                auto found=owners.find(id);
                if (found!=owners.end() && found->second!=owner)
                    throw std::invalid_argument("Sketch element identity changed owner");
                if (!seen.insert(id).second)
                    throw std::invalid_argument("Duplicate sketch element identity");
                if (found!=owners.end()) return;
            }
            if (next==UINT64_MAX) throw std::overflow_error("Sketch element IDs exhausted");
            id=next++;
        };
        for (auto& profile:sketch.profiles) {
            bind(profile.elementId,0);
            for (auto& edge:profile.chain) bind(edge.elementId,profile.elementId);
        }
    }
    return next;
}
}

const Body& Document::get(int id) const { return *findBody(current,id); }

std::size_t Document::estimate(const Bodies& bodies,const Sketches& sketches) const {
    std::size_t total=64;
    for (const auto& feature:features.list)
        total+=Solid::traceBytes(feature.evolution);
    for (const auto& body:bodies)
        total+=96+body.name.size()*2+body.solid.estimatedBytes();
    for (const auto& sketch:sketches) {
        total+=128+sketch.name.size()*2;
        for (const auto& profile:sketch.profiles)
            total+=64+sizeof(Profile)+profile.chain.size()*sizeof(Segment);
        total+=sketch.constraints.size()*(sizeof(Constraint)+32);
        for (const auto& pattern:sketch.patterns)
            total+=sizeof(SketchPattern)+pattern.sources.size()*sizeof(int);
    }
    return total;
}

void Document::commit(Bodies next) {
    commit(std::move(next),drawings);
}

void Document::commit(Bodies next,Sketches sketches) {
    const auto allocated=assignElements(sketches,drawings,elementWatermark,false);
    if (rev==UINT64_MAX) throw std::overflow_error("Document revisions exhausted");
    auto bytes=estimate(current,drawings);
    // Finish potentially throwing allocations before invalidating redo or moving live data.
    Snapshot prior{{},{},features,bytes};
    past.reserve(past.size()+1);
    for (const auto& snapshot:future) historyMemory-=snapshot.bytes;
    future.clear();
    prior.bodies=std::move(current);
    prior.sketches=std::move(drawings);
    past.push_back(std::move(prior));
    historyMemory+=bytes;
    trimHistory();
    current = std::move(next);
    drawings=std::move(sketches);
    elementWatermark=allocated;
    ++rev;
}

void Document::setHistoryBudget(std::size_t maxSteps,std::size_t maxBytes) {
    if (maxSteps<1 || maxBytes<1) throw std::invalid_argument("Invalid history budget");
    historyMaxSteps=maxSteps;
    historyMaxBytes=maxBytes;
    trimHistory();
}

void Document::isolateOperand(int body) {
    auto it=std::ranges::find(current,body,&Body::id);
    if (it==current.end()) throw std::invalid_argument("Unknown operand");
    it->solid=it->solid.isolatedOperand();
}

bool Document::reservePublication(std::size_t bytes) {
    if (!historyMaxSteps || bytes>historyMaxBytes || rev==UINT64_MAX ||
        bytes>std::numeric_limits<size_t>::max()-historyMemory || past.size()==past.max_size())
        return false;
    past.reserve(past.size()+1);
    return true;
}

// After reservePublication, the caller holds the same serial access through
// receipt publication. Preserve the live session, persistence and diagnostics.
void Document::publish(Document&& w,std::size_t bytes) noexcept {
    static_assert(std::is_nothrow_move_constructible_v<Snapshot> &&
                  std::is_nothrow_move_assignable_v<Snapshot>);
    for (auto& item:future) historyMemory-=item.bytes;
    future.clear();
    past.push_back({std::move(current),std::move(drawings),std::move(features),bytes});
    historyMemory+=bytes;
    trimHistory();
    current=std::move(w.current);
    drawings=std::move(w.drawings);
    features=std::move(w.features);
    serial=w.serial;
    nextId=w.nextId;
    elementWatermark=w.elementWatermark;
    featureWatermark=w.featureWatermark;
    ++rev;
}

void Document::trimHistory() {
    while (historySteps()>historyMaxSteps ||
           (historyMemory>historyMaxBytes && historySteps()>1)) {
        if (!past.empty()) {
            historyMemory-=past.front().bytes;
            past.erase(past.begin());
        } else if (future.size()>1) {
            historyMemory-=future.front().bytes;
            future.erase(future.begin());
        } else break;
    }
}

int Document::add(std::wstring name, Solid solid) {
    return append(std::move(name),{std::move(solid)});
}

Document Document::restore(Bodies bodies,int next,Sketches sketches,int nextSketch,
                           std::string documentId,std::uint64_t revision,int featureFloor,std::uint64_t elementFloor) {
    int last=0;
    for (const auto& b : bodies) {
        if (b.id<=last || b.name.empty()) throw std::invalid_argument("Invalid body");
        last=b.id;
    }
    if (next<=last) throw std::invalid_argument("Invalid ID sequence");
    Document doc;
    if (!documentId.empty()) {
        if (documentId.size()>128 ||
            !std::ranges::all_of(documentId,[](char c){
                return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_';
            }))
            throw std::invalid_argument("Invalid document id");
        doc.identity=std::move(documentId);
    }
    if (featureFloor<1 || !elementFloor) throw std::invalid_argument("Invalid identity counters");
    doc.featureWatermark=featureFloor;
    doc.elementWatermark=assignElements(sketches,{},elementFloor,true);
    doc.rev=revision;
    doc.current=std::move(bodies);
    doc.nextId=next;
    last=0;
    for (const auto& s:sketches) {
        if (s.id<=last) throw std::invalid_argument("Invalid sketch id");
        s.validate();
        last=s.id;
    }
    if (nextSketch<=last) throw std::invalid_argument("Invalid sketch sequence");
    doc.drawings=std::move(sketches);
    doc.serial=nextSketch;
    return doc;
}

int Document::append(std::wstring name, std::vector<Solid> shapes) {
    if (shapes.empty() || name.empty() || shapes.size()>size_t(std::numeric_limits<int>::max()-nextId))
        throw std::invalid_argument("Invalid import");
    auto next = current;
    int id=nextId;
    for (auto& shape : shapes) {
        auto label=shapes.size()==1 ? name : name+L" "+std::to_wstring(id-nextId+1);
        next.push_back({id++,std::move(label),std::move(shape)});
    }
    commit(std::move(next));
    nextId=id;
    markDetachedIfActive("Add body");
    return current.back().id;
}

void Document::rename(int id, std::wstring name) {
    if (name.find_first_not_of(L" \t\r\n") == std::wstring::npos)
        throw std::invalid_argument("Empty name");
    auto next = current;
    findBody(next,id)->name = std::move(name);
    commit(std::move(next));
}

void Document::setAppearance(int id,std::string color,std::string material) {
    if (color.size()!=7 || color[0]!='#')
        throw std::invalid_argument("Color must be #RRGGBB");
    for (size_t i=1;i<color.size();++i) {
        const unsigned char c=static_cast<unsigned char>(color[i]);
        if (!std::isxdigit(c)) throw std::invalid_argument("Color must be #RRGGBB");
        color[i]=static_cast<char>(std::toupper(c));
    }
    const auto first=material.find_first_not_of(" \t\r\n");
    if (first==std::string::npos) throw std::invalid_argument("Empty material");
    const auto last=material.find_last_not_of(" \t\r\n");
    material=material.substr(first,last-first+1);
    if (material.size()>64) throw std::invalid_argument("Material name too long");
    for (unsigned char c:material)
        if (c<0x20 || c==0x7f) throw std::invalid_argument("Invalid material name");
    auto next=current;
    auto& body=*findBody(next,id);
    if (body.color==color && body.material==material) return;
    body.color=std::move(color);
    body.material=std::move(material);
    commit(std::move(next));
}

void Document::toggle(int id) {
    auto next = current;
    auto body = findBody(next,id);
    body->visible = !body->visible;
    commit(std::move(next));
}

void Document::remove(int id) {
    auto next = current;
    next.erase(findBody(next,id));
    commit(std::move(next));
    markDetachedIfActive("Remove body");
}

void Document::setVisibilities(const std::vector<int>& visibleBodies,const std::vector<int>& visibleSketches) {
    auto next=current;
    auto nextSketches=drawings;
    for (int id:visibleBodies) (void)findBody(next,id);
    for (int id:visibleSketches) {
        if (std::ranges::find(nextSketches,id,&Sketch::id)==nextSketches.end())
            throw std::invalid_argument("Unknown sketch");
    }
    bool changed=false;
    for (auto& body:next) {
        bool visible=std::ranges::find(visibleBodies,body.id)!=visibleBodies.end();
        changed|=body.visible!=visible;
        body.visible=visible;
    }
    for (auto& sketch:nextSketches) {
        bool visible=std::ranges::find(visibleSketches,sketch.id)!=visibleSketches.end();
        changed|=sketch.visible!=visible;
        sketch.visible=visible;
    }
    if (changed) commit(std::move(next),std::move(nextSketches));
}

void Document::combine(int a, int b, BooleanOp op, bool keep) {
    if (a == b) throw std::invalid_argument("布尔目标与工具实体不能相同 (Same operand)");
    auto next = current;
    auto& target = *findBody(next,a);
    auto tool = findBody(next,b);
    if (!target.visible || !tool->visible) throw std::invalid_argument("布尔源实体必须可见 (Hidden operand)");
    auto result = target.solid.combine(op,tool->solid);
    if (op == BooleanOp::Cut && !(result.metrics().volume_mm3 < target.solid.metrics().volume_mm3-1e-9))
        throw std::runtime_error("差集未切除任何材料：与目标无交集 (Nothing removed)");
    target.solid = std::move(result);
    if (keep) tool->visible = false;
    else next.erase(tool);
    commit(std::move(next));
    markDetachedIfActive("Combine bodies");
}

void Document::cutProfile(int id,const Solid& cutter) {
    auto next=current;
    auto& target=*findBody(next,id);
    if (!target.visible) throw std::invalid_argument("目标实体已隐藏 (Hidden target)");
    auto result=target.solid.combine(BooleanOp::Cut,cutter);
    if (!(result.metrics().volume_mm3<target.solid.metrics().volume_mm3-1e-9))
        throw std::runtime_error("切除轮廓与目标实体无交集 (No intersection)");
    target.solid=std::move(result);
    commit(std::move(next));
    markDetachedIfActive("Profile cut");
}

int Document::apply(int id,const ToolParams& p) {
    const auto& body=get(id);
    if (!body.visible || body.solid.isMesh()) throw std::invalid_argument("请选择可见的精确实体 (Select a visible solid)");
    if (p.kind==ToolKind::Align) {
        if ((p.elements.size()!=1 && p.elements.size()!=3) || p.elements.front()==id || p.axis<0 || p.axis>2)
            throw std::invalid_argument("对齐目标无效：请选择另一实体并指定 0..2 的轴 (Invalid Align target or axis)");
        const auto& other=get(p.elements.front());
        if (!other.visible || other.solid.isMesh()) throw std::invalid_argument("对齐目标不可用：隐藏或为网格 (Align target unavailable)");
        if (p.elements.size()==3) {
            auto m=facePlacement(body.solid,other.solid,p);
            auto next=current;
            findBody(next,id)->solid=body.solid.placed(m.from,m.axis,m.angle,m.to);
            commit(std::move(next));
            markDetachedIfActive("Mate");
            return id;
        }
        auto a=body.solid.center(), b=other.solid.center();
        ToolParams move;
        move.vector={p.axis==0?b.x-a.x:0,p.axis==1?b.y-a.y:0,p.axis==2?b.z-a.z:0};
        // Idempotent align: already aligned along this axis needs no Move (zero Move is rejected).
        if (std::hypot(move.vector.x,std::hypot(move.vector.y,move.vector.z))<=1e-9) return id;
        return apply(id,move);
    }
    auto results=body.solid.evaluate(p);
    if (p.kind==ToolKind::Copy || p.kind==ToolKind::Linear || p.kind==ToolKind::Circular ||
        (p.kind==ToolKind::Mirror && p.keep))
        return append(body.name+L" (copy)",std::move(results));
    auto next=current;
    findBody(next,id)->solid=std::move(results.at(0));
    if (p.kind==ToolKind::Split) {
        if (nextId==std::numeric_limits<int>::max()) throw std::overflow_error("Body id overflow");
        auto second=body;
        second.id=nextId;
        second.name+=L" (分割)";
        second.solid=std::move(results.at(1));
        next.push_back(std::move(second));
        commit(std::move(next));
        markDetachedIfActive("Split");
        return nextId++;
    }
    commit(std::move(next));
    markDetachedIfActive("Apply tool");
    return id;
}

const Sketch& Document::sketch(int id) const {
    auto it=std::ranges::find(drawings,id,&Sketch::id);
    if (it==drawings.end()) throw std::invalid_argument("未知草图 (Unknown sketch)");
    return *it;
}

// Positional region and path slots must still name the original elements.
static std::string sketchReferenceError(const FeatureHistory& history,const Sketch& before,
                                        const Sketch& after) {
    if (history.detached) return {};
    const auto& old=before.profiles;
    const auto& now=after.profiles;
    auto ambiguous=[&](int index) {
        if (index<0 || size_t(index)>=old.size() || size_t(index)>=now.size()) return true;
        const size_t selected=size_t(index);
        const auto& source=old[selected];
        const auto& target=now[selected];
        if (target.elementId) {
            if (target.elementId!=source.elementId || source.chain.size()!=target.chain.size() ||
                !refs::Snapshot::sameDirection(source,target)) return true;
            if (!target.chain.empty()) {
                auto first=std::ranges::find(source.chain,target.chain.front().elementId,&Segment::elementId);
                if (first==source.chain.end()) return true;
                const auto offset=size_t(first-source.chain.begin());
                if (offset && (!source.closed() || !target.closed())) return true;
                for (size_t i=0;i<target.chain.size();++i)
                    if (target.chain[i].elementId!=source.chain[(offset+i)%source.chain.size()].elementId)
                        return true;
            }
        } else if (std::ranges::count(now,0,&Profile::elementId)>1) return true;
        using sketch_tools::sameProfileGeometry;
        if (sameProfileGeometry(old[selected],now[selected])) return false;
        if (old.size()!=now.size()) return true;
        for (size_t i=0;i<old.size();++i) {
            if (i!=selected && (sameProfileGeometry(old[selected],now[i]) ||
                               sameProfileGeometry(old[i],now[selected]))) return true;
        }
        return false;
    };
    // Legacy regions are positions among filled cells, not contour IDs.
    // A construction toggle or nesting edit can reassign a valid position
    // even when the contours themselves have not been reordered.
    std::optional<regions::Result> oldRegions, newRegions;
    for (const auto& f:history.list) {
        if (f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) {
            if ((f.sketchId==before.id && ambiguous(f.profileA)) ||
                (f.sketchIdB==before.id && ambiguous(f.profileB))) {
                const char* kind = f.kind==FeatureKind::Loft ? "Loft" : "Sweep";
                const char* noun = f.kind==FeatureKind::Loft ? "section" : "section/path";
                return std::string(kind)+" #"+std::to_string(f.id)+": "+noun+
                    " reference is ambiguous; reselect the contour";
            }
        } else if (f.kind==FeatureKind::SketchForm && f.sketchId==before.id) {
            for (int index:f.cell)
                if (ambiguous(index))
                    return "Feature #"+std::to_string(f.id)+
                        ": sketch region reference is ambiguous; reselect the region";
            if (!f.regions.empty()) {
                if (!oldRegions) {
                    oldRegions=regions::analyze(before.profiles);
                    newRegions=regions::analyze(after.profiles);
                }
                for (int regionId:f.regions) {
                    if (regionId<0 || regionId>=int(oldRegions->regions.size()) ||
                        regionId>=int(newRegions->regions.size()))
                        return "Feature #"+std::to_string(f.id)+
                            ": sketch region reference is ambiguous; reselect the region";
                    const auto& region=oldRegions->regions[size_t(regionId)];
                    const auto& next=newRegions->regions[size_t(regionId)];
                    if (region.outer!=next.outer || region.holes!=next.holes || ambiguous(region.outer))
                        return "Feature #"+std::to_string(f.id)+
                            ": sketch region reference is ambiguous; reselect the region";
                    for (int hole:region.holes)
                        if (ambiguous(hole)) return "Feature #"+std::to_string(f.id)+
                            ": sketch region reference is ambiguous; reselect the region";
                }
            }
        }
    }
    return {};
}

int Document::putSketch(Sketch s,bool independent) {
    // Structural/geometry validation runs before commit. Residual constraint
    // consistency is intentionally not rejected here: action:"put" stages
    // geometry-only edits that may temporarily violate constraints so the UI can
    // display violated/overConstrained flags (tests/core/sketch_style.cpp). The
    // stricter residual check lives in constraints::check(), which the C ABI
    // reshape and pattern paths call explicitly.
    s.validate();
    auto next=drawings;
    const bool create=s.id==0;
    if (create) {
        if (serial==std::numeric_limits<int>::max()) throw std::overflow_error("Sketch ids exhausted");
        s.id=serial;
        next.push_back(s);
    } else {
        auto it=std::ranges::find(next,s.id,&Sketch::id);
        if (it==next.end()) throw std::invalid_argument("未知草图 (Unknown sketch)");
        if (auto reason=sketchReferenceError(features,*it,s); !reason.empty())
            throw std::invalid_argument(reason);
        *it=s;
    }
    commit(current,std::move(next));
    if (create) ++serial;
    const bool referenced=std::ranges::any_of(features.list,[&](const Feature& f){
        return featureUsesSketch(f,s.id);
    });
    if (referenced) {
        if (!features.detached) features.needsRebuild=true;
    } else if (!independent) markDetachedIfActive("Sketch edit");
    return s.id;
}

int Document::copySketch(int id,bool independent) {
    auto s=sketch(id);
    s.id=0;
    s.name+=L" (copy)";
    return putSketch(std::move(s),independent);
}

void Document::removeSketch(int id,bool independent) {
    auto next=drawings;
    if (!std::erase_if(next,[&](const Sketch& s){return s.id==id;}))
        throw std::invalid_argument("Unknown sketch");
    const bool referenced=std::ranges::any_of(features.list,[&](const Feature& f){
        return featureUsesSketch(f,id);
    });
    commit(current,std::move(next));
    if (!independent || referenced) markDetachedIfActive("Sketch removed");
}

int Document::formSketch(Sketch s,Solid solid,std::wstring name,int target) {
    // Stage both edits without publishing a temporary cutter or an extra undo step.
    auto staged=restore(current,nextId,drawings,serial,identity,rev,featureWatermark,elementWatermark);
    s.visible=false;
    staged.putSketch(std::move(s));
    if (target) staged.cutProfile(target,solid);
    else target=staged.add(std::move(name),std::move(solid));
    commit(std::move(staged.current),std::move(staged.drawings));
    nextId=staged.nextId;
    serial=staged.serial;
    markDetachedIfActive("Sketch form");
    return target;
}

int Document::mergeSketch(Sketch s,Solid tool,int target) {
    auto staged=restore(current,nextId,drawings,serial,identity,rev,featureWatermark,elementWatermark);
    s.visible=false;
    staged.putSketch(std::move(s));
    auto& body=*findBody(staged.current,target);
    if (!body.visible || body.solid.isMesh() || tool.isMesh())
        throw std::invalid_argument("Select a visible solid target");
    auto result=body.solid.combine(BooleanOp::Fuse,tool);
    const auto before=body.solid.metrics().volume_mm3;
    if (!(result.metrics().volume_mm3>before+1e-9))
        throw std::runtime_error("合并拉伸未增加材料或布尔失败 (Merge adds no material or fails)");
    body.solid=std::move(result);
    commit(std::move(staged.current),std::move(staged.drawings));
    nextId=staged.nextId;
    serial=staged.serial;
    markDetachedIfActive("Sketch merge");
    return target;
}

void Document::undo() {
    if (!canUndo()) return;
    if (rev==UINT64_MAX) throw std::overflow_error("Document revisions exhausted");
    auto bytes=estimate(current,drawings);
    historyMemory+=bytes;
    future.push_back({std::move(current),std::move(drawings),features,bytes});
    historyMemory-=past.back().bytes;
    current = std::move(past.back().bodies);
    drawings=std::move(past.back().sketches);
    features=std::move(past.back().features);
    past.pop_back();
    trimHistory();
    ++rev;
}
void Document::redo() {
    if (!canRedo()) return;
    if (rev==UINT64_MAX) throw std::overflow_error("Document revisions exhausted");
    auto bytes=estimate(current,drawings);
    historyMemory+=bytes;
    past.push_back({std::move(current),std::move(drawings),features,bytes});
    historyMemory-=future.back().bytes;
    current = std::move(future.back().bodies);
    drawings=std::move(future.back().sketches);
    features=std::move(future.back().features);
    future.pop_back();
    trimHistory();
    ++rev;
}

// ---- Parametric feature history (R18) ----

void Document::markDetachedIfActive(const char* reason) {
    if (features.list.empty() || features.detached) return;
    features.detached=true;
    features.detachReason=reason?reason:"Direct edit";
}

const Feature& Document::feature(int id) const {
    auto it=std::ranges::find(features.list,id,&Feature::id);
    if (it==features.list.end()) throw std::invalid_argument("Unknown feature");
    return *it;
}

std::vector<EdgeReference> Document::captureEdgeReferences(int bodyId,const std::vector<int>& elements) const {
    const auto& body=get(bodyId);
    if (body.solid.isMesh()) throw std::invalid_argument("Mesh has no exact edges");
    const int count=body.solid.edgeCount();
    std::vector<EdgeReference> refs;
    refs.reserve(elements.size());
    for (int index:elements) {
        if (index<1 || index>count) throw std::invalid_argument("Edge index out of range");
        const EdgeFingerprint fp=body.solid.edgeFingerprint(index);
        EdgeReference ref;
        ref.originalIndex=index;
        ref.midpoint=fp.midpoint;
        ref.length=fp.length;
        ref.start=fp.start;
        ref.end=fp.end;
        ref.straight=fp.straight;
        refs.push_back(ref);
    }
    return refs;
}

int Document::applySketchFeature(const SketchFeatureRequest& request) {
    if (features.detached)
        throw std::runtime_error("Feature history is detached: direct edits prevent parametric rebuild");
    if (!validSketchOperation(request.operation))
        throw std::invalid_argument("Unknown feature operation");
    if (request.form<0 || request.form>2)
        throw std::invalid_argument("Unknown form");
    const bool newBody=request.operation==FeatureOp::NewBody;
    const int target=newBody?0:request.targetBodyId;
    if (!newBody && target<=0)
        throw std::invalid_argument("Missing target body");
    Document staged=restore(current,nextId,drawings,serial,identity,rev,featureWatermark,elementWatermark);
    Sketch s=request.sketch;
    std::string supportError;
    if (s.support.bound() && !staged.bindSketchSupport(s,supportError))
        throw std::invalid_argument(supportError);
    const int sketchId=staged.putSketch(s);
    s=staged.sketch(sketchId); // use assigned element identities when constructing topology
    Solid tool=buildSketchTool(staged,s,request.operation,request.form,request.extent,request.reverse,request.regions,target,request.cell);
    int result=0;
    switch (request.operation) {
    case FeatureOp::NewBody:
        result=staged.formSketch(std::move(s),std::move(tool),request.name,0);
        break;
    case FeatureOp::Merge:
        result=staged.mergeSketch(std::move(s),std::move(tool),target);
        break;
    case FeatureOp::CutDepth:
    case FeatureOp::ThroughCut:
        result=staged.formSketch(std::move(s),std::move(tool),request.name,target);
        break;
    default:
        throw std::invalid_argument("Unknown feature operation");
    }
    for (auto& sketch:staged.drawings)
        if (sketch.id==sketchId) sketch.visible=request.keepSketchVisible;
    if (!staged.refreshSketchSupports(staged.current,staged.drawings,features.list,supportError))
        throw std::invalid_argument(supportError);
    FeatureHistory next=features;
    if (next.list.empty()) {
        next.baseBodies=current;
        next.baseSketches=drawings;
        next.baseNextId=nextId;
        next.baseNextSketchId=serial;
        if (next.nextFeatureId<1) next.nextFeatureId=1;
    }
    const int featureId=std::max(next.nextFeatureId,featureWatermark);
    if (featureId==INT_MAX) throw std::overflow_error("Feature IDs exhausted");
    Feature recorded;
    recorded.id=featureId;
    recorded.kind=FeatureKind::SketchForm;
    recorded.name=request.name;
    recorded.sketchId=sketchId;
    recorded.createdSketch=request.sketch.id==0;
    recorded.form=request.form;
    recorded.operation=request.operation;
    recorded.extent=request.extent;
    recorded.reverse=request.reverse;
    recorded.regions=request.regions;
    recorded.cell=request.cell;
    recorded.targetBodyId=target;
    recorded.resultBodyId=result;
    recorded.outputBodies={result};
    recorded.evolution=staged.get(result).solid.evolution_;
    next.list.push_back(std::move(recorded));
    next.nextFeatureId=featureId+1;
    next.detached=false;
    next.detachReason.clear();
    next.needsRebuild=false;
    auto nextBodies=std::move(staged.current);
    auto nextSketches=std::move(staged.drawings);
    const int newNextId=staged.nextId;
    const int newSerial=staged.serial;
    commit(std::move(nextBodies),std::move(nextSketches));
    nextId=newNextId;
    serial=newSerial;
    featureWatermark=next.nextFeatureId;
    features=std::move(next);
    return result;
}

int Document::applySweepFeature(int section,int contour,int path,int chain) {
    return applyProfilePair(FeatureKind::Sweep,section,contour,path,chain);
}

int Document::applyLoftFeature(int sketchA,int profileA,int sketchB,int profileB) {
    return applyProfilePair(FeatureKind::Loft,sketchA,profileA,sketchB,profileB);
}

int Document::applyProfilePair(FeatureKind kind,int sketchA,int profileA,int sketchB,int profileB) {
    if (features.detached)
        throw std::runtime_error("Feature history is detached: direct edits prevent parametric rebuild");
    Solid solid=buildProfilePair(kind,sketch(sketchA),profileA,sketch(sketchB),profileB);
    Document staged=restore(current,nextId,drawings,serial,identity,rev,featureWatermark,elementWatermark);
    const std::wstring name=(kind==FeatureKind::Sweep ? L"扫掠 " : L"放样 ")+std::to_wstring(staged.nextBodyId());
    const int result=staged.add(name,std::move(solid));
    FeatureHistory next=features;
    if (next.list.empty()) {
        next.baseBodies=current;
        next.baseSketches=drawings;
        next.baseNextId=nextId;
        next.baseNextSketchId=serial;
        if (next.nextFeatureId<1) next.nextFeatureId=1;
    }
    const int featureId=std::max(next.nextFeatureId,featureWatermark);
    if (featureId==INT_MAX) throw std::overflow_error("Feature IDs exhausted");
    Feature recorded;
    recorded.id=featureId;
    recorded.kind=kind;
    recorded.name=name;
    recorded.sketchId=sketchA;
    recorded.sketchIdB=sketchB;
    recorded.profileA=profileA;
    recorded.profileB=profileB;
    recorded.resultBodyId=result;
    recorded.outputBodies={result};
    recorded.evolution=staged.get(result).solid.evolution_;
    next.list.push_back(std::move(recorded));
    next.nextFeatureId=featureId+1;
    next.detached=false;
    next.detachReason.clear();
    next.needsRebuild=false;
    auto nextBodies=std::move(staged.current);
    auto nextSketches=std::move(staged.drawings);
    const int newNextId=staged.nextId;
    const int newSerial=staged.serial;
    commit(std::move(nextBodies),std::move(nextSketches));
    nextId=newNextId;
    serial=newSerial;
    featureWatermark=next.nextFeatureId;
    features=std::move(next);
    return result;
}

int Document::applyToolFeature(int target,const ToolParams& tool) {
    if (features.detached)
        throw std::runtime_error("Feature history is detached: direct edits prevent parametric rebuild");
    const auto& body=get(target);
    if (!body.visible || body.solid.isMesh()) throw std::invalid_argument("Select a visible solid");
    std::vector<EdgeReference> edgeRefs;
    if (tool.kind==ToolKind::Fillet || tool.kind==ToolKind::Chamfer || tool.kind==ToolKind::RotateEdge)
        edgeRefs=captureEdgeReferences(target,tool.elements);
    Document staged=restore(current,nextId,drawings,serial,identity,rev,featureWatermark,elementWatermark);
    const Solid beforeSolid=get(target).solid;
    const int result=staged.apply(target,tool);
    // Idempotent tools (e.g. axis-aligned Align) deliberately return without
    // committing to their staged document. Do not record a duplicate feature
    // or consume an undo step when no geometry changed.
    if (staged.revision() == rev)
        return result;
    transformBoundSupports(staged.current,staged.drawings,target,tool,beforeSolid);
    std::string supportError;
    if (!staged.refreshSketchSupports(staged.current,staged.drawings,features.list,supportError,
                                      tool.kind==ToolKind::Split?target:0))
        throw std::invalid_argument(supportError);
    FeatureHistory next=features;
    if (next.list.empty()) {
        next.baseBodies=current;
        next.baseSketches=drawings;
        next.baseNextId=nextId;
        next.baseNextSketchId=serial;
        if (next.nextFeatureId<1) next.nextFeatureId=1;
    }
    const int featureId=std::max(next.nextFeatureId,featureWatermark);
    if (featureId==INT_MAX) throw std::overflow_error("Feature IDs exhausted");
    Feature recorded;
    recorded.id=featureId;
    recorded.kind=FeatureKind::ToolApply;
    recorded.name=toolBaseName(tool.kind)+L" #"+std::to_wstring(featureId);
    recorded.tool=tool;
    if (tool.kind==ToolKind::OffsetFaces) {
        auto planes=beforeSolid.planarFaceFingerprints();
        recorded.tool.keep=std::ranges::any_of(tool.elements,[&](int id){
            return std::ranges::find(planes,id,&FaceFingerprint::index)==planes.end();
        });
    }
    if ((!edgeRefs.empty() || isFaceIndexTool(tool.kind)) && !tool.elements.empty() &&
        !features.list.empty() && tool.elements.size()<=1024) {
        try {
            recorded.selection=refs::Snapshot(*this).bindSelections(*this,
                edgeRefs.empty()?refs::Target::Plane:refs::Target::Edge,target,tool.elements);
        } catch (const std::invalid_argument&) {
            // An exact operation remains storable even across an evidence gap.
            recorded.selection.clear();
        }
    }
    recorded.edgeRefs=std::move(edgeRefs);
    recorded.targetBodyId=target;
    recorded.resultBodyId=result;
    if (result==target || tool.kind==ToolKind::Split)
        recorded.outputBodies.push_back(target);
    for (auto i=current.size();i<staged.current.size();++i)
        recorded.outputBodies.push_back(staged.current[i].id);
    recorded.evolution=staged.get(result).solid.evolution_;
    next.list.push_back(std::move(recorded));
    next.nextFeatureId=featureId+1;
    next.detached=false;
    next.detachReason.clear();
    next.needsRebuild=false;
    auto nextBodies=std::move(staged.current);
    auto nextSketches=std::move(staged.drawings);
    const int newNextId=staged.nextId;
    const int newSerial=staged.serial;
    commit(std::move(nextBodies),std::move(nextSketches));
    nextId=newNextId;
    serial=newSerial;
    featureWatermark=next.nextFeatureId;
    features=std::move(next);
    return result;
}

DependencyGraph Document::dependencyGraph() const {
    DependencyGraph graph;
    graph.scope=scope();
    graph.revision=rev;
    graph.hasFeatureHistory=!features.list.empty();
    graph.detached=features.detached;
    graph.needsRebuild=features.needsRebuild;
    graph.detachReason=features.detachReason;

    std::vector<int> baseSketchIds;
    for (const auto& sketch:features.baseSketches) baseSketchIds.push_back(sketch.id);
    for (const auto& sketch:drawings) {
        int producer=0;
        if (std::find(baseSketchIds.begin(),baseSketchIds.end(),sketch.id)==baseSketchIds.end()) {
            for (const auto& f:features.list) {
                if (f.kind==FeatureKind::SketchForm && f.createdSketch && f.sketchId==sketch.id) {
                    producer=f.id;
                    break;
                }
            }
        }
        graph.nodes.push_back({DependencyKind::Sketch,sketch.id,-1,producer,false,{}});
    }
    std::map<int,std::size_t> bodyNodes;
    for (const auto& body:current) {
        bodyNodes.emplace(body.id,graph.nodes.size());
        graph.nodes.push_back({DependencyKind::Body,body.id,-1,0,false,{}});
    }

    std::vector<DependencyEdge> edges;
    auto addEdge=[&](const Feature& f,DependencyKind to,int id,DependencyRelation relation) {
        if (id<=0) return;
        // All edges for the current feature are contiguous.
        for (auto edge=edges.rbegin();edge!=edges.rend() && edge->fromId==f.id;++edge) {
            if (edge->to==to && edge->toId==id && edge->relation==relation) return;
        }
        edges.push_back({DependencyKind::Feature,f.id,to,id,relation});
    };
    for (std::size_t i=0;i<features.list.size();++i) {
        const Feature& f=features.list[i];
        graph.nodes.push_back({DependencyKind::Feature,f.id,int(i),0,f.broken,f.error});
        // A target is an input, including a read-only supporting body or
        // alignment reference. Only ProducesBody propagates a changed result.
        const bool pair=f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep;
        for (int id : {f.kind==FeatureKind::ToolApply ? 0 : f.sketchId,pair ? f.sketchIdB : 0}) {
            if (id<=0) continue;
            addEdge(f,DependencyKind::Sketch,id,DependencyRelation::UsesSketch);
            const auto input=std::ranges::find(drawings,id,&Sketch::id);
            if (input!=drawings.end() && input->support.faceBound())
                addEdge(f,DependencyKind::Body,input->support.body,DependencyRelation::TargetsBody);
        }
        if (f.kind==FeatureKind::ToolApply && f.tool.kind==ToolKind::Align && !f.tool.elements.empty())
            addEdge(f,DependencyKind::Body,f.tool.elements.front(),DependencyRelation::TargetsBody);
        addEdge(f,DependencyKind::Body,f.targetBodyId,DependencyRelation::TargetsBody);
        auto output=[&](int body) {
            if (body!=f.targetBodyId && body>=features.baseNextId) {
                if (auto node=bodyNodes.find(body);node!=bodyNodes.end()) {
                    auto& producer=graph.nodes[node->second].producedByFeature;
                    if (!producer) producer=f.id;
                }
            }
            addEdge(f,DependencyKind::Body,body,DependencyRelation::ProducesBody);
        };
        if (f.outputBodies.empty()) output(f.resultBodyId);
        else for (int id:f.outputBodies) output(id);
    }
    std::map<int,int> writers;
    for (const auto& edge:edges) {
        if (edge.relation==DependencyRelation::TargetsBody)
            graph.inputs.push_back({edge.toId,writers[edge.toId],edge.fromId});
        if (edge.relation==DependencyRelation::ProducesBody) writers[edge.toId]=edge.fromId;
    }
    graph.edges=std::move(edges);
    return graph;
}

bool Document::bindSketchSupport(Sketch& sketch,std::string& error) const {
    error.clear();
    const auto& support=sketch.support;
    if (!support.bound()) {
        if (support.datum!=-1 || support.body!=0 || support.face!=0) {
            error="invalid sketch support";
            return false;
        }
        return true;
    }
    if (support.datumBound()) {
        if (support.datum>2 || support.body!=0 || support.face!=0) {
            error="invalid datum support";
            return false;
        }
        const Plane base=Plane::base(support.datum);
        const bool same=std::abs(sketch.plane.origin.x-base.origin.x)<=1e-6 &&
            std::abs(sketch.plane.origin.y-base.origin.y)<=1e-6 &&
            std::abs(sketch.plane.origin.z-base.origin.z)<=1e-6 &&
            dot(sketch.plane.normal,base.normal)>=1.0-1e-6 &&
            dot(sketch.plane.right,base.right)>=1.0-1e-6;
        if (!same) {
            error="datum support plane mismatch";
            return false;
        }
        sketch.plane=base;
        sketch.support.origin={};
        sketch.support.normal={};
        sketch.support.anchor={};
        return true;
    }
    if (support.datum!=-1 || support.body<=0 || support.face<=0) {
        error="invalid face support";
        return false;
    }
    auto body=std::ranges::find(current,support.body,&Body::id);
    if (body==current.end()) {
        error="support body #"+std::to_string(support.body)+" is missing";
        return false;
    }
    if (body->solid.isMesh()) {
        error="support body #"+std::to_string(support.body)+" is not an exact solid";
        return false;
    }
    const auto faces=body->solid.planarFaceFingerprints();
    auto face=std::ranges::find(faces,support.face,&FaceFingerprint::index);
    if (face==faces.end()) {
        error="support face #"+std::to_string(support.face)+" is not a planar face of body #"+
              std::to_string(support.body);
        return false;
    }
    const Plane p{face->planeOrigin,face->normal,face->right};
    if (dot(sketch.plane.normal,p.normal)<1.0-1e-5 ||
        distanceBetween(sketch.plane.origin,p.origin)>1e-3 ||
        dot(sketch.plane.right,p.right)<1.0-1e-4) {
        error="sketch plane does not match support face #"+std::to_string(support.face)+
              " of body #"+std::to_string(support.body);
        return false;
    }
    sketch.plane=p;
    sketch.support.origin=face->planeOrigin;
    sketch.support.normal=face->normal;
    sketch.support.anchor=face->anchor;
    return true;
}

bool Document::resolveSketchSupport(const Bodies& bodies,Sketch& sketch,std::string& error) const {
    error.clear();
    const auto& support=sketch.support;
    if (!support.bound()) {
        if (support.datum!=-1 || support.body!=0 || support.face!=0) {
            error="invalid sketch support";
            return false;
        }
        return true;
    }
    if (support.datumBound()) {
        if (support.datum>2 || support.body!=0 || support.face!=0) {
            error="invalid datum support";
            return false;
        }
        sketch.plane=Plane::base(support.datum);
        return true;
    }
    if (support.datum!=-1 || support.body<=0 || support.face<=0) {
        error="invalid face support";
        return false;
    }
    auto body=std::ranges::find(bodies,support.body,&Body::id);
    if (body==bodies.end()) {
        error="support body #"+std::to_string(support.body)+" is missing";
        return false;
    }
    FaceFingerprint face;
    std::string detail;
    if (!matchSupportFace(*body,support,face,detail)) {
        error="body #"+std::to_string(support.body)+": "+detail;
        return false;
    }
    sketch.plane=Plane{face.planeOrigin,face.normal,face.right};
    sketch.support.face=face.index;
    sketch.support.origin=face.planeOrigin;
    sketch.support.normal=face.normal;
    sketch.support.anchor=face.anchor;
    return true;
}

bool Document::resolveSketchSupport(Sketch& sketch,std::string& error) const {
    return resolveSketchSupport(current,sketch,error);
}

bool Document::refreshSketchSupports(const Bodies& bodies,Sketches& sketches,const std::vector<Feature>& history,
                                     std::string& error,int pendingSplit) const {
    error.clear();
    for (auto& sketch:sketches) {
        if (!sketch.support.bound()) continue;
        if (!sketch.support.datumBound() &&
            std::ranges::none_of(bodies,[&](const Body& b){ return b.id==sketch.support.body; })) {
            error="sketch #"+std::to_string(sketch.id)+": support body #"+
                  std::to_string(sketch.support.body)+" is missing";
            return false;
        }
        // A consumed sketch belongs to the input of its feature. After a
        // split neither half alone represents that original supporting face.
        // Replay resolves it against the prefix, never against a chosen half.
        if (sketch.support.faceBound()) {
            bool consumed=false, historical=false;
            for (const auto& step:history) {
                if (featureUsesSketch(step,sketch.id)) {
                    consumed=true;
                    historical=false;
                }
                if (consumed && step.kind==FeatureKind::ToolApply && step.tool.kind==ToolKind::Split &&
                    step.targetBodyId==sketch.support.body) historical=true;
            }
            if (historical || (consumed && pendingSplit==sketch.support.body)) continue;
        }
        std::string detail;
        if (!resolveSketchSupport(bodies,sketch,detail)) {
            error="sketch #"+std::to_string(sketch.id)+" '"+toUtf8(sketch.name)+"': "+detail;
            return false;
        }
    }
    return true;
}

bool Document::updateFeature(int id,const Feature& updated,std::string& error) {
    return updateRecipe(id,updated,error,nullptr);
}

bool Document::updateRecipe(int id,const Feature& updated,std::string& error,refs::Replay* control) {
    error.clear();
    auto it=std::ranges::find(features.list,id,&Feature::id);
    if (it==features.list.end()) {
        error="Unknown feature #"+std::to_string(id)+"（未知特征）";
        return false;
    }
    if (features.detached) {
        error="Feature history is detached: direct edits prevent parametric rebuild（特征历史已分离，直接编辑后不能参数化重建）";
        return false;
    }
    if (updated.id!=id) {
        error="Feature id mismatch: expected #"+std::to_string(id)+", got #"+std::to_string(updated.id)+
              "（特征 ID 不匹配）";
        return false;
    }
    if (updated.resultBodyId!=it->resultBodyId) {
        error="Result body id mismatch";
        return false;
    }
    if (updated.kind!=it->kind || (it->kind==FeatureKind::ToolApply && updated.tool.kind!=it->tool.kind)) {
        error="Feature kind cannot change for feature #"+std::to_string(id)+"（特征类型不能修改）";
        return false;
    }
    if (updated.sketchId!=it->sketchId || updated.sketchIdB!=it->sketchIdB ||
        updated.targetBodyId!=it->targetBodyId || updated.outputBodies!=it->outputBodies ||
        updated.createdSketch!=it->createdSketch) {
        error="Feature identity cannot be changed by a parameter edit";
        return false;
    }
    if (updated.kind==FeatureKind::ToolApply &&
        (updated.tool.kind==ToolKind::Fillet || updated.tool.kind==ToolKind::Chamfer ||
         updated.tool.kind==ToolKind::RotateEdge) &&
        (updated.edgeRefs.empty() || updated.edgeRefs.size()!=updated.tool.elements.size())) {
        error="Missing edge input evidence";
        return false;
    }
    std::vector<Feature> recipe=features.list;
    for (auto& f:recipe) {
        if (f.id==id) {
            f=updated;
            f.selection=it->selection;
            if (f.kind==FeatureKind::ToolApply && (f.tool.kind==ToolKind::Linear ||
                f.tool.kind==ToolKind::Circular) && f.tool.count!=it->tool.count &&
                f.tool.count>=2 && f.tool.count<=100) {
                int allocate=nextId;
                auto slots=size_t(f.tool.count-1);
                while (f.outputBodies.size()<slots) {
                    if (allocate==INT_MAX) { error="Body identity exhausted"; return false; }
                    f.outputBodies.push_back(allocate++);
                }
                f.outputBodies.resize(slots);
                f.resultBodyId=f.outputBodies.back();
            }
            if ((f.tool.elements!=it->tool.elements || (it->broken && !f.edgeRefs.empty())) && f.kind==FeatureKind::ToolApply) {
                f.selection.clear();
                if ((!f.edgeRefs.empty() || isFaceIndexTool(f.tool.kind)) && !f.tool.elements.empty()) {
                    auto prefix=*this;
                    std::vector<Feature> before(features.list.begin(),it);
                    if (!prefix.rebuildFeatureRecipe(std::move(before),false,error)) return false;
                    if (!f.edgeRefs.empty()) {
                        // An explicit pick on the final body has a different
                        // local index from the corresponding prefix edge.
                        f.tool.elements.clear();
                        for (const auto& ref:f.edgeRefs) {
                            auto matches=prefix.matchingEdges(f.targetBodyId,ref);
                            if (matches.size()!=1) {
                                error="Edge reference lost: missing or ambiguous input";
                                return false;
                            }
                            f.tool.elements.push_back(matches.front());
                        }
                    }
                    f.selection=refs::Snapshot(prefix).bindSelections(prefix,
                        f.edgeRefs.empty()?refs::Target::Plane:refs::Target::Edge,f.targetBodyId,f.tool.elements);
                }
            }
            f.createdSketch=it->createdSketch;
            f.broken=false;
            f.error.clear();
            // The cap moves with the signed extent. Keep its finishing edges
            // on that plane before the usual fingerprint matching on replay.
            if (f.kind==FeatureKind::SketchForm && f.form==0 &&
                (f.operation==FeatureOp::NewBody || f.operation==FeatureOp::Merge) &&
                f.extent!=it->extent && f.sketchId==it->sketchId && !it->broken) {
                const auto& plane=sketch(f.sketchId).plane;
                const Point n=plane.normal;
                const double delta=f.extent-it->extent;
                auto onCap=[&](Point p) {
                    return std::abs(dot(subtract(p,plane.origin),n)-it->extent)<1e-6;
                };
                for (auto next=recipe.begin()+(it-features.list.begin())+1;next!=recipe.end();++next) {
                    if (next->targetBodyId!=f.resultBodyId) continue;
                    if (next->kind==FeatureKind::SketchForm &&
                        (next->operation==FeatureOp::ThroughCut || next->operation==FeatureOp::CutDepth)) continue;
                    if (next->kind!=FeatureKind::ToolApply ||
                        (next->tool.kind!=ToolKind::Fillet && next->tool.kind!=ToolKind::Chamfer)) break;
                    for (auto& ref:next->edgeRefs) {
                        if (!onCap(ref.start) || !onCap(ref.end) || !onCap(ref.midpoint)) continue;
                        for (Point* p:{&ref.start,&ref.end,&ref.midpoint}) {
                            p->x+=delta*n.x; p->y+=delta*n.y; p->z+=delta*n.z;
                        }
                    }
                }
            }
            break;
        }
    }
    if (control) {
        auto start=std::chrono::steady_clock::now();
        control->affected=dependencyGraph().affectedFeatures(DependencyKind::Feature,id);
        control->graphMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    }
    return rebuildFeatureRecipe(std::move(recipe),!control,error,nullptr,false,control,id);
}

// Diagnostic archives may intentionally carry a failed recipe alongside
// the last valid solid. Do not publish that solid as the current design.
void Document::requireDeliverableHistory() const {
    if (previewOnly) throw std::runtime_error("Unconfirmed repair preview");
    const auto& history=featureHistory();
    if (history.needsRebuild)
        throw std::runtime_error("工程存在待重建的特征历史，请先重建特征后再保存或导出");
    for (const auto& feature:history.list) {
        if (feature.broken)
            throw std::runtime_error("Broken feature #"+std::to_string(feature.id)+
                                     ": repair and rebuild before saving or exporting");
    }
}

bool Document::rebuildFeatureHistory(std::string& error) {
    error.clear();
    if (features.list.empty()) return true;
    if (features.detached) {
        error="Feature history is detached: direct edits prevent parametric rebuild";
        return false;
    }
    return rebuildFeatureRecipe(features.list,true,error);
}

bool Document::updateFeatureSketch(const Sketch& replacement,std::string& error) {
    replacement.validate();
    if (!std::ranges::any_of(features.list,[&](const Feature& f){
        return featureUsesSketch(f,replacement.id);
    })) throw std::invalid_argument("Sketch has no feature");
    error=sketchReferenceError(features,sketch(replacement.id),replacement);
    if (!error.empty()) return false;
    // Allocate in a private candidate before OCCT sees the profile. Commit
    // repeats this deterministic allocation from the unchanged high water mark.
    Sketches candidate{replacement};
    assignElements(candidate,drawings,elementWatermark,false);
    return rebuildFeatureRecipe(features.list,false,error,&candidate.front());
}

bool Document::replaceSketch(const Sketch& replacement,bool rebuildIfReferenced,std::string& error) {
    error.clear();
    replacement.validate();
    const bool referenced=std::ranges::any_of(features.list,[&](const Feature& f) {
        return featureUsesSketch(f,replacement.id);
    });
    if (referenced && !features.detached) {
        error=sketchReferenceError(features,sketch(replacement.id),replacement);
        if (!error.empty()) return false;
        for (const auto& f:features.list) {
            if ((f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) &&
                (f.sketchId==replacement.id || f.sketchIdB==replacement.id)) {
                if (f.kind==FeatureKind::Sweep) {
                    const auto& original=sketch(replacement.id).profiles;
                    const auto& updated=replacement.profiles;
                    const int index=f.sketchId==replacement.id ? f.profileA : f.profileB;
                    if (original.size()!=updated.size() || index<0 || index>=int(updated.size()))
                        throw std::invalid_argument("扫掠引用的轮廓数量变化，请重新选择截面或路径");
                    const auto& old=original[index];
                    for (int i=0;i<int(updated.size());++i) {
                        if (i==index) continue;
                        const auto& other=updated[i];
                        if (other.start.u==old.start.u && other.start.v==old.start.v &&
                            other.radius==old.radius && other.chain.size()==old.chain.size() &&
                            (old.chain.empty() || (other.chain.back().end.u==old.chain.back().end.u &&
                                                   other.chain.back().end.v==old.chain.back().end.v)))
                            throw std::invalid_argument("扫掠引用的轮廓顺序不明确");
                    }
                }
                rebuildIfReferenced=true;
                continue;
            }
            if (f.sketchId!=replacement.id || f.cell.empty()) continue;
            rebuildIfReferenced=true;
            const auto& old=sketch(replacement.id).profiles;
            const auto& now=replacement.profiles;
            // Index references must not silently follow a shifted or swapped contour.
            if (old.size()!=now.size()) throw std::invalid_argument("成型草图轮廓数量已改变，请重新选择区域");
            for (int i:f.cell) {
                const auto& a=old.at(i);
                const auto& b=now.at(i);
                if ((a.radius>0)!=(b.radius>0) || a.chain.size()!=b.chain.size())
                    throw std::invalid_argument("成型轮廓类型已改变，请重新选择区域");
                for (int j=0;j<int(now.size());++j) {
                    if (i==j || now[j].radius!=a.radius || now[j].chain.size()!=a.chain.size()) continue;
                    if (now[j].start.u==a.start.u && now[j].start.v==a.start.v)
                        throw std::invalid_argument("成型轮廓顺序不明确，请重新选择区域");
                }
            }
        }
    }
    if (!rebuildIfReferenced || !referenced || replacement.id==0 || features.detached) {
        putSketch(replacement,true);
        return true;
    }
    // Stage the whole sketch replacement + feature rebuild without touching
    // this document's history, then commit the final body/sketch/history once.
    // This preserves the full history budget and makes success exactly one
    // undo step even when the past stack is already at capacity.
    Document staged=*this;
    // Keep the old geometry for the reference pass. Replay reads the
    // replacement explicitly, but preserves metadata from the live sketch.
    auto live=std::ranges::find(staged.drawings,replacement.id,&Sketch::id);
    if (live==staged.drawings.end()) throw std::invalid_argument("Unknown sketch");
    live->name=replacement.name;
    live->visible=replacement.visible;
    if (!staged.updateFeatureSketch(replacement,error)) {
        return false;
    }
    auto nextBodies=std::move(staged.current);
    auto nextSketches=std::move(staged.drawings);
    auto nextFeatures=std::move(staged.features);
    const int newNextId=staged.nextId;
    const int newSerial=staged.serial;
    commit(std::move(nextBodies),std::move(nextSketches));
    nextId=newNextId;
    serial=newSerial;
    features=std::move(nextFeatures);
    return true;
}

bool Document::rebuildFeatureRecipe(std::vector<Feature> recipe,bool storeBroken,std::string& error,
                                    const Sketch* replacement,bool strictInputs,refs::Replay* control,int editedId) {
    const auto baseline=scope();
    const auto generation=diagnosticGeneration;
    const auto saved=savedId;
    size_t retained=0;
    if (control) for (const auto& step:recipe)
        retained+=sizeof(Feature)+step.selection.size()*sizeof(refs::Binding)+
            step.edgeRefs.size()*sizeof(EdgeReference)+Solid::traceBytes(step.evolution);
    auto permitted=[&](const Document& candidate) {
        if (control) {
            if (control->cancelled && control->cancelled()) { error="Replay cancelled"; return false; }
            auto bytes=retained+candidate.historyBytes()+2*candidate.estimate(candidate.current,candidate.drawings);
            control->peakBytes=std::max(bytes,control->peakBytes);
            if (bytes>control->byteLimit) { error="Replay memory budget exhausted"; return false; }
        }
        if (scope()!=baseline || generation!=diagnosticGeneration || saved!=savedId) {
            error="Stale replay baseline";
            return false;
        }
        return true;
    };
    if (!permitted(*this)) return false;
    // Normal parameter edits and explicit rebuilds must not bypass the
    // downstream evidence checks when recovering a diagnostic archive.
    const bool recovering=std::ranges::any_of(features.list,&Feature::broken);
    strictInputs = strictInputs || recovering;
    error.clear();
    if (features.detached) {
        error="Feature history is detached: direct edits prevent parametric rebuild（特征历史已分离）";
        return false;
    }
    for (auto& f:recipe) {
        f.broken=false;
        f.error.clear();
    }
    auto fail=[&](std::size_t index,const std::string& detail) {
        if (scope()!=baseline || generation!=diagnosticGeneration || saved!=savedId) {
            error="Stale replay baseline";
            return false;
        }
        if (control) control->failed=recipe[index].id;
        Feature& failed=recipe[index];
        failed.broken=true;
        std::ostringstream message;
        message<<"Feature #"<<failed.id<<" '"<<toUtf8(failed.name)<<"': "<<detail;
        failed.error=message.str();
        error=failed.error;
        if (storeBroken) {
            if (diagnosticGeneration==UINT64_MAX) throw std::overflow_error("Diagnostic generation exhausted");
            ++diagnosticGeneration;
            // Failed retries report their own error but cannot turn a trial
            // prefix into evidence for the next attempt.
            if (!recovering) {
                // Publish only the failing diagnostic. Never install speculative
                // array identities or evolution from successful prefix steps.
                if (failed.id==editedId && features.list[index].outputBodies==failed.outputBodies &&
                    features.list[index].tool.elements==failed.tool.elements) {
                    failed.evolution=features.list[index].evolution;
                    features.list[index]=std::move(failed);
                } else {
                    features.list[index].broken=true;
                    features.list[index].error=error;
                }
            }
        }
        return false;
    };
    // Executes one recorded feature on an isolated scratch/replay document.
    // Unqualified drawings below intentionally read this->drawings (live sketches),
    // matching the historical replay contract for both scratch and reference passes.
    struct FaceReferenceSnapshot {
        Solid source;
        std::vector<int> elements;
        std::vector<FaceFingerprint> planar;
        std::optional<RectangularCapResize> capResize;
    };
    auto runFeature=[&](Document& targetDoc,Feature& f,const Sketch* repl,
                        const FaceReferenceSnapshot* faceRef,bool semantic=false) {
        // An abandoned branch can leave gaps between allocated outputs.
        for (int id:f.outputBodies) {
            if (id==f.targetBodyId) continue;
            if (std::ranges::find(targetDoc.current,id,&Body::id)!=targetDoc.current.end())
                throw std::runtime_error("Reused body identity");
            targetDoc.nextId=id;
            break;
        }
        if (f.kind==FeatureKind::SketchForm) {
            if (!validSketchOperation(f.operation))
                throw std::invalid_argument("未知成型特征操作 (Unknown feature operation)");
            if (f.form<0 || f.form>2)
                throw std::invalid_argument("未知成型方式 (Unknown form)");
            if (f.sketchId<=0)
                throw std::runtime_error("草图引用缺失 Missing sketch #"+std::to_string(f.sketchId));
            const Sketch* live=nullptr;
            for (const auto& s:drawings) {
                if (s.id==f.sketchId) { live=&s; break; }
            }
            if (!live)
                throw std::runtime_error("草图引用缺失 Missing sketch #"+std::to_string(f.sketchId));
            Sketch s=repl && repl->id==f.sketchId ? *repl : *live;
            const bool exists=hasSketch(targetDoc,f.sketchId);
            if (exists) {
                s.id=f.sketchId;
            } else {
                s.id=0;
                if (targetDoc.nextSketchId()!=f.sketchId) {
                    std::ostringstream message;
                    message<<"Sketch id mismatch: expected #"<<f.sketchId
                           <<" but the next free sketch id is #"<<targetDoc.nextSketchId()
                           <<"（草图编号不匹配）";
                    throw std::runtime_error(message.str());
                }
            }
            const int target=f.operation==FeatureOp::NewBody?0:f.targetBodyId;
            if (f.operation!=FeatureOp::NewBody && target<=0)
                throw std::runtime_error("目标实体缺失 Missing target body #"+std::to_string(target));
            if (s.support.bound()) {
                std::string supportError;
                if (!targetDoc.resolveSketchSupport(targetDoc.current,s,supportError))
                    throw std::runtime_error(supportError);
            }
            Solid tool=buildSketchTool(targetDoc,s,f.operation,f.form,f.extent,f.reverse,f.regions,target,f.cell);
            int result=0;
            if (f.operation==FeatureOp::NewBody)
                result=targetDoc.formSketch(std::move(s),std::move(tool),f.name,0);
            else if (f.operation==FeatureOp::Merge)
                result=targetDoc.mergeSketch(std::move(s),std::move(tool),target);
            else
                result=targetDoc.formSketch(std::move(s),std::move(tool),f.name,target);
            if (!exists && !hasSketch(targetDoc,f.sketchId))
                throw std::runtime_error("Sketch id mismatch: sketch #"+std::to_string(f.sketchId)+" was not created（草图未创建）");
            if (result!=f.resultBodyId) {
                std::ostringstream message;
                message<<"Result body id mismatch: expected #"<<f.resultBodyId
                       <<" but replay produced #"<<result<<"（结果实体编号不匹配）";
                throw std::runtime_error(message.str());
            }
        } else if (f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) {
            if (f.sketchId<=0 || f.sketchIdB<=0)
                throw std::runtime_error("放样截面或扫掠路径草图缺失 (Missing section or path sketch)");
            auto section=[&](int id)->Sketch {
                if (repl && repl->id==id) return *repl;
                for (const auto& candidate:drawings)
                    if (candidate.id==id) return candidate;
                throw std::runtime_error("草图引用缺失 Missing sketch #"+std::to_string(id));
            };
            Sketch a=section(f.sketchId), b=section(f.sketchIdB);
            std::string supportError;
            if (a.support.bound() && !targetDoc.resolveSketchSupport(targetDoc.current,a,supportError))
                throw std::runtime_error(supportError);
            if (b.support.bound() && !targetDoc.resolveSketchSupport(targetDoc.current,b,supportError))
                throw std::runtime_error(supportError);
            // Store the resolved live sections so a rebuild never leaves
            // the historical base copy in the document after section edits.
            targetDoc.putSketch(a,true);
            if (f.sketchIdB!=f.sketchId) targetDoc.putSketch(b,true);
            Solid solid=buildProfilePair(f.kind,a,f.profileA,b,f.profileB);
            const int result=targetDoc.add(f.name,std::move(solid));
            if (result!=f.resultBodyId) {
                std::ostringstream message;
                message<<"Result body id mismatch: expected #"<<f.resultBodyId
                       <<" but replay produced #"<<result<<"（结果实体编号不匹配）";
                throw std::runtime_error(message.str());
            }
        } else if (f.kind==FeatureKind::ToolApply) {
            const int target=f.targetBodyId;
            const bool exists=std::ranges::any_of(targetDoc.bodies(),[target](const Body& b){ return b.id==target; });
            if (!exists)
                throw std::runtime_error("目标实体缺失 Missing target body #"+std::to_string(target));
            const Body& targetBody=targetDoc.get(target);
            if (!targetBody.visible)
                throw std::runtime_error("目标实体已隐藏 Target body #"+std::to_string(target)+" is hidden");
            if (targetBody.solid.isMesh())
                throw std::runtime_error("目标实体为网格 Target body #"+std::to_string(target)+" is a mesh");
            ToolParams tool=f.tool;
            const bool remap=tool.kind==ToolKind::Fillet || tool.kind==ToolKind::Chamfer || tool.kind==ToolKind::RotateEdge;
            if (remap && (f.edgeRefs.empty() || f.edgeRefs.size()!=tool.elements.size()))
                throw std::runtime_error("Missing edge input evidence");
            if (semantic) {
                if (remap) {
                    if (f.edgeRefs.size()!=tool.elements.size()) throw std::runtime_error("Edge input count mismatch");
                    for (size_t i=0;i<tool.elements.size();++i) {
                        double score=0;
                        if (matchEdgeReference(f.edgeRefs[i],targetBody.solid.edgeFingerprint(tool.elements[i]),score))
                            continue;
                        // A verified dimensional edit can change a rim radius
                        // or move a wall. Only refresh the metric witness when
                        // that actual source participates in this replacement.
                        const auto& incident=f.selection.at(i).origin.incident;
                        if (!repl || !std::ranges::any_of(incident,[&](const auto& source){
                                return source.sketch==repl->id;
                            }))
                            throw std::runtime_error("Edge reference lost: edgeRef["+std::to_string(i)+"] evidence mismatch");
                        f.edgeRefs[i]=targetDoc.captureEdgeReferences(target,{tool.elements[i]}).front();
                    }
                }
                if (tool.kind==ToolKind::PushPull)
                    tool.vector=targetBody.solid.facePlane(tool.elements.at(0)).normal;
            } else if (strictInputs && (tool.kind==ToolKind::Fillet || tool.kind==ToolKind::Chamfer ||
                                 tool.kind==ToolKind::RotateEdge)) {
                if (f.edgeRefs.empty() || f.edgeRefs.size()!=tool.elements.size())
                    throw std::runtime_error("Edge provenance unavailable");
                tool.elements.clear();
                for (const auto& ref:f.edgeRefs) {
                    auto matches=targetDoc.matchingEdges(target,ref);
                    if (matches.size()!=1 || std::ranges::find(tool.elements,matches.front())!=tool.elements.end())
                        throw std::runtime_error("Edge reference: missing, ambiguous or repeated edge input");
                    tool.elements.push_back(matches.front());
                }
            } else if (remap) tool.elements=mapEdgeReferences(targetBody.solid,f.edgeRefs);
            // Face-index tools (Shell/PushPull/OffsetFaces) carry no persisted face fingerprint
            // field. When this feature's element selection was not explicitly edited by the
            // caller, remap planar references from the reference pre-feature body using
            // planarFaceFingerprints and fail explicitly when no unique match exists.
            const bool faceTool=isFaceIndexTool(tool.kind);
            if (!semantic && faceTool && faceRef && tool.elements==faceRef->elements && !tool.elements.empty()) {
                const auto curPlanar=targetBody.solid.planarFaceFingerprints();
                for (std::size_t pos=0;pos<tool.elements.size();++pos) {
                    const int originalId=tool.elements[pos];
                    const FaceFingerprint* expected=nullptr;
                    for (const auto& rf:faceRef->planar)
                        if (rf.index==originalId) { expected=&rf; break; }
                    if (!expected) {
                        const int resolved=targetBody.solid.matchCurvedFace(faceRef->source,originalId);
                        if (!resolved || features.needsRebuild)
                            throw std::runtime_error("曲面引用已失效，请重新指定 (Curved face reference lost)");
                        tool.elements[pos]=resolved;
                        continue;
                    }
                    FaceFingerprint reference=*expected, resolved{};
                    if (faceRef->capResize) {
                        const auto& resize=*faceRef->capResize;
                        if (curPlanar.size()!=6 || std::ranges::count_if(curPlanar,[&](const auto& face){
                                return dot(face.normal,reference.normal)>1.0-1e-5;
                            })!=1)
                            throw std::runtime_error("Face reference ambiguous after extrusion resize");
                        reference.anchor.x+=resize.shift.x;
                        reference.anchor.y+=resize.shift.y;
                        reference.anchor.z+=resize.shift.z;
                    }
                    if (!matchFaceFingerprint(reference,curPlanar,resolved) ||
                        (faceRef->capResize && distanceBetween(reference.planeOrigin,resolved.planeOrigin)>kSupportPlaneTolerance))
                        throw std::runtime_error("面引用已失效或存在歧义，请重新指定 (Face reference ambiguous or lost after upstream topology change)");
                    tool.elements[pos]=resolved.index;
                    if (tool.kind==ToolKind::PushPull) tool.vector=resolved.normal;
                }
            }
            const Solid beforeSolid=targetBody.solid;
            const auto beforeCount=targetDoc.current.size();
            int result=targetDoc.apply(target,tool);
            if (tool.kind==ToolKind::Linear || tool.kind==ToolKind::Circular) {
                if (f.outputBodies.size()!=targetDoc.current.size()-beforeCount)
                    throw std::runtime_error("Array output count mismatch");
                for (size_t i=0;i<f.outputBodies.size();++i)
                    targetDoc.current[beforeCount+i].id=f.outputBodies[i];
                result=f.outputBodies.back();
            }
            transformBoundSupports(targetDoc.current,targetDoc.drawings,target,tool,beforeSolid);
            if (result!=f.resultBodyId) {
                std::ostringstream message;
                message<<"Result body id mismatch: expected #"<<f.resultBodyId
                       <<" but replay produced #"<<result<<"（结果实体编号不匹配）";
                throw std::runtime_error(message.str());
            }
            if (faceTool || semantic) f.tool.elements=tool.elements;
        } else {
            throw std::invalid_argument("未知特征类型 (Unknown feature kind)");
        }
        std::ranges::sort(targetDoc.current,{},&Body::id);
        if (!targetDoc.current.empty()) {
            const int last=targetDoc.current.back().id;
            if (last==INT_MAX) throw std::overflow_error("Body identity exhausted");
            targetDoc.nextId=last+1;
        }
        f.evolution=targetDoc.get(f.resultBodyId).solid.evolution_;
        f.broken=false;
        f.error.clear();
    };

    Document scratch;
    try {
        scratch=restore(features.baseBodies,features.baseNextId,features.baseSketches,
                        features.baseNextSketchId,identity,0,featureWatermark,elementWatermark);
    } catch (const Standard_Failure& e) {
        const std::string detail=occtFailureText(e);
        error="几何内核基准快照异常 (Invalid feature base snapshot kernel error)"+(detail.empty()?std::string():": "+detail);
        return false;
    } catch (const std::exception& e) {
        error=std::string("Invalid feature base snapshot: ")+(e.what()?e.what():"")+"（特征基准快照无效）";
        return false;
    } catch (...) {
        error="Invalid feature base snapshot: unknown exception（特征基准快照无效）";
        return false;
    }
    // Feature inputs are the live sketches. A base sketch may already have
    // acquired new profiles. Seeding it from the old recipe would allocate
    // those identities again during the second replay.
    auto seedSketches=[&](Document& target) {
        target.drawings=drawings;
        target.serial=std::max(target.serial,serial);
    };
    seedSketches(scratch);
    scratch.setHistoryBudget(1,1);

    // Reference pass over the committed recipe (features.list) to capture the
    // pre-feature shapes for unchanged face selections. A failed replay
    // cannot invalidate the snapshots captured for earlier features.
    std::map<std::size_t,FaceReferenceSnapshot> faceRefByStep;
    // The last snapshot consumes its input shape. Neither that operation
    // nor the suffix can contribute to any earlier pre-feature snapshot.
    std::size_t limit=std::min(recipe.size(),features.list.size());
    while (limit>0) {
        const auto& step=recipe[limit-1];
        // Bound selections resolve against the new prefix. They consume no
        // old-face snapshot except during strict recovery, which must also
        // prove the original face existed before accepting a repair.
        if (step.kind==FeatureKind::ToolApply && isFaceIndexTool(step.tool.kind) &&
            (strictInputs || step.selection.empty())) break;
        --limit;
    }
    if (limit>0) {
        try {
            Document ref=restore(features.baseBodies,features.baseNextId,features.baseSketches,
                                 features.baseNextSketchId,identity,0,featureWatermark,elementWatermark);
            seedSketches(ref);
            ref.setHistoryBudget(1,1);
            // Only propagate through uninterrupted cap pushes on the same
            // extrusion. Operations on other bodies do not break this chain.
            std::map<int,RectangularCapResize> resizedBodies;
            for (std::size_t i=0;i<limit;++i) {
                if (!permitted(ref)) return false;
                Feature rf=features.list[i];
                if (rf.id!=recipe[i].id) break;
                if (replacement && !features.needsRebuild && rf.kind==FeatureKind::SketchForm &&
                    rf.operation==FeatureOp::NewBody && rf.form==0 && rf.sketchId==replacement->id) {
                    if (auto resize=rectangularCapResize(sketch(rf.sketchId),*replacement))
                        resizedBodies.emplace(rf.resultBodyId,*resize);
                }
                auto resized=resizedBodies.find(rf.targetBodyId);
                bool continuesCap=false;
                if (recipe[i].kind==FeatureKind::ToolApply && isFaceIndexTool(recipe[i].tool.kind) &&
                    rf.kind==FeatureKind::ToolApply && rf.targetBodyId==recipe[i].targetBodyId) {
                    const auto it=std::ranges::find(ref.bodies(),rf.targetBodyId,&Body::id);
                    if (it!=ref.bodies().end() && !it->solid.isMesh()) {
                        FaceReferenceSnapshot snap{it->solid,{}, {},{}};
                        snap.elements=rf.tool.elements;
                        snap.planar=it->solid.planarFaceFingerprints();
                        if (resized!=resizedBodies.end() && rf.tool.kind==ToolKind::PushPull &&
                            snap.elements.size()==1 && snap.planar.size()==6) {
                            const auto cap=std::ranges::find(snap.planar,snap.elements.front(),&FaceFingerprint::index);
                            if (cap!=snap.planar.end() && std::abs(dot(cap->normal,resized->second.normal))>1.0-1e-5) {
                                snap.capResize=resized->second;
                                continuesCap=true;
                            }
                        }
                        if (control) retained+=snap.source.estimatedBytes()+snap.planar.size()*sizeof(FaceFingerprint);
                        faceRefByStep.emplace(i,std::move(snap));
                    }
                }
                if (i+1==limit) break;
                if (!continuesCap && resized!=resizedBodies.end()) resizedBodies.erase(resized);
                if (rf.broken) break;
                runFeature(ref,rf,nullptr,nullptr);
            }
        } catch (...) {
            // Keep the valid prefix. Missing references are checked below.
        }
    }

    for (std::size_t index=0;index<recipe.size();++index) {
        Feature& f=recipe[index];
        try {
            if (!permitted(scratch)) return false;
            auto started=std::chrono::steady_clock::now();
            const bool semantic=!f.selection.empty();
            if (semantic && f.selection.size()!=f.tool.elements.size())
                return fail(index,"Missing or repeated edge input / face input");
            if (strictInputs && f.kind==FeatureKind::ToolApply && isFaceIndexTool(f.tool.kind) &&
                !f.tool.elements.empty() && !faceRefByStep.contains(index))
                return fail(index,"Face evidence unavailable after failed feature");
            if (semantic) {
                Document prefix=restore(scratch.current,scratch.nextId,scratch.drawings,scratch.serial,
                                        identity,0,featureWatermark,scratch.elementWatermark);
                prefix.features.list.assign(recipe.begin(),recipe.begin()+index);
                refs::Snapshot lookup(prefix);
                const bool face=isFaceIndexTool(f.tool.kind);
                const auto target=face?refs::Target::Plane:refs::Target::Edge;
                std::vector<int> elements;
                for (const auto& member:f.selection) {
                    auto resolved=lookup.resolve(prefix,{1,identity,{},target,member.origin.role,
                                                        refs::Quantity::Single,1,{member}});
                    if (resolved.verdict!=refs::Verdict::Unique || resolved.owners.front()!=f.targetBodyId ||
                        std::ranges::find(elements,resolved.indices.front())!=elements.end())
                        return fail(index,(face?std::string("Face reference ambiguous or lost: "):
                                "Edge reference lost: edgeRef["+std::to_string(elements.size())+"] ")+resolved.reason);
                    elements.push_back(resolved.indices.front());
                }
                f.tool.elements=std::move(elements);
            }
            auto it=faceRefByStep.find(index);
            const FaceReferenceSnapshot* snap=it==faceRefByStep.end()?nullptr:&it->second;
            if (!semantic && !snap && f.kind==FeatureKind::ToolApply &&
                isFaceIndexTool(f.tool.kind) && !f.tool.elements.empty())
                return fail(index,"Face evidence unavailable after failed feature");
            if (!semantic && !snap && f.kind==FeatureKind::ToolApply && f.tool.kind==ToolKind::OffsetFaces &&
                index<features.list.size() && f.tool.elements==features.list[index].tool.elements)
                return fail(index,"Offset face reference unavailable; reselect the faces");
            if (!semantic && f.kind==FeatureKind::ToolApply && isFaceIndexTool(f.tool.kind) &&
                !f.tool.elements.empty() && std::any_of(recipe.begin(),recipe.begin()+index,[&](const auto& prev) {
                    if (prev.kind!=FeatureKind::ToolApply || prev.tool.kind!=ToolKind::Split) return false;
                    const auto& old=feature(prev.id).tool;
                    return (prev.tool.value!=old.value || prev.tool.axis!=old.axis ||
                        prev.tool.vector.x!=old.vector.x || prev.tool.vector.y!=old.vector.y ||
                        prev.tool.vector.z!=old.vector.z) &&
                        std::ranges::find(prev.outputBodies,f.targetBodyId)!=prev.outputBodies.end();
                })) return fail(index,"Face reference ambiguous after split; specify an output side");
            auto resolved=std::chrono::steady_clock::now();
            runFeature(scratch,f,replacement,snap,semantic);
            for (int id:f.outputBodies) {
                const auto metrics=scratch.get(id).solid.metrics();
                if (metrics.solid_count<1 || !std::isfinite(metrics.volume_mm3) || metrics.volume_mm3<=0 ||
                    !std::ranges::all_of(metrics.size_mm,[](double mm){return std::isfinite(mm) && mm>0;}))
                    return fail(index,"Invalid exact output");
            }
            if (control) {
                control->resolveMs+=std::chrono::duration<double,std::milli>(resolved-started).count();
                control->geometryMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-resolved).count();
            }
            if (!permitted(scratch)) return false;
        } catch (const Standard_Failure& e) {
            const std::string detail=occtFailureText(e);
            return fail(index,"几何内核运算失败 (Kernel failure)"+(detail.empty()?std::string():": "+detail));
        } catch (const std::exception& e) {
            return fail(index,e.what()&&*e.what()?e.what():"几何运算失败 (Geometry failure)");
        } catch (...) {
            return fail(index,"几何运算失败：未知异常 (Unknown kernel failure)");
        }
    }
    // Unreferenced independent sketches are not produced by the recipe, so
    // replay must copy their latest geometry and keep them in the document.
    for (const auto& live:drawings) {
        const bool referenced=std::ranges::any_of(recipe,[&](const Feature& f){
            return featureUsesSketch(f,live.id);
        });
        if (referenced) continue;
        auto it=std::ranges::find(scratch.drawings,live.id,&Sketch::id);
        if (it==scratch.drawings.end()) scratch.drawings.push_back(live);
        else *it=live;
    }
    // Keep user-visible metadata (renames, visibility) from the live document
    // for every id that survives the replay.
    for (auto& body:scratch.current) {
        auto it=std::ranges::find(current,body.id,&Body::id);
        if (it!=current.end()) {
            body.name=it->name;
            body.visible=it->visible;
            body.color=it->color;
            body.material=it->material;
        }
    }
    for (auto& sketch:scratch.drawings) {
        auto it=std::ranges::find(drawings,sketch.id,&Sketch::id);
        if (it!=drawings.end()) {
            sketch.name=it->name;
            sketch.visible=it->visible;
        }
    }
    if (!recipe.empty()) {
        std::string supportError;
        if (!scratch.refreshSketchSupports(scratch.current,scratch.drawings,recipe,supportError))
            return fail(recipe.size()-1,supportError);
    }
    FeatureHistory next=features;
    next.list=std::move(recipe);
    next.detached=false;
    next.detachReason.clear();
    next.needsRebuild=false;
    if (!next.list.empty() && next.list.size()==features.list.size()) {
        try {
            auto start=std::chrono::steady_clock::now();
            scratch.setFeatureHistory(next);
            const auto graph=scratch.dependencyGraph();
            if (control) {
                if (!control->affected.empty()) {
                    auto also=graph.affectedFeatures(DependencyKind::Feature,control->affected.front());
                    for (int id:also)
                        if (std::ranges::find(control->affected,id)==control->affected.end())
                            control->affected.push_back(id);
                    std::ranges::sort(control->affected);
                }
                control->graphMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            }
        } catch (const std::exception& problem) { error=problem.what(); return false; }
    }
    if (!permitted(scratch)) return false;
    auto nextBodies=std::move(scratch.current);
    auto nextSketches=std::move(scratch.drawings);
    const int newNextId=std::max(nextId,scratch.nextId);
    const int newSerial=scratch.serial;
    commit(std::move(nextBodies),std::move(nextSketches));
    nextId=newNextId;
    serial=newSerial;
    features=std::move(next);
    error.clear();
    return true;
}
}
