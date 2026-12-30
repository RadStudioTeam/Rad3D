// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// S5 background preview executor tests.
//
// Statistics contract exercised below (see core/src/execution/preview_job.cpp):
//   submittedCount - one per submit().
//   completedCount - one per Work invocation that returned (normally or by
//                    throwing; a thrown Work still yields an error outcome).
//   discardedCount - one per completed Work whose result was never handed out
//                    by poll(): superseded/cancelled completions, unpolled
//                    outcomes invalidated by submit()/cancel(), and unpolled
//                    outcomes dropped by the destructor. Requests dropped while
//                    still pending never ran and are counted in neither.
//   At quiescence: completed == (poll() returning true) + discarded.
//
// Every wait for a cross-thread event is bounded by kTimeout (3 s) so a broken
// implementation fails the suite instead of hanging it. Work functions use
// gates/events rather than sleeps to order themselves; the only fixed sleeps
// are safety timeouts inside work lambdas and the 80 ms join-unwind check.

#include <rad3d/execution.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace rad3d;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr milliseconds kTimeout{3000};
constexpr milliseconds kSlowWork{5000}; // safety net inside gated work lambdas

int passes = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("preview check failed: " + what);
    ++passes;
    std::cout << "PASS " << what << std::endl;
}

// One-shot, thread-safe event used to order the test thread and work lambdas.
class Event {
public:
    void signal() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            set_ = true;
        }
        cv_.notify_all();
    }
    bool wait(milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return set_; });
    }
    bool isSet() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return set_;
    }
private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool set_ = false;
};

// A manually released gate that a work lambda can block on.
//   waitForOpen: ignores stop_token; used to hold a running request open until
//                the test thread releases it, regardless of logical cancel.
//   waitOrStop:  returns as soon as the gate opens or the token is stopped;
//                used where a work must react promptly to cancel()/destructor.
class Gate {
public:
    void release() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            open_ = true;
        }
        cv_.notify_all();
    }
    bool waitForOpen(milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return open_; });
    }
    bool waitOrStop(std::stop_token token, milliseconds timeout) {
        // Synchronize notification with the predicate-to-wait transition.
        // Register before locking: an already stopped token invokes it inline.
        std::stop_callback wake(token, [this] {
            std::lock_guard<std::mutex> guard(mutex_);
            cv_.notify_all();
        });
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return open_ || token.stop_requested(); });
    }
private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool open_ = false;
};

// Lets a work lambda publish its stop_token so the test thread can inspect the
// exact token that was handed to that request (std::stop_token is thread-safe).
class TokenProbe {
public:
    void publish(std::stop_token token) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token_ = token;
        }
        started_.signal();
    }
    std::stop_token get() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return token_ ? *token_ : std::stop_token{};
    }
    bool waitStarted(milliseconds timeout) { return started_.wait(timeout); }
private:
    mutable std::mutex mutex_;
    std::optional<std::stop_token> token_;
    Event started_;
};

// A successful candidate preview: one body named after the request id.
PreviewResult previewDoc(int id) {
    PreviewResult result;
    Document document;
    document.add(L"preview-" + std::to_wstring(id), Solid::box(10, 10, 10));
    result.document = std::move(document);
    result.resultId = id;
    return result;
}

bool hasPreviewBody(const PreviewResult& result, int id) {
    if (!result.document) return false;
    const auto& bodies = result.document->bodies();
    return bodies.size() == 1 && bodies.front().name == L"preview-" + std::to_wstring(id);
}

