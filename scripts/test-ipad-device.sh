#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# This replaces the development build and restarts it. Save open work first.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# != 2 || -z "$1" || -z "$2" ]]; then
    echo 'Usage: test-ipad-device.sh DEVICE_UDID DEVELOPMENT_TEAM' >&2
    exit 2
fi
python3 scripts/check-sketch-style.py
device=$1
team=$2
bundle=org.rad3d.ipad
app=build/iphoneos/apps/ipad/Debug-iphoneos/Rad3D.app
run=$(uuidgen)
out="build/ipad-device/$run"
mkdir -p "$out"
xcodebuild -project build/iphoneos/Rad3D.xcodeproj -scheme Rad3D \
    -configuration Debug -destination "platform=iOS,id=$device" \
    -allowProvisioningUpdates -allowProvisioningDeviceRegistration \
    DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic \
    'SWIFT_ACTIVE_COMPILATION_CONDITIONS=$(inherited) RAD3D_DEVICE_TEST' -quiet build
codesign --verify "$app"
xcrun devicectl device install app --device "$device" "$app"
for fixture in docs/examples/sketch-drag-v1.json docs/examples/inch-plate.step docs/examples/inch-pair.step \
               tests/fixtures/arch-p1.1-broken.rad3d; do
    fname=$(basename "$fixture")
    if ! xcrun devicectl device copy to --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "$fixture" --destination "tmp/$fname" >"$out/push-$fname.log" 2>&1; then
        echo "Failed to push test fixture $fname" >&2
        cat "$out/push-$fname.log" >&2
        exit 1
    fi
done
launch_test() {
    local mode="$1"
    shift
    xcrun devicectl device process launch --device "$device" --terminate-existing \
        --environment-variables "{\"RAD3D_RUN_ID\":\"$run\"}" "$bundle" "--verify-$mode" "$@"
}
read_report() {
    local name="$1" expected="$2" result
    local max_attempts="${RAD3D_REPORT_ATTEMPTS:-90}"
    for ((attempt=0; attempt<max_attempts; ++attempt)); do
        if xcrun devicectl device copy from --device "$device" \
            --domain-type appDataContainer --domain-identifier "$bundle" \
            --source "tmp/$name-$run.txt" --destination "$out/$name.txt" \
            >"$out/$name.log" 2>&1; then
            result=$(<"$out/$name.txt")
            echo "$result"
            [[ "$result" == "$expected"* ]] || exit 1
            return 0
        fi
        sleep 1
    done
    cat "$out/$name.log" >&2
    exit 1
}
launch_test kernel
read_report kernel 'PASS sessions=10 bodies=1 volume_mm3='
read_report pick 'PASS faces='
launch_test reopen
read_report reopen 'PASS reopen STEP STL'
launch_test file-delivery
read_report file-delivery 'PASS fileDelivery '
launch_test pending-rebuild
read_report pending-rebuild 'PASS pendingRebuild '
launch_test reference-diagnostic --verify-rebind
read_report reference-diagnostic 'PASS rebind cancel=1 ambiguous=1 confirm=1 reopen=1 undo=1 redo=1'
# Capture only this synthetic session's launch receipt, never a name-based PID.
xcrun devicectl device process launch --device "$device" --terminate-existing \
    --environment-variables "{\"RAD3D_RUN_ID\":\"$run\"}" --json-output "$out/model-launch.json" \
    "$bundle" --verify-general-modeling
read_report general-modeling 'PASS generalModeling '
if xcrun devicectl device copy from --device "$device" \
    --domain-type appDataContainer --domain-identifier "$bundle" \
    --source "tmp/general-modeling-A.stl" --destination "$out/general-modeling-A.stl" \
    >"$out/general-modeling-A.log" 2>&1; then
    xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/general-modeling-A.step" --destination "$out/general-modeling-A.step" \
        >"$out/general-modeling-A-step.log" 2>&1 || {
            echo "Missing general-modeling-A.step on device" >&2
            exit 1
        }
else
    echo "Missing host-side general-modeling-A.stl copy" >&2
    exit 1
