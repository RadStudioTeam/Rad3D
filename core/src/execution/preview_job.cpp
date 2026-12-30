// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/execution.hpp>
#include "transaction.hpp"

#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace rad3d {
struct tx::Dispatch {
    static Id submit(PreviewJob&,const std::shared_ptr<Task>&,Id);
    static void accept(Task& t) {
        std::lock_guard lock(t.gate);
        t.polled=true;
    }
};
namespace {

PreviewResult failed(std::string message) {
    PreviewResult result;
    result.error = std::move(message);
    return result;
}

// Runs one work item and converts every exception into a failed PreviewResult.
// The worker thread itself never sees an exception escape from here.
PreviewResult execute(const PreviewJob::Work& work, std::stop_token token) {
    try {
        return work(std::move(token));
    } catch (const std::exception& error) {
        const char* text = error.what();
        return failed(text != nullptr && *text != '\0' ? text : "preview work threw std::exception");
    } catch (...) {
        return failed("preview work threw an unknown exception");
    }
}

} // namespace

// Concurrency model
// -----------------
// One worker thread, one mutex. A request is pending (queued, not started),
// running (its Work is executing), or completed. Completed results live in
// `outcome` only while they are still the latest valid request.
//
// Counters (all guarded by `mutex`, so every getter is consistent):
//   submitted  - every submit() call.
//   completed  - every Work invocation that returned (normally or by throwing,
//                since a thrown work still produces a published error outcome).
//   discarded  - every completed Work whose result was NOT handed out by poll():
//                superseded/cancelled completions, an unpolled outcome
//                invalidated by submit()/cancel(), and an unpolled outcome
//                dropped by the destructor.
// A request dropped while still pending (coalesced by a newer submit, cancel()
// or shutdown) never executed, so it is neither completed nor discarded.
// At quiescence: completed == times poll() returned true + discarded.
struct PreviewJob::Impl {
    struct Request {
        std::uint64_t sequence = 0;
        std::uint64_t revision = 0;
        Work work;
        std::stop_source stopSource;
    };

    mutable std::mutex mutex;
    std::condition_variable changed;
    std::thread worker; // started in the constructor body, once everything else exists

    std::optional<Request> pending; // newest request that has not started yet
    std::optional<Request> running; // request whose Work currently executes
    std::optional<PreviewOutcome> outcome; // completed, still-valid result awaiting poll

    std::uint64_t nextSequence = 0;
    std::uint64_t latestSequence = 0; // 0 means "no valid request" (idle or cancelled)
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t discarded = 0;
    bool shutdown = false;
    // The reservation outlives the work lambda, from enqueue through poll.
    std::shared_ptr<tx::Task> reservation;
    void stopReservation() {
        if (reservation) reservation->stop();
        reservation.reset();
    }