// 1) Basic submit/wait/poll, payload pass-through, poll-once, busy.
void basicSubmit() {
    PreviewJob job;
    check(!job.busy(), "preview basic: a fresh job is idle");
    check(job.submittedCount() == 0 && job.completedCount() == 0 && job.discardedCount() == 0,
          "preview basic: all counters start at zero");

    const auto seq = job.submit(7, [](std::stop_token) { return previewDoc(42); });
    check(seq == 1, "preview basic: first sequence number is 1");
    job.wait();
    check(job.busy(), "preview basic: an unpolled valid outcome keeps busy true");
    check(job.submittedCount() == 1 && job.completedCount() == 1 && job.discardedCount() == 0,
          "preview basic: one submit and one completed work, nothing discarded yet");

    PreviewOutcome out;
    check(job.poll(out), "preview basic: poll returns the completed outcome");
    check(out.sequence == seq && out.revision == 7,
          "preview basic: outcome carries the submitted sequence and revision");
    check(out.result.ok() && out.result.resultId == 42 && out.result.error.empty(),
          "preview basic: ok flag, resultId and empty error pass through unchanged");
    check(hasPreviewBody(out.result, 42) && out.result.document->get(1).name == L"preview-42",
          "preview basic: candidate document contains the work's body");
    const auto& body = out.result.document->get(1);
    check(body.solid.metrics().solid_count == 1 && std::abs(body.solid.metrics().volume_mm3 - 1000.0) < 1e-6,
          "preview basic: candidate document carries the work's geometry (10 mm cube)");

    PreviewOutcome again;
    check(!job.poll(again) && again.sequence == 0,
          "preview basic: a second poll returns false and leaves its output untouched");
    check(!job.busy(), "preview basic: job is idle once the outcome has been polled");
    check(job.completedCount() == 1 && job.discardedCount() == 0,
          "preview basic: a published result is not counted as discarded");
}

// 1b) A completed but unpolled outcome is invalidated by the next submit.
void supersededUnpolledOutcome() {
    PreviewJob job;
    const auto first = job.submit(1, [](std::stop_token) { return previewDoc(1); });
    job.wait();
    check(job.busy() && job.completedCount() == 1 && job.discardedCount() == 0,
          "preview supersede: completed unpolled outcome is busy and not discarded yet");

    const auto second = job.submit(2, [](std::stop_token) { return previewDoc(2); });
    check(second == first + 1, "preview supersede: second submit gets the next sequence");
    check(job.discardedCount() == 1,
          "preview supersede: submit invalidates the unpolled outcome and counts it discarded");
    job.wait();
    PreviewOutcome out;
    check(job.poll(out), "preview supersede: the new outcome is pollable");
    check(out.sequence == second && out.revision == 2 && out.result.resultId == 2 && hasPreviewBody(out.result, 2),
          "preview supersede: only the newest request is returned");
    check(!job.poll(out), "preview supersede: the superseded outcome can never be polled afterwards");
    check(job.submittedCount() == 2 && job.completedCount() == 2 && job.discardedCount() == 1,
          "preview supersede: counters show two executed works, one published and one discarded");
    check(!job.busy(), "preview supersede: idle after polling the newest outcome");
}

