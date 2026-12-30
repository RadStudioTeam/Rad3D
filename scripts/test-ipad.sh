#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Use a booted iPad simulator. Pass its UDID if more than one is running.
set -euo pipefail
cd "$(dirname "$0")/.."
python3 -B scripts/check-sketch-style.py
device="${1:-booted}"
# Xcode 27 hosts simulator windows in DeviceHub.app. Without a window host the
# simulator app is background-suspended on launch and async self-checks stall.
dev_dir=$(xcode-select -p 2>/dev/null || true)
if [[ -n "$dev_dir" && -d "$dev_dir/../Applications/DeviceHub.app" ]]; then
    open "$dev_dir/../Applications/DeviceHub.app" >/dev/null 2>&1 || true
else
    open -a Simulator >/dev/null 2>&1 || true
fi
xcrun simctl bootstatus "$device" -b
app="build/iphonesimulator/apps/ipad/Release-iphonesimulator/Rad3D.app"
bundle=org.rad3d.ipad
run_id=$(uuidgen)
xcrun simctl install "$device" "$app"
container=$(xcrun simctl get_app_container "$device" "$bundle" data)
python3 - "$container" "$run_id" <<'PY'
from pathlib import Path
import shutil
import sys
import time
import uuid

container = Path(sys.argv[1]).resolve()
current = sys.argv[2].upper()
tests = (container / "Library" / "Application Support" / "Projects" / ".tests").resolve()
if container not in tests.parents or not tests.is_dir():
    raise SystemExit(0)
cutoff = time.time() - 24 * 3600
for entry in tests.iterdir():
    if entry.is_symlink() or not entry.is_dir() or entry.name.upper() == current:
        continue
    try:
        uuid.UUID(entry.name)
        if entry.stat().st_mtime < cutoff:
            shutil.rmtree(entry)
    except (ValueError, OSError):
        continue
PY
report="$container/tmp/kernel-$run_id.txt"
pick="$container/tmp/pick-$run_id.txt"
delivery="$container/tmp/file-delivery-$run_id.txt"
pending_rebuild="$container/tmp/pending-rebuild-$run_id.txt"
general_modeling="$container/tmp/general-modeling-$run_id.txt"
crash_resume="$container/tmp/crash-resume-$run_id.txt"
undo_depth="$container/tmp/undo-depth-$run_id.txt"
frame_rate="$container/tmp/frame-rate-$run_id.txt"
startup_probe="$container/tmp/startup-probe-$run_id.txt"
memory_probe="$container/tmp/memory-probe-$run_id.txt"
step_import="$container/tmp/step-import-$run_id.txt"
SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
    "$device" "$bundle" --verify-kernel
