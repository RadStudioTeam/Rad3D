// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "transaction.hpp"
#include <algorithm>
#include <thread>

namespace rad3d::tx {
Document Access::working(const Document& d) {
    // Omit live history. The extrusion reads existing shapes but only builds
    // a new solid. A boolean must first isolate its affected operand.
    Document w;
    w.identity=d.identity;
    w.rev=d.rev;
    w.nextId=d.nextId;
    w.serial=d.serial;
    w.elementWatermark=d.elementWatermark;
    w.featureWatermark=d.featureWatermark;
    w.drawings=d.drawings;
    w.current=d.current;
    w.features=d.features;
    return w;
}
Offer Engine::offer(Op op) const {
    std::lock_guard lock(gate);
    if (closed) return {{},0,{Code::Closed,"session",0,Phase::Query}};
    return query(live,grant,op);
}
bool Engine::active() const {
    std::lock_guard lock(gate);
    return pending || queued;
}
Id Engine::notifications() const {
    std::lock_guard lock(gate);
    return published;
}
Confirmation Engine::confirm(const Handle& h,Fault fault) {
    std::lock_guard lock(gate);
    auto fail=[](Code code,std::string_view slot) {
        return Confirmation{{code,slot,0,Phase::Publish},{}};
    };
    if (closed) return fail(Code::Closed,"session");
    if (!h) return fail(Code::Stale,"handle");
    try {
        for (const auto& entry:receipts) {
            if (sameHandle(entry.handle,h) && entry.caller==grant.caller && entry.session==live.scope().session)
                return {{},entry.receipt};
        }
        if (!pending || !sameHandle(pending->diff,h)) return fail(Code::Stale,"handle");
        auto begin=Time::now();
        auto next=std::move(pending);
        const auto& plan=next->plan;
        if (auto error=validate(live,grant,next->offer,plan)) return fail(error.code,error.slot);
        live.requireDeliverableHistory();
        next->work.requireDeliverableHistory();
        if (auto source=resolve(live,grant,plan.ticket);source.error) return fail(Code::Source,"reference");
        const auto& w=next->work;
        if (w.documentId()!=live.documentId() || w.nextBodyId()<live.nextBodyId() ||
            w.nextSketchId()<live.nextSketchId() || w.featureFloor()<=live.featureFloor() ||
            w.elementFloor()<live.elementFloor() || w.featureHistory().list.size()!=live.featureHistory().list.size()+1 ||
            w.featureHistory().list.back().id!=next->feature ||
            w.featureHistory().list.back().resultBodyId!=next->body)
            return fail(Code::Conflict,"closure");
        const auto historyStart=Time::now();
        size_t bytes=Access::bytes(live);
        if (fault==Fault::History) throw std::bad_alloc{};
        if (!Access::reserve(live,bytes)) return fail(Code::History,"undo");
        next->usage.history=Time::now()-historyStart;
        auto base=live.scope();
        auto receipt=std::make_shared<const Receipt>(Receipt{plan.request,base.revision,base.revision+1,
            next->body,next->feature,next->sketch,plan.steps.back().name,
            next->sketch?plan.steps.front().name:"",bytes});
        if (fault==Fault::BeforePublish) throw std::bad_alloc{};
        last=next->usage;
        auto lastPreview=last.elapsed;
        last.elapsed+=Time::now()-begin;
        if (last.peak>limits.bytes) return fail(Code::Limit,"memory");
        if (last.elapsed>limits.duration) {
            next.reset();
            last.elapsed=lastPreview+(Time::now()-begin);
            last.overrun=last.elapsed-limits.duration;
            return fail(Code::Timeout,"time");
        }
        // All validation and allocation complete. No callbacks or throwing
        // operations between swapping the state and recording consumption.
        Access::publish(live,std::move(next->work),bytes);
        receipts[published%receipts.size()]={next->diff,receipt,base.session,grant.caller};
        ++published;
        return {{},std::move(receipt)};
    } catch (const std::bad_alloc&) { return fail(Code::Allocation,"publish"); }
      catch (const std::exception&) { return fail(Code::Conflict,"baseline"); }
}
void Engine::cancel(const Handle& h) {
    std::lock_guard lock(gate);
    if (pending && sameHandle(pending->diff,h)) pending.reset();
}
Engine::Engine(Document& d,Grant g,Limits lim): live(d),grant(g),limits(lim) {
    grant.issuer=std::make_shared<const int>(0);
    limits.bytes=std::min(limits.bytes,Limits{}.bytes);
    limits.duration=std::min(limits.duration,Limits{}.duration);
}
void Engine::discard() {
    pending.reset();
    if (queued) queued->stop();
    queued.reset();
    runningPlan.reset();
}
void Engine::invalidate() {
    std::lock_guard lock(gate);
    discard();
    receipts={};
    if (++grant.edit==0) closed=true;
}
void Engine::authorize(Grant updated) {
    std::lock_guard lock(gate);
    discard();
    updated.generation=grant.generation+1;
    updated.edit=grant.edit;
    updated.issuer=grant.issuer;
    if (!updated.generation) closed=true;
    grant=updated;
    receipts={};
}
void Engine::close() {
    std::lock_guard lock(gate);
    closed=true;
    discard();
    receipts={};
}
Usage Engine::usage() const {
    std::lock_guard lock(gate);
    return last;
}
namespace {
size_t footprint(const Document& d) {
    size_t n=Access::bytes(d)+sizeof(Document);
    const auto& recipe=d.featureHistory();
    for (const auto& b:recipe.baseBodies) n+=sizeof(Body)+b.solid.estimatedBytes();
    auto sketches=[&](const Document::Sketches& drawings) {
        for (const auto& s:drawings) {
            n+=sizeof(Sketch)+s.constraints.size()*sizeof(Constraint);
            for (const auto& profile:s.profiles) {
                n+=sizeof(Profile)+profile.chain.size()*sizeof(Segment);
                for (const auto& segment:profile.chain)
                    n+=(segment.spline.size()+segment.splineHandles.size())*sizeof(UV);
            }
        }
    };
    sketches(d.sketches());
    sketches(recipe.baseSketches);
    for (const auto& f:recipe.list) {
        n+=sizeof(Feature)+f.name.size()*sizeof(wchar_t)+f.error.size()+
            (f.tool.elements.size()+f.regions.size()+f.cell.size()+f.outputBodies.size())*sizeof(int)+
            f.edgeRefs.size()*sizeof(EdgeReference);
        for (const auto& binding:f.selection) {
            auto& w=binding.evidence;
            n+=sizeof(binding)+(w.adjacent.size()+w.holes.size())*sizeof(Id)+
                (w.border.size()+binding.origin.incident.size())*sizeof(refs::Origin);
        }
    }
    return n;
}
}
Error Meter::check(const Candidate& c,size_t step) {
    // Charge input, working state, staging copies, topology tables, plan and
    // intermediate history. This is a conservative model, not allocator RSS.
    // One meter belongs to one private work document. All modeling steps
    // advance its revision. Check time and limits even on unchanged payloads.
    if (measuredRevision!=c.work.revision()) {
        const auto bytes=footprint(c.work);
        usage.peak=std::max(usage.peak,base+4*bytes+c.work.historyBytes());
        measuredRevision=c.work.revision();
    }
    usage.elapsed=Time::now()-start;
    if (stopped) return {Code::Cancelled,"cancelled",step,Phase::Preview};
    if (usage.peak>limit.bytes) return {Code::Limit,"memory",step,Phase::Preview};
    if (usage.elapsed>limit.duration) {
        usage.overrun=usage.elapsed-limit.duration;
        return {Code::Timeout,"time",step,Phase::Preview};
    }
    return {};
}
void Task::stop() noexcept {
    meter.stopped=true;
    std::lock_guard lock(gate);
    data.reset();
    if (!running) {
        done=true;
        error={Code::Cancelled,"cancelled",0,Phase::Preview};
    }
}
void Task::run() noexcept {
    std::unique_ptr<Candidate> local;
    {
        std::lock_guard lock(gate);
        if (done || running || !data) return;
        running=true;
        local=std::move(data);
    }
    Error result;
    try {
        std::lock_guard serial(*lane);
        result=meter.check(*local,0);
        if (!result) {
            if (fault==Fault::Allocate) throw std::bad_alloc{};
            if (fault==Fault::Pause) {
                waiting=true;
                while (!meter.stopped && Time::now()-meter.start<meter.limit.duration)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                waiting=false;
            }
            if (!(result=meter.check(*local,0))) result=execute(*local,selection,fault,meter);
            if (fault==Fault::Slow) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if (auto cap=meter.check(*local,local->plan.steps.size()-1)) result=cap;
        }
    } catch (const std::bad_alloc&) {
        result={Code::Allocation,"candidate",0,Phase::Preview};
    } catch (...) {
        result={Code::Geometry,"model",0,Phase::Preview};
    }
    std::lock_guard lock(gate);
    if (meter.stopped) result={Code::Cancelled,"cancelled",0,Phase::Preview};
    if (!result) {
        local->usage=meter.usage;
        data=std::move(local);
    } else {
        local.reset();
        meter.usage.elapsed=Time::now()-meter.start;
        if (meter.usage.elapsed>meter.limit.duration)
            meter.usage.overrun=meter.usage.elapsed-meter.limit.duration;
    }
    error=result;
    running=false;
    done=true;
}
Launch Engine::start(const Offer& q,const Plan& plan,Fault fault) {
    std::lock_guard lock(gate);
    auto fail=[](Code code,std::string_view slot) { return Launch{{{code,slot},{}},{}}; };
    if (closed) return fail(Code::Closed,"session");
    try {
        auto begin=Time::now();
        if (auto error=validate(live,grant,q,plan)) {
            discard();
            return {{error,{}},{}};
        }
        if ((pending || queued) && plan.request==high) {
            if (pending && plan==pending->plan) return {{{},pending->diff},{}};
            if (runningPlan && plan==*runningPlan) return fail(Code::Busy,"running");
            discard();
            return fail(Code::Conflict,"request");
        }
        if (plan.request<=high) return fail(Code::Stale,"request");
        high=plan.request;
        discard();
        auto task=std::make_shared<Task>();
        task->lane=lane;
        task->meter.start=begin;
        task->meter.limit=limits;
        task->meter.base=2*footprint(live)+2*planBytes(plan)+sizeof(Candidate)+sizeof(Diff)+sizeof(Receipt);
        if (task->meter.base>limits.bytes) return fail(Code::Limit,"memory");
        auto source=resolve(live,grant,q.ticket);
        if (source.error) return {{source.error,{}},{}};
        task->selection=source.index;
        task->fault=fault;
        task->data=std::make_unique<Candidate>(Candidate{Access::working(live),plan,q,{}});
        if (auto error=task->meter.check(*task->data,0)) return {{error,{}},{}};
        if (plan.steps.front().op==Op::Circle) {
            Access::isolate(task->data->work,q.owner);
            task->meter.measuredRevision.reset();
        }
        runningPlan=plan;
        queued=task;
        return {{},task};
    } catch (const std::bad_alloc&) { discard(); return fail(Code::Allocation,"candidate"); }
      catch (...) { discard(); return fail(Code::Geometry,"model"); }
}
Preview Engine::collect(const std::shared_ptr<Task>& task) {
    std::lock_guard lock(gate);
    if (closed || !sameHandle(task,queued)) return {{Code::Stale,"task"},{}};
    std::lock_guard work(task->gate);
    if (!task->done || (task->scheduled && !task->polled && !task->error)) return {{Code::Busy,"task"},{}};
    queued.reset();
    runningPlan.reset();
    last=task->meter.usage;
    if (task->error) return {task->error,{}};
    auto candidate=std::move(task->data);
    try {
        if (auto error=validate(live,grant,candidate->offer,candidate->plan)) return {error,{}};
        pending=std::move(candidate);
        return {{},pending->diff};
    } catch (const std::bad_alloc&) { return {{Code::Allocation,"result"},{}}; }
}
Preview Engine::preview(const Offer& q,const Plan& plan,Fault fault) {
    auto launch=start(q,plan,fault);
    if (!launch.task) return launch.result;
    launch.task->run();
    return collect(launch.task);
}
}