// 2) Latest-wins: stop the running request, coalesce pending requests, publish
//    only the newest one. Gates (not sleeps) make superseding deterministic.
void latestWinsCoalescing() {
    PreviewJob job;
    Gate gate1, gate2;
    TokenProbe probe1, probe2;
    Event seq1Returned;
    std::atomic<bool> seq1StopSeen{false};
    std::atomic<bool> seq3Ran{false};

    const auto seq1 = job.submit(10, [&](std::stop_token token) {
        probe1.publish(token);
        gate1.waitOrStop(token, kSlowWork);
        seq1StopSeen.store(token.stop_requested(), std::memory_order_release);
        seq1Returned.signal();
        return previewDoc(1);
    });
    check(seq1 == 1, "preview latest-wins: first sequence starts at 1");
    check(probe1.waitStarted(kTimeout), "preview latest-wins: slow first work started");
    check(!probe1.get().stop_requested(), "preview latest-wins: a fresh running work is not stop-requested");
    check(job.busy(), "preview latest-wins: busy while first work runs");

    // submit() must not wait for the gated first work. It cancels it logically
    // and queues the new request behind it.
    const auto seq2 = job.submit(11, [&](std::stop_token token) {
        probe2.publish(token);
        gate2.waitForOpen(kSlowWork); // deliberately ignores stop: test controls overlap
        return previewDoc(2);
    });
    check(seq2 == 2, "preview latest-wins: second submit returns sequence 2 while the old work is still running");
    check(probe1.get().stop_requested(),
          "preview latest-wins: the superseded running token is stop_requested immediately");
    check(probe2.waitStarted(kTimeout), "preview latest-wins: the pending work starts once the superseded work returns");
    check(seq1Returned.isSet() && seq1StopSeen.load(std::memory_order_acquire),
          "preview latest-wins: superseded work returned after observing its stop_token");
    PreviewOutcome out;
    check(!job.poll(out), "preview latest-wins: the superseded completion is never published");

    // While seq2 is running (and ignoring stop until the gate opens), seq3 is
    // queued and then coalesced away by seq4.
    const auto seq3 = job.submit(12, [&](std::stop_token) {
        seq3Ran.store(true, std::memory_order_release);
        return previewDoc(3);
    });
    const auto seq4 = job.submit(13, [&](std::stop_token) { return previewDoc(4); });
    check(seq3 == 3 && seq4 == 4, "preview latest-wins: pending submits get increasing sequence numbers");
    check(probe2.get().stop_requested(),
          "preview latest-wins: queuing a newer request stops the currently running token immediately");
    check(!seq3Ran.load(std::memory_order_acquire),
          "preview latest-wins: the coalesced pending request has not run while the old work is still gated");

    gate2.release();
    job.wait();
    check(!seq3Ran.load(std::memory_order_acquire),
          "preview latest-wins: the coalesced pending request still never ran after wait()");
    check(job.poll(out), "preview latest-wins: the newest request yields a pollable outcome");
    check(out.sequence == seq4 && out.revision == 13 && out.result.ok() && out.result.resultId == 4 &&
          hasPreviewBody(out.result, 4),
          "preview latest-wins: only the newest sequence, revision and payload are published");
    check(!job.poll(out), "preview latest-wins: no older outcome is left behind");
    check(seq1StopSeen.load(std::memory_order_acquire),
          "preview latest-wins: the first work observed stop before returning");
    check(job.submittedCount() == 4 && job.completedCount() == 3 && job.discardedCount() == 2,
          "preview latest-wins: 4 submitted, 3 executed (1 published + 2 discarded), coalesced pending counted in neither");
    check(!job.busy(), "preview latest-wins: idle after polling the latest outcome");
}