for ((attempt=0; attempt<120; ++attempt)); do
    if [[ -f "$report" && -f "$pick" ]]; then
        selection=$(<"$pick")
        echo "$selection"
        [[ "$selection" == "PASS faces="* ]] || exit 1
        result=$(<"$report")
        echo "$result"
        [[ "$result" == "PASS sessions=10 bodies=1 volume_mm3="* ]] || exit 1
        reopen="$container/tmp/reopen-$run_id.txt"
        SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
            "$device" "$bundle" --verify-reopen
        for ((retry=0; retry<120; ++retry)); do
            if [[ -f "$reopen" ]]; then
                check=$(<"$reopen")
                echo "$check"
                [[ "$check" == "PASS reopen STEP STL" ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-file-delivery
                for ((deliverytry=0; deliverytry<240; ++deliverytry)); do
                    if [[ -f "$delivery" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$delivery" ]]; then
                    echo "Missing file delivery report after 120 seconds" >&2
                    exit 1
                fi
                deliveryResult=$(<"$delivery")
                echo "$deliveryResult"
                [[ "$deliveryResult" == "PASS fileDelivery "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-pending-rebuild
                for ((pendingtry=0; pendingtry<120; ++pendingtry)); do
                    if [[ -f "$pending_rebuild" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$pending_rebuild" ]]; then
                    echo "Missing pending-rebuild report after 60 seconds" >&2
                    exit 1
                fi
                pendingResult=$(<"$pending_rebuild")
                echo "$pendingResult"
                [[ "$pendingResult" == "PASS pendingRebuild "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-general-modeling
                for ((generaltry=0; generaltry<240; ++generaltry)); do
                    if [[ -f "$general_modeling" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$general_modeling" ]]; then
                    echo "Missing general modeling report after 120 seconds" >&2
                    exit 1
                fi
                generalResult=$(<"$general_modeling")
                echo "$generalResult"
                [[ "$generalResult" == "PASS generalModeling "* ]] || exit 1
                independent_dir="build/ipad-independent/$run_id"
                mkdir -p "$independent_dir"
                cp "$container/tmp/general-modeling-A.stl" "$independent_dir/" 2>/dev/null || true
                cp "$container/tmp/general-modeling-A.step" "$independent_dir/" 2>/dev/null || true
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-crash-resume
                for ((crashtry=0; crashtry<120; ++crashtry)); do
                    if [[ -f "$crash_resume" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$crash_resume" ]]; then
                    echo "Missing crash-resume report after 60 seconds" >&2
                    exit 1
                fi
                crashResult=$(<"$crash_resume")
                echo "$crashResult"
                [[ "$crashResult" == "PASS crashResume "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-undo-depth
                for ((undotry=0; undotry<180; ++undotry)); do
                    if [[ -f "$undo_depth" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$undo_depth" ]]; then
                    echo "Missing undo-depth report after 90 seconds" >&2
                    exit 1
                fi
                undoResult=$(<"$undo_depth")
                echo "$undoResult"
                [[ "$undoResult" == "PASS undoDepth "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-input-latency
                input_latency="$container/tmp/input-latency-$run_id.txt"
                for ((latencytry=0; latencytry<240; ++latencytry)); do
                    if [[ -f "$input_latency" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$input_latency" ]]; then
                    echo "Missing input latency report after 120 seconds" >&2
                    exit 1
                fi
                latencyResult=$(<"$input_latency")
                echo "$latencyResult"
                [[ "$latencyResult" == "PASS inputLatency strokes=100 previewSamples=6000 "* ]] || exit 1
                latency_dir="build/ipad-latency/$run_id"
                mkdir -p "$latency_dir"
                cp "$input_latency" "$latency_dir/input-latency.txt"
                python3 -B scripts/check-ipad-perf.py "$latency_dir/input-latency.txt"
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-frame-rate
                for ((frtry=0; frtry<120; ++frtry)); do
                    if [[ -f "$frame_rate" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$frame_rate" ]]; then
                    echo "Missing frame-rate report after 60 seconds" >&2
                    exit 1
                fi
                frameResult=$(<"$frame_rate")
                echo "$frameResult"
                [[ "$frameResult" == "PASS frameRate "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-startup-probe
                for ((sptry=0; sptry<120; ++sptry)); do
                    if [[ -f "$startup_probe" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$startup_probe" ]]; then
                    echo "Missing startup-probe report after 60 seconds" >&2
                    exit 1
                fi
                startupResult=$(<"$startup_probe")
                echo "$startupResult"
                [[ "$startupResult" == "PASS startupProbe "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-memory
                for ((memtry=0; memtry<120; ++memtry)); do
                    if [[ -f "$memory_probe" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$memory_probe" ]]; then
                    echo "Missing memory-probe report after 60 seconds" >&2
                    exit 1
                fi
                memoryResult=$(<"$memory_probe")
                echo "$memoryResult"
                [[ "$memoryResult" == "PASS memoryProbe "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-step-import
                for ((steptry=0; steptry<120; ++steptry)); do
                    if [[ -f "$step_import" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$step_import" ]]; then
                    echo "Missing STEP import report after 60 seconds" >&2
                    exit 1
                fi
                stepResult=$(<"$step_import")
                echo "$stepResult"
                [[ "$stepResult" == "PASS stepImport "* ]] || exit 1
                cp "$container/tmp/step-import-B.stl" "$independent_dir/"
                cp "$container/tmp/step-import-B.step" "$independent_dir/" 2>/dev/null || true
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-ui-flow
                flow="$container/tmp/ui-flow-$run_id.txt"
                for ((flowtry=0; flowtry<240; ++flowtry)); do
                    if [[ -f "$flow" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$flow" ]]; then
                    echo "Missing UI flow report after 120 seconds" >&2
                    exit 1
                fi
                flowResult=$(<"$flow")
                echo "$flowResult"
                [[ "$flowResult" == "PASS ui-flow "* ]] || exit 1
                samples="build/ipad-samples/$run_id"
                mkdir -p "$samples"
                cp "$container/Library/Application Support/Projects/.tests/$run_id/自由建模验证.rad3d" "$samples/"
                for ext in rad3d step stl; do
                    cp "$container/Library/Application Support/Projects/.tests/$run_id/安装板验证.$ext" "$samples/"
                done
                if [[ -n "${RAD3D_SIM_EXTRA_MODES:-}" ]]; then
                    read -r -a extra_specs <<< "$RAD3D_SIM_EXTRA_MODES"
                    for spec in "${extra_specs[@]}"; do
                        mode=${spec%%:*}
                        prefix=${spec#*:}
                        report_extra="$container/tmp/$mode-$run_id.txt"
                        SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                            "$device" "$bundle" "--verify-$mode"
                        for ((extratry=0; extratry<360; ++extratry)); do
                            if [[ -f "$report_extra" ]]; then break; fi
                            sleep 0.5
                        done
                        if [[ ! -f "$report_extra" ]]; then
                            echo "Missing extra report $mode after 180 seconds" >&2
                            exit 1
                        fi
                        extraResult=$(<"$report_extra")
                        echo "$extraResult"
                        [[ "$extraResult" == "$prefix"* ]] || exit 1
                    done
                fi
                ./scripts/test-ipad-routing.sh "$device"
                python3 -B scripts/test-ipad-openurl.py "$device" "$samples/自由建模验证.rad3d"
                python3 -B scripts/test-ipad-openurl.py "$device" "$samples/自由建模验证.rad3d" \
                    --language zh-Hans --step-extension step
                xcrun simctl launch --terminate-running-process "$device" "$bundle" >/dev/null
                echo "$samples"
                if [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
                    export RAD3D_REQUIRE_GMSH=1
                fi
                if [[ -x "${BAMBU_STUDIO_BIN:-/Applications/BambuStudio.app/Contents/MacOS/BambuStudio}" ]]; then
                    [[ -s "$independent_dir/general-modeling-A.stl" ]] || {
                        echo "Missing general-modeling-A.stl for independent readback" >&2
                        exit 1
                    }
                    RAD3D_INDEPENDENT_DIR="$independent_dir/readback" \
                        ./scripts/test-independent-readback.sh "$independent_dir/general-modeling-A.stl" "$run_id"
                    EXPECT_X=50.8 EXPECT_Y=25.4 EXPECT_Z=6.35 EXPECT_VOLUME=7558.532 \
                    RAD3D_INDEPENDENT_DIR="$independent_dir/readback-B" \
                        ./scripts/test-independent-readback.sh "$independent_dir/step-import-B.stl" "$run_id-B"
                elif [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
                    echo "Missing Bambu Studio required for independent STL readback" >&2
                    exit 1
                else
                    echo "SKIP independentReadback: Bambu Studio not installed"
                fi
                if [[ "${RAD3D_REQUIRE_GMSH:-0}" == 1 ]] || PYTHONPATH="${GMSH_PYTHONPATH:-build/pydeps}" python3 -c 'import gmsh' >/dev/null 2>&1; then
                    [[ -s "$independent_dir/general-modeling-A.step" && -s "$independent_dir/step-import-B.step" ]] || {
                        echo "Missing STEP files for independent readback" >&2
                        exit 1
                    }
                    ./scripts/test-independent-step.sh "$independent_dir/general-modeling-A.step" "$run_id" || exit 1
                    EXPECT_VOLUMES=1 EXPECT_VOLUME=7558.532 EXPECT_BBOX=60,0,0,110.8,25.4,6.35 \
                        ./scripts/test-independent-step.sh "$independent_dir/step-import-B.step" "$run_id-B" || exit 1
                elif [[ "${RAD3D_REQUIRE_READBACK:-0}" == 1 ]]; then
                    echo "Missing Gmsh required for independent STEP readback" >&2
                    exit 1
                else
                    echo "SKIP independentStepReadback: gmsh not installed"
                fi
                # Samples and independent readbacks are already copied to build/.
                # Remove this run's sandbox projects so .tests does not grow forever.
                case "$container" in
                    *CoreSimulator*"/data/Containers/Data/Application/"*)
                        rm -rf "$container/Library/Application Support/Projects/.tests/$run_id"
                        ;;
                esac
                exit 0
            fi
            sleep 0.5
        done
        echo "Missing reopen report after 60 seconds" >&2
        exit 1
    fi
    sleep 0.5
done
echo "Missing kernel or Metal picking result after 60 seconds" >&2
exit 1
