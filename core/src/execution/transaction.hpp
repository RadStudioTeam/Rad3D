// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include "plan.hpp"
#include <array>
#include <mutex>
#include <atomic>
#include <chrono>

namespace rad3d { class PreviewJob; }
namespace rad3d::tx {
// Internal per-thread route evidence for ABI equivalence tests.
std::optional<Code> lastFormTransaction();
enum class Fault { None, Prefix, DuringCut, AfterModel, History, BeforePublish, Slow, Allocate, Pause };
struct Diff {
    Id request;
    int reads;
    bool addsBody;
    double volume;
    std::array<double,3> dimensions;
    Point start,end;
    size_t bytes;
    bool visible;
    Unit unit=Unit::Millimetres;
    int historySteps=1;
    double beforeVolume=0,diameter=0;
    bool addsSketch=false;
};
using Handle=std::shared_ptr<const Diff>;
struct Preview {
    Error error;
    Handle diff;
};
struct Receipt {
    Id request,before,after;
    int body,feature,sketch;
    std::string bodyName,sketchName;
    size_t undoBytes;
};
using Result=std::shared_ptr<const Receipt>;
struct Confirmation {
    Error error;
    Result receipt;
};
using Time=std::chrono::steady_clock;
struct Limits {
    size_t bytes=64u*1024*1024;
    std::chrono::nanoseconds duration=std::chrono::milliseconds(2500);
};
struct Usage {
    size_t peak=0;
    std::chrono::nanoseconds elapsed{},overrun{},history{};
};
struct Candidate {
    Document work;
    Plan plan;
    Offer offer;
    Handle diff;
    int body=0,feature=0,sketch=0;
    Usage usage{};
};
struct Meter {
    Limits limit;
    Usage usage;
    Time::time_point start;
    std::atomic<bool> stopped{false};
    size_t base=0;
    std::optional<Id> measuredRevision;
    Error check(const Candidate&,size_t step);
};
Error execute(Candidate&,int selection,Fault,Meter&);

class Task : public std::enable_shared_from_this<Task> {
public:
    void run() noexcept;
    void stop() noexcept;
    bool paused() const { return waiting.load(); }
private:
    friend class Engine;
    friend struct Dispatch;
    bool scheduled=false,polled=false;
    std::mutex gate;
    std::shared_ptr<std::mutex> lane;
    Meter meter{};
    int selection=0;
    Fault fault{};
    std::unique_ptr<Candidate> data;
    Error error{};
    bool running=false,done=false;
    std::atomic<bool> waiting{false};
};
#ifndef __ANDROID__
Id dispatch(PreviewJob&,const std::shared_ptr<Task>&,Id revision);
#endif
struct Launch {
    Preview result;
    std::shared_ptr<Task> task;
};

// The host owns the document and serializes non-transactional edits with
// engine access. Handles retain value-only measurements, never a Document.
class Engine {
public:
    Engine(Document&,Grant,Limits={});
    ~Engine() { close(); }
    Launch start(const Offer&,const Plan&,Fault=Fault::None);
    Preview collect(const std::shared_ptr<Task>&);
    void invalidate();
    void authorize(Grant);
    void close();
    Usage usage() const;
    Offer offer(Op op) const;
    Preview preview(const Offer&,const Plan&,Fault=Fault::None);
    void cancel(const Handle&);
    bool active() const;
    Confirmation confirm(const Handle&,Fault=Fault::None);
    Id notifications() const;
private:
    mutable std::mutex gate;
    Document& live;
    Grant grant;
    Limits limits;
    Usage last{};
    bool closed=false;
    std::shared_ptr<std::mutex> lane=std::make_shared<std::mutex>();
    std::shared_ptr<Task> queued;
    std::optional<Plan> runningPlan;
    void discard();
    Id high=0,published=0;
    struct Entry { Handle handle; Result receipt; Id session=0,caller=0; };
    std::array<Entry,64> receipts{};
    std::unique_ptr<Candidate> pending;
};
}