    Impl() {
        worker = std::thread([this] { run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            shutdown = true;
            stopReservation();
            // A pending request is dropped before it ever executes; a running
            // one is asked to stop and the worker keeps `running` alive until
            // its Work returns.
            if (pending) {
                pending->stopSource.request_stop();
                pending.reset();
            }
            if (running) running->stopSource.request_stop();
            if (outcome) {
                outcome.reset();
                ++discarded;
            }
            changed.notify_all();
        }
        // Never hold `mutex` while joining: the worker needs it to finish.
        if (worker.joinable()) worker.join();
    }

    void run() {
        std::unique_lock<std::mutex> lock(mutex);
        for (;;) {
            changed.wait(lock, [this] { return shutdown || pending.has_value(); });
            if (shutdown) return;

            running = std::move(pending);
            pending.reset();
            // Copy what the work call needs, then release the lock for the
            // whole (possibly expensive) execution. `running` stays in place so
            // submit()/cancel() can reach its stop_source.
            Work work = std::move(running->work);
            const std::uint64_t sequence = running->sequence;
            std::stop_token token = running->stopSource.get_token();
            lock.unlock();

            PreviewResult result = execute(work, std::move(token));

            lock.lock();
            ++completed;
            const bool stale = shutdown || running->stopSource.stop_requested() ||
                               sequence != latestSequence;
            if (stale) {
                ++discarded;
            } else {
                PreviewOutcome fresh;
                fresh.sequence = sequence;
                fresh.revision = running->revision;
                fresh.result = std::move(result);
                outcome = std::move(fresh);
            }
            running.reset();
            // notify_all (not notify_one): wait() callers share this condition
            // variable with the worker, and a notify_one could wake a waiter
            // whose predicate is still false while the worker stays asleep.
            changed.notify_all();
        }
    }

    std::uint64_t submit(std::uint64_t revision, Work work,std::shared_ptr<tx::Task> task={}) {
        std::lock_guard<std::mutex> lock(mutex);
        stopReservation();
        reservation=std::move(task);
        const std::uint64_t sequence = ++nextSequence;
        ++submitted;

        // Latest-wins coalescing: a queued request is dropped before it runs.
        if (pending) {
            pending->stopSource.request_stop();
            pending.reset();
        }
        // A running request is only logically cancelled; the worker runs the
        // new request as soon as the old Work returns. submit() never waits.
        if (running) running->stopSource.request_stop();
        // A completed but unpolled outcome is superseded and may never surface.
        if (outcome) {
            outcome.reset();
            ++discarded;
        }

        Request request;
        request.sequence = sequence;
        request.revision = revision;
        request.work = std::move(work);
        pending = std::move(request);
        latestSequence = sequence;
        changed.notify_all();
        return sequence;
    }

    void cancel() {
        std::lock_guard<std::mutex> lock(mutex);
        stopReservation();
        if (pending) {
            pending->stopSource.request_stop();
            pending.reset();
        }
        if (running) running->stopSource.request_stop();
        if (outcome) {
            outcome.reset();
            ++discarded;
        }
        // 0 can never be a submitted sequence, so every in-flight or late
        // completion is stale until the next submit() installs a fresh latest.
        latestSequence = 0;
        changed.notify_all();
    }

    bool poll(PreviewOutcome& out) {
        std::lock_guard<std::mutex> lock(mutex);
        if (outcome && latestSequence != 0 && outcome->sequence == latestSequence) {
            if (reservation) tx::Dispatch::accept(*reservation);
            reservation.reset();
            out = std::move(*outcome);
            outcome.reset();
            return true;
        }
        // Defensive: an outcome for an older sequence is dropped, never exposed.
        if (outcome) {
            outcome.reset();
            ++discarded;
        }
        return false;
    }

    bool busy() const {
        std::lock_guard<std::mutex> lock(mutex);
        return pending.has_value() || running.has_value() || outcome.has_value();
    }

    void wait() {
        std::unique_lock<std::mutex> lock(mutex);
        // Re-evaluated on every wake-up, so requests submitted while waiting
        // are also drained before this returns.
        changed.wait(lock, [this] { return !pending.has_value() && !running.has_value(); });
    }

    std::uint64_t submittedCount() const {
        std::lock_guard<std::mutex> lock(mutex);
        return submitted;
    }
    std::uint64_t completedCount() const {
        std::lock_guard<std::mutex> lock(mutex);
        return completed;
    }
    std::uint64_t discardedCount() const {
        std::lock_guard<std::mutex> lock(mutex);
        return discarded;
    }
};

tx::Id tx::Dispatch::submit(PreviewJob& job,const std::shared_ptr<Task>& task,Id revision) {
    if (!task || !task.use_count() || !sameHandle(task,task->weak_from_this().lock()))
        throw std::invalid_argument("Missing transaction task");
    {
        std::lock_guard lock(task->gate);
        if (task->scheduled || task->done || task->running)
            throw std::invalid_argument("Task already submitted");
        task->scheduled=true;
    }
    try {
        return job.impl->submit(revision,[task](std::stop_token) {
            task->run();
            return PreviewResult{};
        },task);
    } catch (...) {
        task->stop();
        throw;
    }
}

tx::Id tx::dispatch(PreviewJob& job,const std::shared_ptr<Task>& task,Id revision) {
    return Dispatch::submit(job,task,revision);
}

PreviewJob::PreviewJob() : impl(std::make_unique<Impl>()) {}
PreviewJob::~PreviewJob() = default;

std::uint64_t PreviewJob::submit(std::uint64_t revision, Work work) {
    return impl->submit(revision, std::move(work));
}
void PreviewJob::cancel() { impl->cancel(); }
bool PreviewJob::poll(PreviewOutcome& outcome) { return impl->poll(outcome); }
bool PreviewJob::busy() const { return impl->busy(); }
void PreviewJob::wait() { impl->wait(); }
std::uint64_t PreviewJob::submittedCount() const { return impl->submittedCount(); }
std::uint64_t PreviewJob::completedCount() const { return impl->completedCount(); }
std::uint64_t PreviewJob::discardedCount() const { return impl->discardedCount(); }

} // namespace rad3d