// 3) cancel(): running work drained, queued work dropped, unpolled outcome
//    invalidated, subsequent submits keep working.
void cancelSemantics() {
    // 3a) Cancelling a running, gated work keeps busy until that work returns,
    //     then everything it produced is discarded.
    {
        PreviewJob job;
        Gate gate;
        TokenProbe probe;
        std::atomic<bool> stopSeenAtReturn{false};
        const auto seq = job.submit(20, [&](std::stop_token token) {
            probe.publish(token);
            gate.waitForOpen(kSlowWork); // keeps the request "running" across cancel()
            stopSeenAtReturn.store(token.stop_requested(), std::memory_order_release);
            return previewDoc(20);
        });
        check(seq == 1, "preview cancel: submitted work gets sequence 1");
        check(probe.waitStarted(kTimeout), "preview cancel: running work started");
        check(job.busy(), "preview cancel: busy before cancel");
        job.cancel();
        check(probe.get().stop_requested(), "preview cancel: cancel requests the running stop_token immediately");
        check(job.busy(), "preview cancel: stays busy while the cancelled work is still running");
        PreviewOutcome out;
        check(!job.poll(out), "preview cancel: no outcome is published while the cancelled work is finishing");
        gate.release();
        job.wait();
        check(stopSeenAtReturn.load(std::memory_order_acquire),
              "preview cancel: the running work had stop_requested when it returned");
        check(!job.poll(out), "preview cancel: the cancelled running completion is never published");
        check(!job.busy(), "preview cancel: idle after the cancelled work returned");
        check(job.submittedCount() == 1 && job.completedCount() == 1 && job.discardedCount() == 1,
              "preview cancel: executed-then-cancelled work counts as completed and discarded");
        job.cancel();
        check(!job.poll(out) && !job.busy() && job.discardedCount() == 1,
              "preview cancel: cancel with no work is harmless");
    }

    // 3b) A queued request is dropped by cancel() without ever executing; the
    //     running work observes its stop token; a new submit works afterwards.
    {
        PreviewJob job;
        Gate gate;
        TokenProbe probe;
        std::atomic<bool> stopSeen{false};
        std::atomic<bool> pendingRan{false};
        const auto running = job.submit(30, [&](std::stop_token token) {
            probe.publish(token);
            gate.waitForOpen(kSlowWork); // ignore stop so the queue stays pending until cancel()
            stopSeen.store(token.stop_requested(), std::memory_order_release);
            return previewDoc(30);
        });
        check(running == 1, "preview cancel-pending: running request gets sequence 1");
        check(probe.waitStarted(kTimeout), "preview cancel-pending: running work started");
        const auto queued = job.submit(31, [&](std::stop_token) {
            pendingRan.store(true, std::memory_order_release);
            return previewDoc(31);
        });
        check(queued == running + 1, "preview cancel-pending: queued request gets the next sequence");
        check(probe.get().stop_requested(), "preview cancel-pending: queuing a new request stops the running token");
        job.cancel();
        check(job.busy(), "preview cancel-pending: still busy while the stopped running work drains");
        gate.release();
        job.wait();
        check(stopSeen.load(std::memory_order_acquire) && !pendingRan.load(std::memory_order_acquire),
              "preview cancel-pending: running work stopped and the queued request never executed");
        PreviewOutcome out;
        check(!job.poll(out) && !job.busy(),
              "preview cancel-pending: cancellation publishes nothing and returns to idle");
        check(job.submittedCount() == 2 && job.completedCount() == 1 && job.discardedCount() == 1,
              "preview cancel-pending: dropped pending work counts as neither completed nor discarded");

        const auto next = job.submit(32, [](std::stop_token) { return previewDoc(32); });
        check(next == queued + 1, "preview cancel-pending: sequence continues after cancellation");
        job.wait();
        check(job.busy(), "preview cancel-pending: an unpolled post-cancel outcome keeps busy true");
        job.cancel();
        check(!job.busy(), "preview cancel-pending: cancel clears an unpolled outcome without running work");
        check(!job.poll(out), "preview cancel-pending: invalidated unpolled outcome cannot be polled");
        check(job.discardedCount() == 2 && job.completedCount() == 2,
              "preview cancel-pending: invalidated unpolled outcome increments discarded, not completed");

        const auto last = job.submit(33, [](std::stop_token) { return previewDoc(33); });
        check(last == next + 1, "preview cancel-pending: sequence keeps increasing after the second cancel");
        job.wait();
        check(job.poll(out) && out.sequence == last && out.revision == 33 && out.result.ok() &&
              out.result.resultId == 33 && hasPreviewBody(out.result, 33),
              "preview cancel-pending: submitting works normally again after cancellation");
        check(!job.poll(out) && !job.busy(),
              "preview cancel-pending: the new outcome is consumed once and the job is idle");
        check(job.submittedCount() == 4 && job.completedCount() == 3 && job.discardedCount() == 2,
              "preview cancel-pending: final counters match submitted=4 completed=3 discarded=2");
    }

    // 3c) Cancelling a stop-aware work makes wait() return promptly.
    {
        PreviewJob job;
        Gate gate;
        TokenProbe probe;
        std::atomic<bool> stopSeen{false};
        job.submit(40, [&](std::stop_token token) {
            probe.publish(token);
            gate.waitOrStop(token, kSlowWork);
            stopSeen.store(token.stop_requested(), std::memory_order_release);
            return previewDoc(40);
        });
        check(probe.waitStarted(kTimeout), "preview cancel-aware: work started");
        job.cancel();
        check(probe.get().stop_requested(), "preview cancel-aware: token stopped immediately");
        job.wait();
        PreviewOutcome out;
        check(stopSeen.load(std::memory_order_acquire) && !job.poll(out) && !job.busy(),
              "preview cancel-aware: the stop-aware work ends, publishes nothing and leaves the job idle");
        check(job.submittedCount() == 1 && job.completedCount() == 1 && job.discardedCount() == 1,
              "preview cancel-aware: one executed, cancelled and discarded work");
    }

    // 3d) Cancel racing with submit: whether the request was still pending
    //     (dropped) or already running (stopped), nothing is published, wait()
    //     drains, and the counters stay consistent.
    {
        for (int round = 0; round < 20; ++round) {
            PreviewJob job;
            std::atomic<bool> ran{false};
            job.submit(static_cast<std::uint64_t>(round), [&](std::stop_token token) {
                for (int spin = 0; spin < 200000 && !token.stop_requested(); ++spin)
                    std::this_thread::yield();
                ran.store(true, std::memory_order_release);
                return previewDoc(round);
            });
            job.cancel();
            job.wait();
            PreviewOutcome out;
            if (job.poll(out) || job.busy()) throw std::runtime_error("preview cancel-race: cancelled work published an outcome");
            const auto submitted = job.submittedCount();
            const auto completed = job.completedCount();
            const auto discarded = job.discardedCount();
            if (submitted != 1 || completed != discarded) throw std::runtime_error("preview cancel-race: counters are inconsistent");
            const auto expectedCompleted = ran.load(std::memory_order_acquire) ? std::uint64_t{1} : std::uint64_t{0};
            if (completed != expectedCompleted) throw std::runtime_error("preview cancel-race: completed count disagrees with executed work");
        }
        check(true, "preview cancel-race: 20 immediate-cancel rounds publish nothing and drain cleanly");
    }
}

