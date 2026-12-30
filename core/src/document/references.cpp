// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "references.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <map>
#include <numbers>
#include <rad3d/regions.hpp>
#include <stdexcept>

namespace rad3d::refs {
namespace {
bool verified(const FeatureHistory& history) {
    return !history.needsRebuild && !history.detached &&
        std::none_of(history.list.begin(),history.list.end(),[](const Feature& f){return f.broken;});
}
double dot(Point a,Point b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
double linearTolerance(double scale) { return std::clamp(std::abs(scale)*1e-9,1e-7,1e-5); }
Point subtract(Point a,Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Point cross(Point a,Point b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
double distance(Point a,Point b) { auto v=subtract(a,b); return std::hypot(v.x,v.y,v.z); }
bool aligned(Point a,Point b) {
    return std::abs(dot(a,a)-1)<1e-8 && std::abs(dot(b,b)-1)<1e-8 && dot(a,b)>1-1e-10;
}
bool agrees(const Witness& a,const Witness& b) {
    // The sketch datum is fixed in v1. The cap offset is recomputed from the
    // signed feature extent, never from a stored world-space face position.
    const auto o=a.frame.origin, base=b.frame.origin;
    return a.border==b.border && distance(a.axis,b.axis)<=1e-8 &&
        a.boundaries==b.boundaries && a.holes==b.holes && a.geometry==b.geometry && a.direction==b.direction && a.winding==b.winding && a.adjacent==b.adjacent &&
        std::abs(a.first-b.first)<=1e-8 && std::abs(a.last-b.last)<=1e-8 && a.toleranceVersion==b.toleranceVersion &&
        std::hypot(o.x-base.x,o.y-base.y,o.z-base.z)<=1e-7 &&
        aligned(a.frame.normal,b.frame.normal) && aligned(a.frame.right,b.frame.right);
}
Witness profileEvidence(const Sketch& sketch,const Profile& p,int winding) {
    Witness w;
    w.frame=sketch.plane;
    w.winding=winding;
    w.geometry=p.radius>0 ? Geometry::Circle : p.ellipse ? Geometry::Ellipse : Geometry::Polygon;
    for (const auto& edge:p.chain) {
        if (edge.through || edge.splineLike()) w.geometry=Geometry::Curve;
        w.adjacent.push_back(edge.elementId);
    }
    if (!w.adjacent.empty()) {
        auto first=std::min_element(w.adjacent.begin(),w.adjacent.end());
        std::rotate(w.adjacent.begin(),first,w.adjacent.end());
    }
    return w;
}
}

Snapshot::Snapshot(const Document& doc,bool reverseTraversal)
    : token(std::make_shared<const ModelScope>(doc.scope())) {
    const auto& history=doc.featureHistory();
    if (!verified(history))
        throw std::invalid_argument("Unverified upstream state");
    for (const auto& sketch:doc.sketches()) {
        auto analysis=regions::analyze(sketch.profiles);
        for (const auto& issue:analysis.issues) {
            if (issue.kind!=regions::IssueKind::Overlap) continue;
            for (int i:{issue.contour,issue.otherContour})
                if (i>=0 && size_t(i)<sketch.profiles.size()) overlapping.insert(sketch.profiles[i].elementId);
        }
        for (const auto& region:analysis.regions) {
            const auto& p=sketch.profiles.at(region.outer);
            auto evidence=profileEvidence(sketch,p,Solid::winding(p));
            auto holes=region.holes;
            std::sort(holes.begin(),holes.end(),[&](int a,int b){
                return sketch.profiles[a].elementId<sketch.profiles[b].elementId;
            });
            for (int hole:holes) {
                const auto& loop=sketch.profiles.at(hole);
                auto inner=profileEvidence(sketch,loop,Solid::winding(loop));
                evidence.holes.insert(evidence.holes.end(),{loop.elementId,
                    std::uint64_t(inner.geometry),std::uint64_t(inner.winding+1),inner.adjacent.size()});
                evidence.holes.insert(evidence.holes.end(),inner.adjacent.begin(),inner.adjacent.end());
            }
            Origin key{0,0,0,sketch.id,p.elementId,0,Role::Profile};
            entries.push_back({Target::Region,region.outer,{key,evidence},sketch.id});
        }
    }
    using Labels=std::map<int,Origin>;
    std::map<int,Labels> labels;
    std::map<int,std::map<Origin,double>> displacements;
    using Image=Solid::FaceImage;
    using Type=Solid::Topology::Type;
    const auto collect=[&](const Document& model) {
        for (const auto& feature:model.featureHistory().list) {
            auto input=labels[feature.targetBodyId];
            const auto offsets=displacements[feature.targetBodyId];
            for (int body:feature.outputBodies) labels.erase(body);
            if (!feature.evolution) {
                if (std::ranges::find(feature.outputBodies,feature.targetBodyId)!=feature.outputBodies.end())
                    for (const auto& [id,origin]:input) unsupported.insert(origin.body);
                unsupported.insert(feature.outputBodies.begin(),feature.outputBodies.end());
                continue;
            }
            const auto steps=Solid::faceImages(*feature.evolution);
            for (const auto& link:Solid::topologyLinks(*feature.evolution)) {
                using State=Solid::Link::State;
                if (link.state==State::Unique) continue;
                std::vector<Origin> incident;
                for (int face:link.faces) if (input.contains(face)) incident.push_back(input.at(face));
                if (incident.size()!=link.faces.size()) continue;
                std::sort(incident.begin(),incident.end());
                blocked.push_back({std::move(incident),link.vertex?Target::Vertex:Target::Edge,
                    link.state==State::Unknown?Verdict::Unsupported:
                    link.state==State::Deleted?Verdict::Missing:Verdict::Ambiguous});
            }
            for (const auto& faces:Solid::splitCorners(*feature.evolution)) {
                std::vector<Origin> incident;
                for (int face:faces) if (input.contains(face)) incident.push_back(input.at(face));
                if (incident.size()==faces.size()) {
                    std::sort(incident.begin(),incident.end());
                    splitCorners.push_back(std::move(incident));
                }
            }
            if (steps.empty()) {
                for (const auto& [id,origin]:input) unsupported.insert(origin.body);
                unsupported.insert(feature.outputBodies.begin(),feature.outputBodies.end());
            }
            for (const auto& image:steps) {
                if (image.slot<=0 || size_t(image.slot)>feature.outputBodies.size()) continue;
                const int body=feature.outputBodies[image.slot-1];
                if (image.type==Image::Type::Unknown) {
                    if (input.contains(image.source)) unsupported.insert(input.at(image.source).body);
                    continue;
                }
                if (!image.output) continue;
                Origin origin;
                if (image.type==Image::Type::Continuation) {
                    if (!input.contains(image.source)) continue;
                    origin=input.at(image.source);
                    displacements[body][origin]=offsets.contains(origin)?offsets.at(origin):0;
                    if (feature.kind==FeatureKind::ToolApply && feature.tool.kind==ToolKind::PushPull &&
                        feature.tool.elements.size()==1 && feature.tool.elements.front()==image.source)
                        displacements[body][origin]+=feature.tool.value;
                } else {
                    const Role role=image.type==Image::Type::Start ? Role::Start :
                        image.type==Image::Type::End ? Role::End : Role::Wall;
                    origin={feature.id,image.slot,body,feature.sketchId,image.element,image.segment,role};
                }
                auto& table=labels[body];
                if (auto [it,unique]=table.emplace(image.output,origin); !unique && it->second!=origin)
                    unsupported.insert(body);
            }
        }
    };
    // Recover transient evidence only by replay; never transfer TopExp indices
    // between a restored B-rep and a new construction without verification.
    std::optional<Document> replay;
    if (std::ranges::any_of(history.list,[](const Feature& f) {
            return !f.evolution && f.kind==FeatureKind::SketchForm && !f.form &&
                   f.operation!=FeatureOp::Merge;
        })) {
        replay.emplace(doc);
        std::string error;
        if (!replay->rebuildFeatureHistory(error))
            throw std::invalid_argument("Cannot recover topology history: "+error);
    }
    collect(replay?*replay:doc);
    // Count all proven descendants before geometry filtering. Losing evidence
    // on one branch must never upgrade the other branch to a unique match.
    std::set<Origin> seen;
    for (const auto& [body,table]:labels)
        for (const auto& [face,source]:table)
            if (!seen.insert(source).second) branched.insert(source);
    for (const auto& body:doc.bodies()) {
        if (!labels.contains(body.id)) continue;
        const auto facts=body.solid.topology();
        const auto& table=labels.at(body.id);
        const auto rebuilt=replay ? replay->get(body.id).solid.topology() : std::vector<Solid::Topology>{};
        auto labelFor=[&](int id)->const Origin* {
            int key=id;
            if (replay) {
                const auto face=std::ranges::find_if(facts,[&](const auto& f){
                    return f.index==id && (f.type==Type::Plane || f.type==Type::Cylinder);
                });
                if (face==facts.end()) return nullptr;
                key=0;
                for (const auto& f:rebuilt) {
                    if (f.type!=face->type || f.orientation!=face->orientation ||
                        f.boundaries.size()!=face->boundaries.size() ||
                        !aligned(f.direction,face->direction) ||
                        distance(f.center,face->center)>linearTolerance(f.measure) ||
                        std::abs(f.measure-face->measure)>linearTolerance(f.measure) ||
                        std::abs(f.span-face->span)>1e-8) continue;
                    if (key) { unsupported.insert(body.id); return nullptr; }
                    key=f.index;
                }
                if (!key) { unsupported.insert(body.id); return nullptr; }
            }
            auto it=table.find(key);
            return it==table.end()?nullptr:&it->second;
        };
        auto edgeById=[&](int id)->const Solid::Topology* {
            for (const auto& fact:facts)
                if (fact.index==id && (fact.type==Type::Line || fact.type==Type::Circle)) return &fact;
            return nullptr;
        };
        for (const auto& fact:facts) {
            if (fact.type==Type::Unsupported) {
                if (table.contains(fact.index)) unsupported.insert(table.at(fact.index).body);
                continue;
            }
            std::vector<Origin> sources;
            for (int face:fact.faces) if (const auto* source=labelFor(face)) sources.push_back(*source);
            if (sources.empty() || sources.size()!=fact.faces.size()) continue;
            std::sort(sources.begin(),sources.end());
            auto key=sources.front();
            const auto& sketch=doc.sketch(key.sketch);
            auto profile=std::ranges::find(sketch.profiles,key.element,&Profile::elementId);
            if (profile==sketch.profiles.end()) continue;
            auto w=profileEvidence(sketch,*profile,Solid::winding(*profile));
            const auto& f=doc.feature(key.producer);
            w.direction=f.extent<0?-1:1;
            Target target=Target::Plane;
            if (fact.type!=Type::Line && fact.type!=Type::Circle) {
                for (int edge:fact.boundaries) {
                    const auto* boundary=edgeById(edge);
                    if (!boundary) continue;
                    Origin boundaryKey;
                    boundaryKey.role=Role::Boundary;
                    for (int face:boundary->faces) {
                        if (fact.type!=Type::Vertex && face==fact.index) continue;
                        if (const auto* tag=labelFor(face)) boundaryKey.incident.push_back(*tag);
                    }
                    std::sort(boundaryKey.incident.begin(),boundaryKey.incident.end());
                    if (fact.type==Type::Vertex) {
                        // Endpoint role in the canonical curve direction; a coincident
                        // point on another edge is not an interchangeable vertex.
                        const double along=dot(subtract(fact.center,boundary->center),boundary->direction);
                        if (boundary->type!=Type::Line ||
                            std::abs(std::abs(along)-boundary->measure/2)>linearTolerance(boundary->measure))
                            continue;
                        boundaryKey.role=along<0?Role::Start:Role::End;
                    }
                    w.border.push_back(std::move(boundaryKey));
                }
                if (fact.type==Type::Vertex && w.border.size()!=fact.boundaries.size()) continue;
                std::sort(w.border.begin(),w.border.end(),[](const Origin& a,const Origin& b) {
                    if (a.role!=b.role) return a.role<b.role;
                    return std::lexicographical_compare(a.incident.begin(),a.incident.end(),
                                                        b.incident.begin(),b.incident.end());
                });
            }
            w.axis=fact.direction;
            if (fact.type==Type::Plane) {
                w.geometry=Geometry::Planar;
                if (key.role!=Role::Wall) {
                    const auto sign=(key.role==Role::End?1:-1)*w.direction;
                    if (dot(fact.direction,sketch.plane.normal)*sign<1-1e-10) continue;
                    const double offset=(key.role==Role::End?f.extent:0)+sign*displacements[body.id][key];
                    if (std::abs(dot(subtract(fact.center,w.frame.origin),w.frame.normal)-offset)>
                        linearTolerance(offset)) continue;
                } else {
                    auto it=std::ranges::find(profile->chain,key.branch,&Segment::elementId);
                    if (it==profile->chain.end() || it->through || it->splineLike()) continue;
                    auto uv=profile->from(it-profile->chain.begin());
                    const auto up=cross(w.frame.normal,w.frame.right);
                    const auto offset=subtract(fact.center,w.frame.origin);
                    const double nx=dot(fact.direction,w.frame.right),ny=dot(fact.direction,up);
                    if (std::abs(dot(fact.direction,w.frame.normal))>1e-8 ||
                        std::abs(nx*(it->end.u-uv.u)+ny*(it->end.v-uv.v))>1e-7 ||
                        std::abs(dot(offset,fact.direction)-nx*uv.u-ny*uv.v-displacements[body.id][key])>1e-7)
                        continue;
                }
            } else if (fact.type==Type::Cylinder) {
                if (key.role!=Role::Wall || profile->radius<=0 ||
                    std::abs(profile->radius-fact.measure)>linearTolerance(profile->radius) ||
                    fact.span<=1e-8 ||
                    std::abs(dot(sketch.plane.normal,fact.direction))<1-1e-10) continue;
                const auto& frame=sketch.plane;
                const auto offset=subtract(fact.center,frame.origin);
                if (std::hypot(dot(offset,frame.right)-profile->start.u,
                               dot(offset,cross(frame.normal,frame.right))-profile->start.v)>
                    linearTolerance(profile->radius)) continue;
                target=Target::Surface;
                w.geometry=Geometry::Cylindrical;
                w.direction=fact.orientation;
                w.last=fact.span;
            } else {
                key.incident=sources;
                target=fact.type==Type::Vertex?Target::Vertex:Target::Edge;
                key.role=target==Target::Vertex?Role::Intersection:Role::Boundary;
                w.geometry=fact.type==Type::Vertex?Geometry::Corner:
                    fact.type==Type::Line?Geometry::Line:Geometry::Circle;
                if (fact.type==Type::Circle) {
                    w.last=fact.span;
                    // A full rim has no preferred parameter direction. OCCT
                    // can reverse its axis after a through cut. Normalize to
                    // the source sketch while keeping both incident roles.
                    if (std::abs(fact.span-2*std::acos(-1.0))<1e-8 &&
                        dot(w.axis,sketch.plane.normal)<0)
                        w.axis={-w.axis.x,-w.axis.y,-w.axis.z};
                }
                if (fact.type==Type::Line) {
                    if (fact.span<1e-7) continue;
                    // Ratios bind the trimmed interval while allowing the underlying
                    // segment or extrusion to change its design length.
                    const auto& plane=sketch.plane;
                    auto offset=subtract(fact.center,plane.origin);
                    double middle=0, length=0;
                    if (std::abs(dot(fact.direction,plane.normal))>1-1e-10) {
                        length=std::abs(f.extent);
                        middle=dot(offset,plane.normal)*w.direction;
                    } else {
                        for (const auto& source:sources) {
                            if (!source.branch || source.element!=profile->elementId) continue;
                            auto it=std::ranges::find(profile->chain,source.branch,&Segment::elementId);
                            if (it==profile->chain.end()) continue;
                            auto start=profile->from(it-profile->chain.begin());
                            double u=it->end.u-start.u,v=it->end.v-start.v;
                            length=std::hypot(u,v);
                            if (length<=1e-7) continue;
                            middle=((dot(offset,plane.right)-start.u)*u+
                                    (dot(offset,cross(plane.normal,plane.right))-start.v)*v)/length;
                            break;
                        }
                    }
                    if (length<=1e-7) continue;
                    w.first=(middle-fact.measure/2)/length;
                    w.last=(middle+fact.measure/2)/length;
                }
            }
            w.boundaries=fact.boundaries.size();
            entries.push_back({target,fact.index,{key,w},body.id});
        }
    }
    if (reverseTraversal) std::reverse(entries.begin(),entries.end());
}

std::vector<Hit> Snapshot::hits(Target target,int owner,Role role) const {
    std::vector<Hit> out;
    for (size_t i=0;i<entries.size();++i) {
        const auto& entry=entries[i];
        const auto& key=entry.binding.origin;
        if (entry.target==target && key.role==role && entry.owner==owner)
            out.push_back({token,i});
    }
    return out;
}

std::vector<Binding> Snapshot::bindSelections(const Document& doc,Target target,int owner,
                                               std::span<const int> indices) const {
    std::vector<Binding> result;
    std::set<int> seen;
    for (int index:indices) {
        const Entry* match=nullptr;
        for (auto& entry:entries) {
            if (entry.target!=target || entry.owner!=owner || entry.index!=index) continue;
            if (match) return {};
            match=&entry;
        }
        if (!match || !seen.insert(index).second) return {};
        const auto& binding=match->binding;
        Reference ref{1,doc.documentId(),{},target,binding.origin.role,Quantity::Single,1,{binding}};
        auto resolved=resolve(doc,ref);
        if (resolved.verdict!=Verdict::Unique || resolved.indices.front()!=index ||
            resolved.owners.front()!=owner) return {};
        result.push_back(binding);
    }
    return result;
}

Reference Snapshot::capture(const Document& doc,Intent intent,std::span<const Hit> selected) const {
    Reference ref{1,token->document,{},intent.target,intent.role,intent.quantity,intent.count,{}};
    if (*token!=doc.scope() || selected.size()!=intent.count)
        throw std::invalid_argument("Stale snapshot or incomplete selection");
    for (const auto& hit:selected) {
        if (hit.token!=token || hit.index>=entries.size())
            throw std::invalid_argument("Foreign pick cache");
        const auto& entry=entries[hit.index];
        if (entry.target!=intent.target || entry.binding.origin.role!=intent.role)
            throw std::invalid_argument("Selection intent mismatch");
        ref.members.push_back(entry.binding);
    }
    auto result=resolve(doc,ref);
    if (result.verdict!=Verdict::Unique) throw std::invalid_argument(result.reason);
    return ref;
}

Result Snapshot::resolve(const Document& doc,const Reference& ref) const {
    if (*token!=doc.scope() || ref.document!=token->document || !verified(doc.featureHistory()))
        return {Verdict::Stale,"Different document, session or revision"};
    if (ref.version!=1 || !ref.instancePath.empty() ||
        (ref.target<Target::Region || ref.target>Target::Surface))
        return {Verdict::Unsupported,"Unknown version, instance path or target"};
    if (!ref.count || ref.members.size()!=ref.count ||
        (ref.quantity!=Quantity::OrderedSet && !(ref.quantity==Quantity::Single && ref.count==1)))
        return {Verdict::Invalid,"Invalid cardinality"};
    Result result{Verdict::Unique,"Verified"};
    for (const auto& m:ref.members) {
        if (m.origin.role!=ref.intent) return {Verdict::Invalid,"Role mismatch"};
        if (std::find(result.sources.begin(),result.sources.end(),m.origin)!=result.sources.end())
            return {Verdict::Invalid,"Duplicate selection"};
        if (unsupported.contains(m.origin.body))
            return {Verdict::Unsupported,"Incomplete operation history"};
        if ((ref.target==Target::Plane || ref.target==Target::Surface) && branched.contains(m.origin))
            return {Verdict::Ambiguous,"Multiple output branches"};
        if (ref.target==Target::Region && overlapping.contains(m.origin.element))
            return {Verdict::Ambiguous,"Overlapping region"};
        if (ref.target==Target::Vertex &&
            std::ranges::find(splitCorners,m.origin.incident)!=splitCorners.end())
            return {Verdict::Ambiguous,"Corner shared by split outputs"};
        for (const auto& block:blocked)
            if (ref.target==block.kind && m.origin.incident==block.incident)
                return {block.reason,"Subshape continuation not unique"};
        const Entry* found=nullptr;
        for (const auto& e:entries) {
            if (e.target!=ref.target || e.binding.origin!=m.origin) continue;
            if (found) return {Verdict::Ambiguous,"Multiple descendants"};
            found=&e;
        }
        if (!found) return {Verdict::Missing,"Source output unavailable"};
        if (!agrees(m.evidence,found->binding.evidence))
            return {Verdict::Invalid,"Geometric evidence changed"};
        result.indices.push_back(found->index);
        result.owners.push_back(found->owner);
        result.sources.push_back(m.origin);
    }
    return result;
}

Result Snapshot::inspect(const Document& doc,const Reference& ref) const {
    auto result=resolve(doc,ref);
    if (result.verdict!=Verdict::Unique) return result;
    const auto graph=doc.dependencyGraph();
    std::set<int> ids;
    for (const auto& key:result.sources) {
        const auto affected=key.producer ? graph.affectedFeatures(DependencyKind::Feature,key.producer)
                                         : graph.affectedFeatures(DependencyKind::Sketch,key.sketch);
        ids.insert(affected.begin(),affected.end());
    }
    for (const auto& f:doc.featureHistory().list)
        if (ids.contains(f.id)) result.affected.push_back(f.id);
    return result;
}
}
