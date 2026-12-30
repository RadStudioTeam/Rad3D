// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/document.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace rad3d {
namespace tx { struct Dispatch; }

struct PreviewResult {
    std::optional<Document> document;
    int resultId=0;
    std::string error;
    bool ok() const { return document.has_value(); }
};
struct PreviewOutcome {
    std::uint64_t sequence=0;
    std::uint64_t revision=0;
    PreviewResult result;
};

// One background worker for expensive previews. Requests are latest-wins:
// submit() logically cancels the running request (stop_token + sequence change),
// coalesces pending requests, discards stale completions, and exposes only the
// latest valid result through poll(). The worker never mutates the live Document;
// callers pass a snapshot and receive a candidate Document to publish on the UI
// thread after checking the revision/sequence.
class PreviewJob {
public:
    using Work = std::function<PreviewResult(std::stop_token)>;
    PreviewJob();
    ~PreviewJob();
    PreviewJob(const PreviewJob&)=delete;
    PreviewJob& operator=(const PreviewJob&)=delete;

    // Returns a new monotonically increasing sequence number. The work function
    // receives a stop_token that is requested when superseded or cancelled.
    std::uint64_t submit(std::uint64_t revision,Work work);
    // Logically cancels pending/running work and invalidates any completed but
    // not yet polled outcome.
    void cancel();
    // Returns true once for the latest valid outcome. Stale/older outcomes are
    // discarded and never returned.
    bool poll(PreviewOutcome& outcome);
    bool busy() const;
    // Blocks until no pending/running work remains (test helper).
    void wait();

    std::uint64_t submittedCount() const;
    std::uint64_t completedCount() const;
    std::uint64_t discardedCount() const;
private:
    friend struct tx::Dispatch;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace rad3d