// 4) A stale completion that arrives after a newer request must be dropped.
void staleCompletion() {
    PreviewJob job;
    Gate gate;
    TokenProbe probe;
    Event oldReturned;
    std::atomic<bool> oldStopSeen{false};

    const auto oldSeq = job.submit(400, [&](std::stop_token token) {
        probe.publish(token);
        gate.waitForOpen(kSlowWork); // ignores stop: completes only when released
        oldStopSeen.store(token.stop_requested(), std::memory_order_release);
        oldReturned.signal();
        return previewDoc(400);
    });
    check(oldSeq == 1, "preview stale: old request gets sequence 1");
    check(probe.waitStarted(kTimeout), "preview stale: old request is latched inside work");

    const auto newSeq = job.submit(401, [](std::stop_token) { return previewDoc(401); });
    check(newSeq == oldSeq + 1, "preview stale: new request gets the next sequence while the old work is latched");
    check(probe.get().stop_requested(), "preview stale: the latched old request was logically cancelled");
    PreviewOutcome out;
    check(!job.poll(out), "preview stale: nothing is published while the old work is still latched");
    check(job.busy(), "preview stale: busy while old work is latched and new work is pending");

    gate.release();
    job.wait();
    check(oldReturned.isSet() && oldStopSeen.load(std::memory_order_acquire),
          "preview stale: old work returned late after observing cancellation");
    check(job.poll(out), "preview stale: only the new request produces a pollable outcome");
    check(out.sequence == newSeq && out.revision == 401 && out.result.ok() && out.result.resultId == 401 &&
          hasPreviewBody(out.result, 401),
          "preview stale: the late completion from the old request never appears in poll()");
    check(!job.poll(out), "preview stale: the old outcome is still unavailable on a second poll");
    check(job.submittedCount() == 2 && job.completedCount() == 2 && job.discardedCount() == 1,
          "preview stale: old completion is executed+discarded, new one is published");
    check(!job.busy(), "preview stale: idle after polling");
}

// 4b) A rapid burst of 100 submits ends with only the newest result pollable.
void rapidSequence() {
    PreviewJob job;
    constexpr int count = 100;
    std::uint64_t lastSeq = 0;
    for (int i = 1; i <= count; ++i) {
        lastSeq = job.submit(1000 + static_cast<std::uint64_t>(i), [i](std::stop_token token) {
            for (int step = 0; step < 64; ++step) {
                if (token.stop_requested()) break;
                std::this_thread::yield();
            }
            return previewDoc(i);
        });
    }
    check(lastSeq == static_cast<std::uint64_t>(count), "preview rapid: 100 submits produce sequences 1..100");
    job.wait();
    PreviewOutcome out;
    check(job.poll(out), "preview rapid: exactly the newest request yields an outcome");
    check(out.sequence == lastSeq && out.revision == 1100 && out.result.ok() && out.result.resultId == 100 &&
          hasPreviewBody(out.result, 100),
          "preview rapid: the only polled outcome is sequence/result 100 with revision 1100");
    check(!job.poll(out), "preview rapid: no stale outcome remains after polling the newest one");
    check(!job.busy(), "preview rapid: idle after polling the newest outcome");
    check(job.submittedCount() == count, "preview rapid: submittedCount equals the number of submits");
    const auto completed = job.completedCount();
    const auto discarded = job.discardedCount();
    check(completed >= 1 && completed <= count, "preview rapid: completedCount is between 1 and 100");
    check(completed == discarded + 1, "preview rapid: completedCount equals discardedCount plus the published outcome");
}

