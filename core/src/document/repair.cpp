// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "references.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace rad3d::refs {
Repair::Repair(const Document& source,size_t slot)
    :prefix(std::make_shared<Document>(source)),generation(source.diagnosticGeneration) {
    if (source.previewOnly) throw std::invalid_argument("Uncommitted repair input");
    prefix->previewOnly=true;
    diagnostic.scope=source.scope();
    diagnostic.slot=slot;
    const auto& history=source.featureHistory();
    const auto failed=std::ranges::find(history.list,true,&Feature::broken);
    if (failed==history.list.end() || history.detached)
        throw std::invalid_argument("No repairable feature diagnostic");
    const auto& f=*failed;
    diagnostic.feature=f.id;
    diagnostic.body=f.targetBodyId;
    diagnostic.detail=f.error;
    const auto graph=source.dependencyGraph();
    diagnostic.blocked=graph.affectedFeatures(DependencyKind::Feature,f.id);
    std::erase(diagnostic.blocked,f.id);
    if (f.kind!=FeatureKind::ToolApply || slot>=f.tool.elements.size()) return;
    const bool edge=f.tool.kind==ToolKind::Fillet || f.tool.kind==ToolKind::Chamfer;
    if (!edge && f.tool.kind!=ToolKind::PushPull) return;
    diagnostic.target=edge?Target::Edge:Target::Plane;
    std::string error;
    // A final solid may already contain the modifier. Only present topology
    // from the strictly earlier prefix, never from the failed result.
    std::vector<Feature> before(history.list.begin(),failed);
    if (!prefix->rebuildFeatureRecipe(std::move(before),false,error,nullptr,true)) {
        diagnostic.recovery=Recovery::RebuildUpstream;
        diagnostic.detail=error;
        return;
    }
    const size_t edges=prefix->get(f.targetBodyId).solid.edgeCount();
    if (edges>1024 || f.tool.elements.size()>64 || edges*f.tool.elements.size()>4096) {
        diagnostic.detail="diagnostic_budget_exceeded";
        return;
    }
    Snapshot view(*prefix);
    if (edge) {
        if (f.edgeRefs.size()!=f.tool.elements.size()) return;
        matches=prefix->matchingEdgeSlots(f.targetBodyId,f.edgeRefs);
    }
    for (const auto& entry:view.entries) {
        if (entry.owner!=f.targetBodyId || entry.target!=diagnostic.target) continue;
        Option option{entry.index,entry.binding,{},std::make_shared<const ModelScope>(prefix->scope())};
        if (view.unsupported.contains(entry.binding.origin.body)) option.exclusion="unsupported_history";
        diagnostic.options.push_back(std::move(option));
    }
    selectSlot(slot);
}

void Repair::selectSlot(size_t slot) {
    if (diagnostic.options.empty()) return;
    if (candidate || closed || (slot && slot>=matches.size())) throw std::invalid_argument("Invalid slot");
    diagnostic.slot=slot;
    original=0;
    std::set<int> occupied;
    bool unresolved=false;
    for (size_t i=0;i<matches.size();++i) {
        if (i==slot) continue;
        if (matches[i].size()!=1 || !occupied.insert(matches[i].front()).second) unresolved=true;
    }
    for (auto& option:diagnostic.options) {
        if (option.exclusion=="unsupported_history") continue;
        option.exclusion=unresolved?"other_input_unresolved":occupied.contains(option.index)?"duplicate_input":"";
        option.token=std::make_shared<const ModelScope>(prefix->scope());
    }
    diagnostic.recovery=Recovery::Reselect;
    diagnostic.reason=Verdict::Missing;
    if (slot<matches.size()) {
        if (matches[slot].size()>1) diagnostic.reason=Verdict::Ambiguous;
        else if (matches[slot].size()==1) {
            original=matches[slot].front();
            diagnostic.recovery=Recovery::AdjustParameter;
            diagnostic.reason=Verdict::Invalid;
        }
    }
}

bool Repair::current(const Document& source) const {
    return !closed && source.scope()==diagnostic.scope && generation==source.diagnosticGeneration;
}

