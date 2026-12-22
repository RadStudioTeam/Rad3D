#!/bin/bash
# Simulator 30-minute edit soak with resident/footprint/history diagnostics.
# Does not need the iPad to stay unlocked; device soak evidence remains the
# primary Q04 result. Usage: test-ipad-simulator-soak.sh [SECONDS]
set -euo pipefail
cd "$(dirname "$0")/.."
seconds=${1:-1800}
bundle=org.rad3d.ipad
app=build/iphonesimulator/apps/ipad/Release-iphonesimulator/Rad3DiPad.app
run=$(uuidgen)
out="build/ipad-simulator-soak/$run"
mkdir -p "$out"
xcrun simctl bootstatus booted -b
xcrun simctl install booted "$app"
container=$(xcrun simctl get_app_container booted "$bundle" data)
SIMCTL_CHILD_RAD3D_RUN_ID="$run" SIMCTL_CHILD_RAD3D_SOAK_SECONDS="$seconds" \
    xcrun simctl launch --terminate-running-process booted "$bundle" --verify-soak >/dev/null
echo "sim soak started run=$run seconds=$seconds out=$out"
deadline=$(( $(date +%s) + seconds + 300 ))
while true; do
    if [[ -f "$container/tmp/soak-$run.txt" ]]; then
        cp "$container/tmp/soak-$run.txt" "$out/soak.txt"
        [[ -f "$container/tmp/soak-progress-$run.txt" ]] && cp "$container/tmp/soak-progress-$run.txt" "$out/soak-progress.txt"
        cat "$out/soak.txt"
        echo "$out"
        exit 0
    fi
    if [[ -f "$container/tmp/soak-progress-$run.txt" ]]; then
        cp "$container/tmp/soak-progress-$run.txt" "$out/soak-progress.txt"
        tail -1 "$out/soak-progress.txt"
    fi
    if (( $(date +%s) > deadline )); then
        echo "sim soak timed out waiting for report" >&2
        exit 1
    fi
    sleep 30
done
