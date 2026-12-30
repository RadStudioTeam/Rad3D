// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/c_api.h>
#include <rad3d/solid.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace {

constexpr double kExpectedVolume = 50.8 * 25.4 * 6.35;

void check(bool ok, const char* message) {
    if (!ok) {
        std::cerr << "FAIL " << message << ": " << rad3d_last_error() << '\n';
        std::exit(1);
    }
}

} // namespace

int main() {
    rad3d_session* base = rad3d_session_create();
    check(base != nullptr, "create session");
    rad3d_session* imported = rad3d_import_step(base, rad3d_revision(base), RAD3D_STEP_FIXTURE);
    check(imported != nullptr, "import inch STEP");
    check(rad3d_body_count(base) == 0, "source session unchanged");
    check(rad3d_body_count(imported) == 1, "one imported body");
    double volume = 0;
    check(rad3d_volume_mm3(imported, &volume) == 0, "read volume");
    check(std::abs(volume - kExpectedVolume) < 0.05, "inch STEP converted to millimetres");

    // Two solids in one inch STEP become two independent bodies.
    rad3d_session* pair = rad3d_import_step(base, rad3d_revision(base), RAD3D_STEP_PAIR_FIXTURE);
    check(pair != nullptr, "import two-solid inch STEP");
    check(rad3d_body_count(pair) == 2, "two solids expanded into two bodies");
    double pairVolume = 0;
    check(rad3d_volume_mm3(pair, &pairVolume) == 0, "read pair volume");
    constexpr double kPairVolume = kExpectedVolume + 25.4 * 12.7 * 6.35;
    check(std::abs(pairVolume - kPairVolume) < 0.1, "pair volume converted to millimetres");
    std::ifstream pairIn(RAD3D_STEP_PAIR_FIXTURE, std::ios::binary);
    auto parts = rad3d::Solid::importStep(pairIn);
    check(parts.size() == 2, "core reads two solids");
    auto firstCenter = parts[0].center(), secondCenter = parts[1].center();
    check(std::abs(firstCenter.x - 25.4) < 0.01 && std::abs(firstCenter.y - 12.7) < 0.01,
          "first solid placement in mm");
    check(std::abs(secondCenter.x - 88.9) < 0.01 && std::abs(secondCenter.y - 6.35) < 0.01,
          "second solid placement in mm");

    // Stale revisions and non-STEP paths must be rejected without a session.
    rad3d_session* stale = rad3d_import_step(base, rad3d_revision(base) + 1, RAD3D_STEP_FIXTURE);
    check(stale == nullptr, "stale revision rejected");
    rad3d_session* bad = rad3d_import_step(base, rad3d_revision(base), RAD3D_STEP_FIXTURE ".txt");
    check(bad == nullptr, "non-STEP extension rejected");
    check(rad3d_body_count(base) == 0, "failed imports leave source unchanged");

    // A candidate is a real project session: it can be saved and reopened.
    const std::string project = "step-import-test.rad3d";
    std::remove(project.c_str());
    check(rad3d_save_project(imported, project.c_str(), 1, 0) == 0, "save imported project");
    rad3d_session* reopened = rad3d_open_project(project.c_str());
    check(reopened != nullptr, "reopen imported project");
    double reopenedVolume = 0;
    check(rad3d_volume_mm3(reopened, &reopenedVolume) == 0 &&
              std::abs(reopenedVolume - kExpectedVolume) < 0.05,
          "reopened imported volume");
    std::remove(project.c_str());
    rad3d_session_destroy(pair);
    rad3d_session_destroy(reopened);
    rad3d_session_destroy(imported);
    rad3d_session_destroy(base);
    std::cout << "PASS stepImportC unitMM=1 body=1 multi=2 sourceUnchanged=1 stale=1 extension=1 reopen=1\n";
    // ARCH-P0.3: only the hole location differs between the two 6 mm plates.
    for (const int thickness : {6, 8}) {
        for (const int x : {20, 60}) {
            if (x == 60 && thickness == 8) continue;
            auto plate = rad3d::Solid::box(80, 50, thickness);
            auto drill = rad3d::Solid::cylinder(5, thickness + 2, {double(x), 15, -1});
            auto part = plate.combine(rad3d::BooleanOp::Cut, drill);
            std::ofstream out("hole-" + std::to_string(x) + "-" +
                              std::to_string(thickness) + ".step", std::ios::binary);
            rad3d::Solid::exportStep(out, {part});
            out.close();
            check(out.good(), "export hole inspection fixture");
        }
    }
    return 0;
}
