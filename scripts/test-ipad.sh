#!/bin/bash
# Use a booted iPad simulator. Pass its UDID if more than one is running.
set -euo pipefail
cd "$(dirname "$0")/.."
python3 scripts/check-sketch-style.py
device="${1:-booted}"
app="build/iphonesimulator/apps/ipad/Release-iphonesimulator/Rad3D.app"
bundle=org.rad3d.ipad
run_id=$(uuidgen)
xcrun simctl install "$device" "$app"
container=$(xcrun simctl get_app_container "$device" "$bundle" data)
report="$container/tmp/kernel-$run_id.txt"
pick="$container/tmp/pick-$run_id.txt"
delivery="$container/tmp/file-delivery-$run_id.txt"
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
                for ((deliverytry=0; deliverytry<120; ++deliverytry)); do
                    if [[ -f "$delivery" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$delivery" ]]; then
                    echo "Missing file delivery report after 60 seconds" >&2
                    exit 1
                fi
                deliveryResult=$(<"$delivery")
                echo "$deliveryResult"
                [[ "$deliveryResult" == "PASS fileDelivery "* ]] || exit 1
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-general-modeling
                for ((generaltry=0; generaltry<120; ++generaltry)); do
                    if [[ -f "$general_modeling" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$general_modeling" ]]; then
                    echo "Missing general modeling report after 60 seconds" >&2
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
                cp "$container/tmp/step-import-B.step" "$independent_dir/" 2>/dev/null || true
                SIMCTL_CHILD_RAD3D_RUN_ID="$run_id" xcrun simctl launch --terminate-running-process \
                    "$device" "$bundle" --verify-ui-flow
                flow="$container/tmp/ui-flow-$run_id.txt"
                for ((flowtry=0; flowtry<120; ++flowtry)); do
                    if [[ -f "$flow" ]]; then break; fi
                    sleep 0.5
                done
                if [[ ! -f "$flow" ]]; then
                    echo "Missing UI flow report after 60 seconds" >&2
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
                xcrun simctl launch --terminate-running-process "$device" "$bundle" >/dev/null
                echo "$samples"
                if [[ -f "$independent_dir/general-modeling-A.stl" ]]; then
                    if [[ -x "${BAMBU_STUDIO_BIN:-/Applications/BambuStudio.app/Contents/MacOS/BambuStudio}" ]]; then
                        RAD3D_INDEPENDENT_DIR="$independent_dir/readback" \
                            ./scripts/test-independent-readback.sh "$independent_dir/general-modeling-A.stl" "$run_id"
                    else
                        echo "SKIP independentReadback: Bambu Studio not installed"
                    fi
                fi
                if PYTHONPATH="${GMSH_PYTHONPATH:-build/pydeps}" python3 -c 'import gmsh' >/dev/null 2>&1; then
                    ./scripts/test-independent-step.sh "$independent_dir/general-modeling-A.step" "$run_id" || exit 1
                    EXPECT_VOLUMES=1 EXPECT_VOLUME=7558.532 EXPECT_BBOX=60,0,0,110.8,25.4,6.35 \
                        ./scripts/test-independent-step.sh "$independent_dir/step-import-B.step" "$run_id-B" || exit 1
                else
                    echo "SKIP independentStepReadback: gmsh not installed"
                fi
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