const Document& Repair::preview(const Document& source,const Selection& choice) {
    candidate.reset();
    if (!current(source) || choice.feature!=diagnostic.feature || choice.body!=diagnostic.body ||
        choice.slot!=diagnostic.slot) throw std::invalid_argument("Stale repair input");
    auto it=std::ranges::find(diagnostic.options,choice.index,&Option::index);
    if (it==diagnostic.options.end() || !it->exclusion.empty() ||
        it->token!=choice.token || it->binding.origin!=choice.expected)
        throw std::invalid_argument("Candidate unavailable or wrong selection");
    if (!choice.explicitRebind && (!original || choice.index!=original))
        throw std::invalid_argument("Parameter repair cannot replace a bound target");
    auto feature=source.feature(choice.feature);
    if (choice.value) {
        if (!std::isfinite(*choice.value)) throw std::invalid_argument("Invalid repair parameter");
        feature.tool.value=*choice.value;
    }
    feature.tool.elements.at(choice.slot)=choice.index;
    if (!feature.selection.empty()) feature.selection.at(choice.slot)=it->binding;
    else if (feature.tool.elements.size()==1) feature.selection={it->binding};
    if (diagnostic.target==Target::Edge) {
        // Explicit re-selection can name a new edge even when the prior
        // edge split. Keep only provable origins, never the old split origin.
        if (choice.explicitRebind)
            feature.selection=Snapshot(*prefix).bindSelections(*prefix,Target::Edge,choice.body,feature.tool.elements);
        if (feature.edgeRefs.size()!=feature.tool.elements.size())
            throw std::invalid_argument("Missing edge input slots");
        feature.edgeRefs[choice.slot]=prefix->captureEdgeReferences(choice.body,{choice.index}).at(0);
    } else {
        feature.tool.vector=prefix->get(choice.body).solid.facePlane(choice.index).normal;
    }
    Document trial=source;
    std::string error;
    auto recipe=source.featureHistory().list;
    *std::ranges::find(recipe,choice.feature,&Feature::id)=std::move(feature);
    if (!trial.rebuildFeatureRecipe(std::move(recipe),false,error,nullptr,true))
        throw std::runtime_error(error);
    trial.requireDeliverableHistory();
    if (trial.revision()!=diagnostic.scope.revision+1)
        throw std::runtime_error("Expected exactly one repair commit");
    trial.previewOnly=true;
    candidate.emplace(std::move(trial));
    return *candidate;
}

bool Repair::confirm(Document& source) {
    if (!candidate || !current(source)) return false;
    candidate->previewOnly=false;
    candidate->session.value=source.session.value;
    source=std::move(*candidate);
    cancel();
    return true;
}

void Repair::cancel() {
    candidate.reset();
    closed=true;
}
}

namespace rad3d {
std::vector<Document::RepairInput> Document::repairInputs() const {
    using namespace refs;
    std::vector<RepairInput> out;
    auto root=std::make_shared<Repair>(*this);
    std::map<int,Point> anchors;
    size_t count=1;
    for (size_t slot=0;slot<count;++slot) {
        auto plan=slot?std::make_shared<Repair>(*root):root;
        if (slot) plan->selectSlot(slot);
        const auto& d=plan->diagnosis();
        if (!slot && !d.options.empty() && d.target==Target::Edge) count=feature(d.feature).tool.elements.size();
        const char* reason="unsupported";
        if (d.reason==Verdict::Missing) reason="missing";
        if (d.reason==Verdict::Ambiguous) reason="ambiguous";
        if (d.reason==Verdict::Invalid) reason="invalid";
        const char* recovery="unsupported";
        if (d.recovery==Recovery::Reselect) recovery="reselect";
        if (d.recovery==Recovery::AdjustParameter) recovery="adjust";
        if (d.recovery==Recovery::RebuildUpstream) recovery="upstream";
        RepairInput input{d.feature,d.body,slot,
            d.target==Target::Edge?"edge":d.target==Target::Plane?"plane":"unsupported",
            reason,recovery,d.detail,d.blocked,{},plan};
        if (!slot && !d.options.empty()) {
            const auto& solid=plan->upstream().get(d.body).solid;
            const auto planes=solid.planarFaceFingerprints();
            for (const auto& option:d.options) {

                Point anchor;
                if (d.target==Target::Edge) anchor=solid.edgeFingerprint(option.index).midpoint;
                else {
                    auto it=std::ranges::find(planes,option.index,&FaceFingerprint::index);
                    if (it==planes.end()) throw std::runtime_error("Missing plane anchor");
                    anchor=it->anchor;
                }
                anchors.emplace(option.index,anchor);
            }
        }
        for (const auto& option:d.options) {
                const auto& origin=option.binding.origin;
                input.options.push_back({option.index,origin.producer,origin.slot,origin.element,
                                         option.exclusion,anchors.at(option.index)});
        }
        out.push_back(std::move(input));
    }
    return out;
}

std::shared_ptr<refs::Repair> Document::previewRepair(const RepairInput& input,int feature,int body,size_t slot,int index,
        std::optional<double> value,bool rebind,Document& display) const {
    if (&display==this) throw std::invalid_argument("Repair requires isolated display");
    if (!input.snapshot) throw std::invalid_argument("Missing diagnosis");
    auto plan=std::make_shared<refs::Repair>(*input.snapshot);
    const auto& options=plan->diagnosis().options;
    const auto it=std::ranges::find(options,index,&refs::Option::index);
    if (it==options.end()) throw std::invalid_argument("Unknown repair option");
    display=plan->preview(*this,{feature,body,slot,index,it->binding.origin,it->token,value,rebind});
    return plan;
}

bool Document::adoptRepair(refs::Repair& plan) { return plan.confirm(*this); }
}