// 5) Exceptions are converted to error outcomes and never kill the worker.
void exceptions() {
    PreviewJob job;
    PreviewOutcome out;

    const auto runtimeSeq = job.submit(1, [](std::stop_token) -> PreviewResult {
        throw std::runtime_error("preview boom");
    });
    job.wait();
    check(job.poll(out), "preview exceptions: a std::exception outcome is published");
    check(out.sequence == runtimeSeq && out.revision == 1 && !out.result.ok() &&
          out.result.error.find("preview boom") != std::string::npos && !out.result.document.has_value(),
          "preview exceptions: std::runtime_error message becomes result.error and no document is published");
    check(out.result.resultId == 0, "preview exceptions: thrown work leaves resultId at its default");

    const auto unknownSeq = job.submit(2, [](std::stop_token) -> PreviewResult {
        throw 17;
    });
    job.wait();
    check(job.poll(out) && out.sequence == unknownSeq, "preview exceptions: an unknown-exception outcome is published");
    check(!out.result.ok() && !out.result.error.empty() && !out.result.document.has_value(),
          "preview exceptions: throw int yields !ok() with a non-empty error");

    const auto emptySeq = job.submit(3, [](std::stop_token) -> PreviewResult {
        throw std::runtime_error("");
    });
    job.wait();
    check(job.poll(out) && out.sequence == emptySeq && !out.result.ok() && !out.result.error.empty(),
          "preview exceptions: an empty what() still yields a non-empty error");

    const auto goodSeq = job.submit(4, [](std::stop_token) { return previewDoc(44); });
    job.wait();
    check(job.poll(out) && out.sequence == goodSeq && out.revision == 4 && out.result.ok() &&
          out.result.resultId == 44 && hasPreviewBody(out.result, 44),
          "preview exceptions: the worker survives exceptions and serves the next submit");
    check(job.submittedCount() == 4 && job.completedCount() == 4 && job.discardedCount() == 0,
          "preview exceptions: throwing works count as executed and published, not discarded");
    check(!job.busy(), "preview exceptions: idle after polling all outcomes");
}

// 6) Destruction requests stop, joins the worker, and never hangs.
void destructorStopsWork() {
    // 6a) A stop-aware work blocked on its token is released by ~PreviewJob.
    {
        Gate gate;
        TokenProbe probe;
        std::atomic<bool> stopSeen{false};
        Event returned;
        {
            PreviewJob job;
            job.submit(61, [&](std::stop_token token) {
                probe.publish(token);
                gate.waitOrStop(token, kSlowWork);
                stopSeen.store(token.stop_requested(), std::memory_order_release);
                returned.signal();
                return previewDoc(61);
            });
            check(probe.waitStarted(kTimeout), "preview destructor: running work started");
            check(!probe.get().stop_requested(), "preview destructor: running work is not stopped while the job is alive");
        }
        check(stopSeen.load(std::memory_order_acquire),
              "preview destructor: the running work received stop_requested during destruction");
        check(returned.isSet(), "preview destructor: the stopped work returned before the destructor finished joining");
    }

    // 6b) The destructor must join, not detach: a work that takes a short time
    //     to unwind after seeing stop has to finish before ~PreviewJob returns.
    {
        Event started;
        std::atomic<bool> stopSeen{false};
        std::atomic<bool> finished{false};
        const auto begin = Clock::now();
        {
            PreviewJob job;
            job.submit(81, [&](std::stop_token token) {
                started.signal();
                while (!token.stop_requested()) std::this_thread::sleep_for(milliseconds(1));
                stopSeen.store(true, std::memory_order_release);
                std::this_thread::sleep_for(milliseconds(80));
                finished.store(true, std::memory_order_release);
                return previewDoc(81);
            });
            check(started.wait(kTimeout), "preview destructor: slow-unwind work started");
        }
        const auto elapsed = Clock::now() - begin;
        check(stopSeen.load(std::memory_order_acquire), "preview destructor: slow-unwind work observed stop");
        check(finished.load(std::memory_order_acquire),
              "preview destructor: the destructor waited until the slow-unwind work returned");
        check(elapsed >= milliseconds(60),
              "preview destructor: join did not return before the work's unwind finished");
        check(elapsed < kTimeout, "preview destructor: the slow-unwind join still finished within the timeout");
    }

    // 6c) Destruction while a second request is queued still stops and joins
    //     promptly; whether the queued request was dropped or had just started,
    //     no work outlives the destructor.
    {
        Gate gate;
        Event started;
        std::atomic<bool> runningStopSeen{false};
        std::atomic<int> executed{0};
        {
            PreviewJob job;
            job.submit(71, [&](std::stop_token token) {
                started.signal();
                gate.waitOrStop(token, kSlowWork);
                runningStopSeen.store(token.stop_requested(), std::memory_order_release);
                executed.fetch_add(1, std::memory_order_acq_rel);
                return previewDoc(71);
            });
            check(started.wait(kTimeout), "preview destructor: running work started before a second request is queued");
            job.submit(72, [&](std::stop_token) {
                executed.fetch_add(1, std::memory_order_acq_rel);
                return previewDoc(72);
            });
        }
        check(runningStopSeen.load(std::memory_order_acquire),
              "preview destructor: running work was stopped even with another request queued");
        const auto count = executed.load(std::memory_order_acquire);
        check(count >= 1 && count <= 2, "preview destructor: only live work ran and destructor joined it before returning");
    }
}

