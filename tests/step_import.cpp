#include <rad3d/c_api.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    rad3d_session_destroy(reopened);
    rad3d_session_destroy(imported);
    rad3d_session_destroy(base);
    std::cout << "PASS stepImportC unitMM=1 body=1 sourceUnchanged=1 stale=1 extension=1 reopen=1\n";
    return 0;
}
