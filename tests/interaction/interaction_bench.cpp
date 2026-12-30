// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/solid_interaction.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

template <class F>
void measure(const std::string& name, int iterations, F&& function) {
    for (int i = 0; i < 2000; ++i) function();
    // Time batches rather than each call: steady_clock resolution is close
    // to these pure-math call costs. Values below are per-call, from 100
    // batches; batch P95 is reported as a stability indicator, not a UI p95.
    constexpr int batchCount = 100;
    const int perBatch = std::max(1, iterations / batchCount);
    std::vector<double> samples;
    samples.reserve(batchCount);
    for (int batch = 0; batch < batchCount; ++batch) {
        const auto start = Clock::now();
        for (int i = 0; i < perBatch; ++i) function();
        const auto finish = Clock::now();
        samples.push_back(std::chrono::duration<double, std::micro>(finish - start).count() / perBatch);
    }
    std::sort(samples.begin(), samples.end());
    const double mean = [&] {
        double sum = 0;
        for (double value : samples) sum += value;
        return sum / samples.size();
    }();
    auto at = [&](double quantile) {
        return samples[static_cast<size_t>(std::min<double>(
            samples.size() - 1, std::ceil(quantile * samples.size()) - 1))];
    };
    std::cout << name << ": n=" << perBatch * batchCount << " per-call mean=" << std::fixed
              << std::setprecision(4) << mean << " us batch-p50=" << at(0.50)
              << " us batch-p95=" << at(0.95) << " us batch-p99=" << at(0.99) << " us\n";
}

} // namespace

int main() {
    // A top-face drag at a viewport close to the iPad canvas; this measures
    // only the shared pure-math path, not GPU readback or OCCT preview.
    rad_face_drag drag{};
    if (rad_face_drag_init_v1(&drag, 1, 2, 0, 0, 0, 0, 1, 0, 0, 1, 1640, 2360, 26) != 1) {
        std::cerr << "face drag init failed\n";
        return 1;
    }
    volatile double sink = 0;
    measure("rad_face_drag_distance_v1", 1000000, [&] {
        sink = rad_face_drag_distance_v1(drag, 700, 900);
    });

    constexpr uint32_t side = 21, radius = 10;
    std::array<uint32_t, side * side * 2> samples{};
    samples[(10 * side + 10) * 2] = 1;
    samples[(10 * side + 10) * 2 + 1] = 7;
    samples[(12 * side + 9) * 2] = 1;
    samples[(12 * side + 9) * 2 + 1] = 9;
    rad_ref3d picked{};
    measure("rad_pick3d_nearest_v1 (side=21)", 200000, [&] {
        sink = rad_pick3d_nearest_v1(samples.data(), side, radius, &picked);
    });

    std::array<rad_ref3d, 8> items{};
    uint32_t count = 0;
    measure("rad_selection3d_tap_v1 (count<=8)", 1000000, [&] {
        count = rad_selection3d_tap_v1(items.data(), count, items.size(), 1, 2, 1);
        if (count == 0) items[0] = {3, 4};
    });
    (void)sink;
    return 0;
}