// 7) 300 submissions from one producer while a second thread polls concurrently.
void stress() {
    PreviewJob job;
    constexpr int count = 300;
    const auto begin = Clock::now();

    std::atomic<bool> producerDone{false};
    std::vector<PreviewOutcome> polled;
    std::thread consumer([&] {
        PreviewOutcome outcome;
        while (!producerDone.load(std::memory_order_acquire)) {
            if (job.poll(outcome)) polled.push_back(std::move(outcome));
            else std::this_thread::yield();
        }
        while (job.poll(outcome)) polled.push_back(std::move(outcome));
    });

    // Wait until the worker has actually entered the first work before the
    // rest of the burst. That guarantees real overlap (some completions get
    // superseded) instead of racing the worker thread's startup.
    Event firstStarted;
    std::uint64_t lastSeq = 0;
    for (int i = 1; i <= count; ++i) {
        lastSeq = job.submit(1000 + static_cast<std::uint64_t>(i), [i, &firstStarted](std::stop_token token) {
            if (i == 1) firstStarted.signal();
            std::uint64_t acc = static_cast<std::uint64_t>(i) * 2654435761ull;
            // Enough arithmetic that the worker overlaps the producer's burst
            // (so some completions get superseded) without a slow test.
            for (int step = 0; step < 50000; ++step) {
                if (token.stop_requested()) break;
                acc = acc * 6364136223846793005ull + 1442695040888963407ull + static_cast<std::uint64_t>(step);
            }
            volatile std::uint64_t sink = acc; // keeps the simple computation observable
            (void)sink;
            return previewDoc(i);
        });
        if (i == 1) {
            check(firstStarted.wait(kTimeout), "preview stress: the worker starts the first request inside the producer's burst");
        }
        // Still one continuous producer, but let the worker run between some
        // submits so the burst also produces superseded *completions*, not just
        // coalesced pending requests.
        if (i % 8 == 0) std::this_thread::yield();
    }
    producerDone.store(true, std::memory_order_release);
    consumer.join();
    job.wait();
    PreviewOutcome outcome;
    while (job.poll(outcome)) polled.push_back(std::move(outcome));
    const auto elapsed = Clock::now() - begin;
    const auto elapsedMs = std::chrono::duration_cast<milliseconds>(elapsed).count();

    check(elapsed < std::chrono::seconds(5), "preview stress: 300 submits with concurrent polling finish well under 5 seconds");
    check(lastSeq == static_cast<std::uint64_t>(count) && job.submittedCount() == count,
          "preview stress: sequences and submittedCount reach 300");
    check(!polled.empty(), "preview stress: the concurrent consumer observed at least one result");

    bool monotonic = true;
    bool payloads = true;
    for (std::size_t i = 0; i < polled.size(); ++i) {
        const auto& item = polled[i];
        if (i > 0 && item.sequence <= polled[i - 1].sequence) monotonic = false;
        if (item.sequence == 0 || item.sequence > lastSeq || item.revision != 1000 + item.sequence ||
            item.result.resultId != static_cast<int>(item.sequence) ||
            !hasPreviewBody(item.result, static_cast<int>(item.sequence))) {
            payloads = false;
        }
    }
    check(monotonic, "preview stress: polled sequences are strictly increasing and never repeat");
    check(payloads, "preview stress: every polled outcome keeps the revision and document of its own sequence");
    check(polled.back().sequence == lastSeq && polled.back().revision == 1000 + lastSeq &&
          polled.back().result.resultId == count && hasPreviewBody(polled.back().result, count),
          "preview stress: the last polled outcome is the newest request (seq 300, revision 1300)");
    check(!job.poll(outcome), "preview stress: no further outcome is available after draining");
    check(!job.busy(), "preview stress: idle after draining");
    const auto completed = job.completedCount();
    const auto discarded = job.discardedCount();
    check(completed >= 2 && completed <= count,
          "preview stress: at least the first and last works completed under real overlap, within 2..300");
    check(discarded <= completed && completed == discarded + static_cast<std::uint64_t>(polled.size()),
          "preview stress: completedCount equals discardedCount plus the number of polled outcomes");

    std::cout << "INFO preview stress submitted=" << job.submittedCount() << " completed=" << completed
              << " discarded=" << discarded << " polled=" << polled.size() << " elapsed_ms=" << elapsedMs
              << std::endl;
}

