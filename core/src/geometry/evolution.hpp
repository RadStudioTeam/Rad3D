// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/solid.hpp>
#include <algorithm>
#include <cstdint>
#include <set>

namespace rad3d {
// Indices are transient, one-based TopExp maps of the specific operands and
// outputs of ONE operation. They must never become document identifiers.
struct Evolution {
    enum class Operation { Extrusion, Cut, Push, Split };
    enum class Kind { Face, Edge, Vertex };
    enum class Change { Kept, Modified, Generated, Deleted, Unknown };
    enum class Role { None, Start, End, Wall, SplitPlane, MovedCap };
    struct Step {
        Kind kind;
        int operand, source, slot, output;
        Change change;
        Role role=Role::None;
        std::uint64_t element=0, segment=0;
        bool operator==(const Step&) const = default;
    };
    Operation operation;
    std::vector<Step> steps;
    size_t recordedSteps=0;
    std::vector<std::vector<int>> splitCorners;
    struct Input { Kind kind; int source; std::vector<int> faces; };
    std::vector<Input> inputs;
    static const Evolution* of(const Solid& solid) { return solid.evolution_.get(); }
    static void attach(Solid& solid,std::shared_ptr<Evolution> record) {
        record->recordedSteps=record->steps.size();
        solid.evolution_=std::move(record);
    }
    struct Relation {
        std::set<std::pair<int,int>> descendants;
        bool complete=false;
        bool merged=false;
        bool deleted() const { return complete && descendants.empty(); }
        bool split() const { return descendants.size()>1; }
    };
    Relation trace(Kind kind,int operand,int source) const {
        Relation result;
        if (source<=0 || operand<=0 || steps.size()!=recordedSteps) return result;
        std::set<int> covered;
        for (const auto& step:steps) {
            if (step.kind!=kind || step.operand!=operand || step.source!=source) continue;
            if (step.change==Change::Generated) continue;
            if (step.change==Change::Unknown) return {};
            covered.insert(step.slot);
            if (step.change!=Change::Deleted) result.descendants.emplace(step.slot,step.output);
        }
        if (!covered.contains(1) || (operation==Operation::Split && !covered.contains(2))) return {};
        result.complete=true;
        for (const auto& step:steps)
            if (step.kind==kind && step.operand>0 && step.change!=Change::Generated && (step.operand!=operand || step.source!=source) &&
                result.descendants.contains({step.slot,step.output})) result.merged=true;
        return result;
    }
};
}