fi
pid=$(plutil -extract result.process.processIdentifier raw "$out/model-launch.json")
[[ "$pid" =~ ^[1-9][0-9]+$ ]] && (( pid > 1 )) || exit 1
xcrun devicectl device process terminate --device "$device" --pid "$pid" --kill --wait \
    --json-output "$out/model-termination.json"
launch_test crash-resume
read_report crash-resume 'PASS crashResume '
grep -Fq 'saveAs=1 reopen=1 edit=1 switches=6' "$out/crash-resume.txt"
launch_test undo-depth
read_report undo-depth 'PASS undoDepth '
launch_test frame-rate
read_report frame-rate 'PASS frameRate '
launch_test input-latency
read_report input-latency 'PASS inputLatency strokes=100 previewSamples=6000 '
python3 -B scripts/check-ipad-perf.py "$out/input-latency.txt"
launch_test startup-probe
read_report startup-probe 'PASS startupProbe '
launch_test memory
read_report memory-probe 'PASS memoryProbe '
launch_test step-import
read_report step-import 'PASS stepImport '
xcrun devicectl device copy from --device "$device" \
    --domain-type appDataContainer --domain-identifier "$bundle" \
    --source "tmp/step-import-B.stl" --destination "$out/step-import-B.stl" \
    >"$out/step-import-B-stl.log" 2>&1
xcrun devicectl device copy from --device "$device" \
    --domain-type appDataContainer --domain-identifier "$bundle" \
    --source "tmp/step-import-B.step" --destination "$out/step-import-B.step" \
    >"$out/step-import-B.log" 2>&1 || {
        echo "Missing step-import-B.step on device" >&2
        exit 1
    }
launch_test ui-flow
read_report ui-flow 'PASS ui-flow '
launch_test document-routing
read_report document-routing 'PASS documentRouting '
if [[ -n "${RAD3D_DEVICE_EXTRA_MODES:-}" ]]; then
    read -r -a extra_specs <<< "$RAD3D_DEVICE_EXTRA_MODES"
    for spec in "${extra_specs[@]}"; do
        mode=${spec%%:*}
        prefix=${spec#*:}
        launch_test "$mode"
        read_report "$mode" "$prefix"
    done
fi
xcrun devicectl device process launch --device "$device" --terminate-existing "$bundle"
if [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
    export RAD3D_REQUIRE_GMSH=1
fi
if [[ -x "${BAMBU_STUDIO_BIN:-/Applications/BambuStudio.app/Contents/MacOS/BambuStudio}" ]]; then
    RAD3D_INDEPENDENT_DIR="build/ipad-independent/$run/readback" \
        ./scripts/test-independent-readback.sh "$out/general-modeling-A.stl" "$run"
    EXPECT_X=50.8 EXPECT_Y=25.4 EXPECT_Z=6.35 EXPECT_VOLUME=7558.532 \
    RAD3D_INDEPENDENT_DIR="build/ipad-independent/$run/readback-B" \
        ./scripts/test-independent-readback.sh "$out/step-import-B.stl" "$run-B"
elif [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
    echo "Missing Bambu Studio required for independent STL readback" >&2
    exit 1
else
    echo "SKIP independentReadback: Bambu Studio not installed"
fi
if [[ "${RAD3D_REQUIRE_GMSH:-0}" == 1 ]] || PYTHONPATH="${GMSH_PYTHONPATH:-build/pydeps}" python3 -c 'import gmsh' >/dev/null 2>&1; then
    ./scripts/test-independent-step.sh "$out/general-modeling-A.step" "$run" || exit 1
    EXPECT_VOLUMES=1 EXPECT_VOLUME=7558.532 EXPECT_BBOX=60,0,0,110.8,25.4,6.35 \
        ./scripts/test-independent-step.sh "$out/step-import-B.step" "$run-B" || exit 1
elif [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
    echo "Missing Gmsh required for independent STEP readback" >&2
    exit 1
else
    echo "SKIP independentStepReadback: gmsh not installed"
fi
echo "$out"