// 8) Revisions travel with their own request; only the newest revision is
//    returned, including 0 and the full 64-bit range.
void revisionPassthrough() {
    PreviewJob job;
    PreviewOutcome out;

    const auto first = job.submit(0, [](std::stop_token) { return previewDoc(10); });
    job.wait();
    check(job.poll(out) && out.sequence == first && out.revision == 0 && out.result.resultId == 10,
          "preview revision: a zero revision is preserved");

    const auto second = job.submit(77, [](std::stop_token) { return previewDoc(11); });
    job.wait();
    check(job.poll(out) && out.sequence == second && out.revision == 77 && out.result.resultId == 11 &&
          hasPreviewBody(out.result, 11),
          "preview revision: revision 77 is attached to its own outcome");

    Gate gate;
    TokenProbe probe;
    const auto older = job.submit(100, [&](std::stop_token token) {
        probe.publish(token);
        gate.waitForOpen(kSlowWork);
        return previewDoc(12);
    });
    check(older == second + 1, "preview revision: older in-flight revision gets the next sequence");
    check(probe.waitStarted(kTimeout), "preview revision: older revision work started");
    const auto newest = job.submit(200, [](std::stop_token) { return previewDoc(13); });
    gate.release();
    job.wait();
    check(job.poll(out) && out.sequence == newest && out.revision == 200 && out.result.resultId == 13 &&
          hasPreviewBody(out.result, 13),
          "preview revision: the newest revision replaces the in-flight older revision");
    check(!job.poll(out), "preview revision: the older revision outcome is not polled afterwards");

    const auto maximum = job.submit(std::numeric_limits<std::uint64_t>::max(),
                                    [](std::stop_token) { return previewDoc(14); });
    job.wait();
    check(job.poll(out) && out.sequence == maximum && out.revision == std::numeric_limits<std::uint64_t>::max() &&
          out.result.resultId == 14,
          "preview revision: the full 64-bit revision range is preserved");
    check(!job.busy(), "preview revision: idle at the end");
}

} // namespace

void verifyPreviewJob() {
    const auto begin = Clock::now();
    std::cout << "INFO preview scenario starting" << std::endl;

    basicSubmit();
    supersededUnpolledOutcome();
    latestWinsCoalescing();
    cancelSemantics();
    staleCompletion();
    rapidSequence();
    exceptions();
    destructorStopsWork();
    revisionPassthrough();
    stress();

    const auto elapsed = std::chrono::duration_cast<milliseconds>(Clock::now() - begin).count();
    std::cout << "INFO preview checks=" << passes << " elapsed_ms=" << elapsed << std::endl;
    std::cout << "preview PASS count=" << passes << std::endl;
}
