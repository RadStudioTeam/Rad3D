// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <set>
#include <stdexcept>

#include <algorithm>

namespace rad3d {

namespace {
bool contains(const std::vector<int>& ids,int id) {
    return std::find(ids.begin(),ids.end(),id)!=ids.end();
}
}

// Validate before publishing a restored recipe. In replay order a read
// must have a base object or an earlier writer, including secondary inputs.
void Document::setFeatureHistory(FeatureHistory history) {
    std::set<int> available,ids,currentIds;
    for (const auto& body:current) currentIds.insert(body.id);
    for (const auto& body:history.baseBodies) {
        if (body.id<=0 || body.id>=history.baseNextId || !available.insert(body.id).second)
            throw std::invalid_argument("Invalid base body identity");
    }
    std::set<int> pendingSketches;
    if (!history.detached) for (const auto& f:history.list) {
        if (f.createdSketch && (f.kind!=FeatureKind::SketchForm ||
            f.sketchId<history.baseNextSketchId || !pendingSketches.insert(f.sketchId).second))
            throw std::invalid_argument("Invalid sketchId producer");
    }
    int lastCreated=history.baseNextId-1;
    for (auto& f:history.list) {
        if (f.id<=0 || f.id>=history.nextFeatureId || !ids.insert(f.id).second)
            throw std::invalid_argument("Invalid feature identity");
        // Detached history is archival and cannot be replayed. Diagnostic
        // features may describe an operation that did not produce a body.
        if (history.detached) continue;
        auto requireInput=[&](int id) {
            if (!available.contains(id))
                throw std::invalid_argument("Missing or forward targetBodyId in feature #"+std::to_string(f.id));
        };
        if (f.createdSketch) pendingSketches.erase(f.sketchId);
        auto requireSketch=[&](int id) {
            if (pendingSketches.contains(id))
                throw std::invalid_argument("Forward sketchId reference");
            auto it=std::ranges::find(drawings,id,&Sketch::id);
            if (it==drawings.end()) throw std::invalid_argument("Missing sketchId/sketchIdB input");
            if (it->support.faceBound()) requireInput(it->support.body);
        };
        const bool tool=f.kind==FeatureKind::ToolApply;
        const bool split=tool && f.tool.kind==ToolKind::Split;
        const bool array=tool && (f.tool.kind==ToolKind::Linear || f.tool.kind==ToolKind::Circular);
        const bool creates=array || split || (tool && (f.tool.kind==ToolKind::Copy ||
            (f.tool.kind==ToolKind::Mirror && f.tool.keep))) ||
            (!tool && (f.kind!=FeatureKind::SketchForm || f.operation==FeatureOp::NewBody));
        if (!f.broken) {
            if (tool || !creates) requireInput(f.targetBodyId);
            else if (f.targetBodyId) throw std::invalid_argument("Unexpected targetBodyId");
            if (!tool) requireSketch(f.sketchId);
            if (f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) requireSketch(f.sketchIdB);
            if (tool && f.tool.kind==ToolKind::Align) {
                if (f.tool.elements.empty() || f.tool.elements.front()==f.targetBodyId)
                    throw std::invalid_argument("Invalid alignment input");
                requireInput(f.tool.elements.front());
            }
        }
        if (f.outputBodies.empty() && f.resultBodyId>0) {
            if (split) f.outputBodies.push_back(f.targetBodyId);
            f.outputBodies.push_back(f.resultBodyId);
        }
        if (f.broken && !f.resultBodyId && f.outputBodies.empty()) continue;
        if (f.outputBodies.empty() || (!f.broken && f.outputBodies.back()!=f.resultBodyId))
            throw std::invalid_argument("Invalid feature resultBodyId");
        if (!f.broken) {
            if (array && (f.tool.count<2 || f.tool.count>100))
                throw std::invalid_argument("Invalid array count");
            const auto count=array ? f.tool.count-1 : split ? 2 : 1;
            if (int(f.outputBodies.size())!=count ||
                ((!creates || split) && f.outputBodies.front()!=f.targetBodyId))
                throw std::invalid_argument("Invalid feature output slots");
        }
        for (size_t i=0;i<f.outputBodies.size();++i) {
            const int id=f.outputBodies[i];
            if (!currentIds.contains(id)) throw std::invalid_argument("Missing output body");
            if (!i && id==f.targetBodyId && (split || !creates)) continue;
            // Expanding an earlier array allocates new slots above all later
            // features. Only the original slot participates in creation order.
            if (id<history.baseNextId || (array && i ? id<=f.outputBodies[i-1] : id<=lastCreated) ||
                !available.insert(id).second)
                throw std::invalid_argument("Invalid output body order");
            if (!array || !i) lastCreated=id;
        }
    }
    // Installing a recipe outside a commit is a new session boundary. Old
    // picks cannot be reused even if the restored revision is identical.
    session=Session{};
    featureWatermark=std::max(featureWatermark,history.nextFeatureId);
    features=std::move(history);
}

std::vector<int> DependencyGraph::affectedFeatures(DependencyKind kind,int id) const {
    std::vector<int> sketches,bodies,features;
    if (kind==DependencyKind::Sketch) sketches.push_back(id);
    else if (kind==DependencyKind::Body) bodies.push_back(id);
    else features.push_back(id);

    auto addUnique=[](std::vector<int>& values,int value) {
        if (!contains(values,value)) values.push_back(value);
    };
    // Feature nodes are emitted in replay order by dependencyGraph(). One
    // ascending pass is intentional: an earlier in-place feature is not
    // re-executed because a later feature changed its shared body.
    for (const auto& node:nodes) {
        if (node.kind!=DependencyKind::Feature) continue;
        bool affected=contains(features,node.id);
        if (!affected) {
            for (const auto& edge:edges) {
                if (edge.from!=DependencyKind::Feature || edge.fromId!=node.id) continue;
                if (edge.relation==DependencyRelation::UsesSketch &&
                    contains(sketches,edge.toId)) { affected=true; break; }
                if (edge.relation==DependencyRelation::TargetsBody &&
                    contains(bodies,edge.toId)) { affected=true; break; }
            }
        }
        if (!affected) continue;
        addUnique(features,node.id);
        for (const auto& edge:edges) {
            if (edge.from!=DependencyKind::Feature || edge.fromId!=node.id) continue;
            if (edge.relation==DependencyRelation::ProducesBody) addUnique(bodies,edge.toId);
        }
        for (const auto& produced:nodes) {
            if (produced.kind==DependencyKind::Sketch && produced.producedByFeature==node.id)
                addUnique(sketches,produced.id);
        }
    }

    std::vector<int> result;
    for (const auto& node:nodes)
        if (node.kind==DependencyKind::Feature && contains(features,node.id))
            result.push_back(node.id);
    return result;
}

} // namespace rad3d
