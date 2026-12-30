// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "plan.hpp"
#include <rad3d/constraints.hpp>
#include "../document/references.hpp"
#include <algorithm>
#include <cmath>

namespace rad3d::tx {
struct Ticket {
    Grant grant;
    Baseline base;
    Op op;
    int owner;
    refs::Reference source;
    std::weak_ptr<const Ticket> self;
};
namespace {
Error extrude(const Plan& p,size_t i,int) {
    auto arg=std::get_if<Extrude>(&p.steps[i].args);
    if (arg && arg->encoding!=Encoding::Region && arg->encoding!=Encoding::WholeSketch &&
        arg->encoding!=Encoding::Cell) return {Code::Invalid,"encoding",i};
    if (!arg || !std::isfinite(arg->length) || std::abs(arg->length)<1e-7 ||
        std::abs(arg->length)>1e6) return {Code::Invalid,"length",i};
    return {};
}
Error circle(const Plan& p,size_t i,int) {
    auto arg=std::get_if<Circle>(&p.steps[i].args);
    if (!arg || !std::isfinite(arg->u) || !std::isfinite(arg->v) ||
        !std::isfinite(arg->diameter) || arg->diameter<=2e-7) return {Code::Invalid,"circle",i};
    return {};
}
Error through(const Plan& p,size_t i,int owner) {
    auto arg=std::get_if<Through>(&p.steps[i].args);
    if (!arg || i!=1 || arg->plan!=p.request || arg->input!=p.steps[0].name)
        return {Code::Invalid,"holeSketch",i};
    if (arg->target!=owner) return {Code::Denied,"target",i};
    if (arg->direction!=-1) return {Code::Invalid,"direction",i};
    return {};
}
constexpr Command registry[]={
    {Op::Extrude,1,Product::Body,refs::Role::Profile,false,extrude},
    {Op::Circle,1,Product::Sketch,refs::Role::End,false,circle},
    {Op::Through,1,Product::ChangedBody,refs::Role::End,true,through}
};
const Command* lookup(Op op) {
    for (const auto& c:registry) if (c.op==op) return &c;
    return nullptr;
}
}
std::span<const Command> commands() { return registry; }

Offer query(const Document& d,Grant grant,Op op) {
    auto fail=[](Code c) { return Offer{{},0,{c,"capability",0,Phase::Query}}; };
    auto command=lookup(op);
    if (!command) return fail(Code::Unknown);
    if (op==Op::Through) return fail(Code::Unavailable);
    bool hole=op==Op::Circle;
    int owner=hole?grant.body:grant.sketch;
    if (!grant.caller || owner<=0 || !(hole?grant.editBody:grant.createBody)) return fail(Code::Denied);
    if (Access::unsupported(d)) return fail(Code::Unavailable);
    try {
        d.requireDeliverableHistory();
        for (const auto& sketch:d.sketches())
            if (!sketch.constraints.empty() && !constraints::check(sketch).ok())
                return fail(Code::Unavailable);
        // A P2 snapshot may otherwise rebuild on a shallow copy during query.
        // Defer recovery to an explicit, isolated operation.
        for (const auto& f:d.featureHistory().list)
            if (f.kind==FeatureKind::SketchForm && !f.form && f.operation!=FeatureOp::Merge && !f.evolution)
                return fail(Code::Unavailable);
        if (hole) {
            const auto& b=d.get(owner);
            if (!b.visible || b.solid.isMesh()) return fail(Code::Unavailable);
        } else if (d.sketch(owner).support.faceBound()) return fail(Code::Unavailable);
        refs::Snapshot view(d);
        auto target=hole?refs::Target::Plane:refs::Target::Region;
        auto hits=view.hits(target,owner,command->reads);
        if (hits.size()!=1) return fail(Code::Source);
        auto ref=view.capture(d,{target,command->reads,refs::Quantity::Single,1},hits);
        auto base=Access::baseline(d);
        auto ticket=std::make_shared<Ticket>(Ticket{grant,base,op,owner,std::move(ref),{}});
        ticket->self=ticket;
        return {ticket,owner,{},base,command->reads};
    } catch (const std::bad_alloc&) { return fail(Code::Allocation); }
      catch (const std::exception&) { return fail(Code::Unavailable); }
}

// ABI-local storage estimate plus string bytes. The proof is an opaque handle.
size_t planBytes(const Plan& p) {
    size_t total=sizeof(Plan);
    if (p.steps.size()>2) return maxPlanBytes+1;
    for (const auto& s:p.steps) {
        auto link=std::get_if<Through>(&s.args);
        if (s.name.size()>maxPlanBytes || (link && link->input.size()>maxPlanBytes)) return maxPlanBytes+1;
        total+=sizeof(Step)+s.name.size()+(link?link->input.size():0);
    }
    return total;
}
Error validate(const Document& d,Grant grant,const Offer& q,const Plan& p) {
    if (!q.ticket.use_count() || !sameHandle(q.ticket,p.ticket) ||
        !sameHandle(q.ticket,q.ticket->self.lock()) || grant!=q.ticket->grant) return {Code::Denied,"grant"};
    auto& ticket=*q.ticket;
    if (q.owner!=ticket.owner || q.base!=ticket.base || q.role!=lookup(ticket.op)->reads ||
        q.version!=1 || q.unit!=Unit::Millimetres || q.error) return {Code::Denied,"snapshot"};
    if (ticket.base!=Access::baseline(d)) return {Code::Stale,"baseline"};
    if (p.protocol!=1) return {Code::Version,"protocol"};
    if (!p.request || p.unit!=Unit::Millimetres) return {Code::Invalid,"request/unit"};
    if (planBytes(p)>maxPlanBytes) return {Code::Limit,"bytes"};
    if (p.steps.size()!=(ticket.op==Op::Extrude?1u:2u)) return {Code::Invalid,"steps"};
    for (size_t i=0;i<p.steps.size();++i) {
        const auto& s=p.steps[i];
        auto cmd=lookup(s.op);
        if (!cmd) return {Code::Unknown,"command",i};
        if (s.version!=cmd->version) return {Code::Version,"command",i};
        if (s.op!=(i?Op::Through:ticket.op)) return {Code::Invalid,"order",i};
        if (s.name.empty() || (i && s.name==p.steps[0].name) ||
            !std::ranges::all_of(s.name,[](unsigned char c) {
                return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_';
            })) return {Code::Invalid,"name",i};
        if (auto error=cmd->check(p,i,ticket.owner)) return error;
    }
    return {};
}
bool verifyCaps(const Document& d,int body) {
    refs::Snapshot view(d);
    for (auto role:{refs::Role::Start,refs::Role::End}) {
        auto hits=view.hits(refs::Target::Plane,body,role);
        if (hits.size()!=1) return false;
        auto ref=view.capture(d,{refs::Target::Plane,role,refs::Quantity::Single,1},hits);
        if (view.resolve(d,ref).verdict!=refs::Verdict::Unique) return false;
    }
    return true;
}
Selection resolve(const Document& d,Grant grant,const Proof& proof) {
    if (!proof || !proof.use_count() || !sameHandle(proof,proof->self.lock()) ||
        grant!=proof->grant) return {{Code::Denied,"grant"},0};
    if (Access::baseline(d)!=proof->base) return {{Code::Stale,"baseline"},0};
    auto result=refs::Snapshot(d).resolve(d,proof->source);
    if (result.verdict!=refs::Verdict::Unique || result.indices.size()!=1 ||
        result.owners.size()!=1 || result.owners.front()!=proof->owner)
        return {{Code::Source,"reference"},0};
    return {{},result.indices.front()};
}
}
