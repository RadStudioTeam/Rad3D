#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# 30-minute edit soak on one physical iPad. Keeps the device awake while the
# app soaks; restores the idle-timer setting at the end.
# Usage: test-ipad-soak.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]
# Mode: SOAK_KIND=mixed (default, IPAD-016) or soak; SOAK_ARGUMENT overrides launch flag.
# Optional env: RAD3D_POLL_SECONDS (default 30), RAD3D_TIMEOUT_GRACE (default 300).
# For a quick diagnostic only, RAD3D_ALLOW_SHORT_SOAK=1 permits SECONDS < 1800;
# such output is not valid IPAD-016 acceptance evidence.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# < 2 || -z "$1" || -z "$2" ]]; then
    echo 'Usage: test-ipad-soak.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]' >&2
    exit 2
fi
device=$1
team=$2
seconds=${3:-1800}
if [[ ! "$seconds" =~ ^[1-9][0-9]{0,3}$ ]] || (( seconds > 3600 )); then
    echo 'SECONDS must be 1..3600' >&2
    exit 2
fi
if (( seconds < 1800 )) && [[ "${RAD3D_ALLOW_SHORT_SOAK:-0}" != 1 ]]; then
    echo 'FAIL soak acceptance requires SECONDS >= 1800; set RAD3D_ALLOW_SHORT_SOAK=1 only for a short diagnostic probe' >&2
    exit 2
fi
poll_interval=${RAD3D_POLL_SECONDS:-30}
grace=${RAD3D_TIMEOUT_GRACE:-300}
soak_kind=${SOAK_KIND:-}
soak_arg=${SOAK_ARGUMENT:-}
if [[ -z "$soak_kind" ]]; then
    case "$soak_arg" in *soak*) [[ "$soak_arg" == *mixed* ]] && soak_kind=mixed || soak_kind=soak ;; *) soak_kind=mixed ;; esac
fi
case "$soak_kind" in
    soak) report_prefix='PASS soak ' ;;
    mixed) report_prefix='PASS mixedSoak ' ;;
    *) echo "FAIL soak SOAK_KIND must be 'soak' or 'mixed', got '$soak_kind'" >&2; exit 2 ;;
esac
if [[ -z "$soak_arg" ]]; then
    if [[ "$soak_kind" == mixed ]]; then soak_arg='--verify-mixed-soak'; else soak_arg='--verify-soak'; fi
fi
bundle=org.rad3d.ipad
app=build/iphoneos/apps/ipad/Debug-iphoneos/Rad3D.app
run=$(uuidgen | tr '[:lower:]' '[:upper:]')
out="build/ipad-soak/$run"
mkdir -p "$out"

validate_soak_report() {
    python3 scripts/check-ipad-soak.py "$1" "$report_prefix" "$seconds"
}

process_state() {
    # 0 = running, 1 = confirmed absent (query succeeded), 2 = query failed.
    local listing
    if listing=$(xcrun devicectl device info processes --device "$device" 2>/dev/null); then
        if grep -Eq '(^|[[:space:]]|/Rad3D\.app/)Rad3D([[:space:]]|$)|(^|[[:space:]])org\.rad3d\.ipad([[:space:]]|$)' <<<"$listing"; then
            return 0
        fi
        return 1
    fi
    return 2
}

fetch_report() {
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/soak-$run.txt" --destination "$out/soak.txt" \
        >"$out/report.log" 2>&1; then
        return 0
    fi
    if [[ "$soak_kind" == mixed ]] && xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/mixed-soak-$run.txt" --destination "$out/soak.txt" \
        >"$out/report.log" 2>&1; then
        return 0
    fi
    return 1
}

xcodebuild -project build/iphoneos/Rad3D.xcodeproj -scheme Rad3D \
    -configuration Debug -destination "platform=iOS,id=$device" \
    -allowProvisioningUpdates -allowProvisioningDeviceRegistration \
    DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic \
    'SWIFT_ACTIVE_COMPILATION_CONDITIONS=$(inherited) RAD3D_DEVICE_TEST' -quiet build
codesign --verify "$app"
xcrun devicectl device install app --device "$device" "$app"
xcrun devicectl device process launch --device "$device" --terminate-existing \
    --environment-variables "{\"RAD3D_RUN_ID\":\"$run\",\"RAD3D_SOAK_SECONDS\":\"$seconds\"}" \
    "$bundle" "$soak_arg"
echo "soak started run=$run seconds=$seconds out=$out kind=$soak_kind arg=$soak_arg"
deadline=$(( $(date +%s) + seconds + grace ))
misses=0
while true; do
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/soak-progress-$run.txt" --destination "$out/soak-progress.txt" \
        >"$out/progress.log" 2>&1; then
        tail -n 1 "$out/soak-progress.txt" 2>/dev/null || true
    fi
    if fetch_report; then
        cat "$out/soak.txt"
        if validate_soak_report "$out/soak.txt"; then
            echo "$out"
            exit 0
        fi
        echo "FAIL soak probe report rejected ($out/soak.txt)" >&2
        exit 1
    fi
    if process_state; then
        misses=0
    else
        rc=$?
        if (( rc == 1 )); then
            misses=$((misses + 1))
        else
            misses=0
        fi
        if (( misses >= 2 )); then
            echo "FAIL soak app process exited before report was produced" >&2
            exit 1
        fi
    fi
    if (( $(date +%s) > deadline )); then
        echo "FAIL soak timed out waiting for report" >&2
        exit 1
    fi
    sleep "$poll_interval"
done
