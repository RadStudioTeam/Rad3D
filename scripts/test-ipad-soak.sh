#!/bin/bash
# 30-minute edit soak on one physical iPad. Keeps the device awake while the
# app soaks; restores the idle-timer setting at the end.
# Usage: test-ipad-soak.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# < 2 || -z "$1" || -z "$2" ]]; then
    echo 'Usage: test-ipad-soak.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]' >&2
    exit 2
fi
device=$1
team=$2
seconds=${3:-1800}
bundle=org.rad3d.ipad
app=build/iphoneos/apps/ipad/Debug-iphoneos/Rad3DiPad.app
run=$(uuidgen)
out="build/ipad-soak/$run"
mkdir -p "$out"
xcodebuild -project build/iphoneos/Rad3D.xcodeproj -scheme Rad3DiPad \
    -configuration Debug -destination "platform=iOS,id=$device" \
    -allowProvisioningUpdates -allowProvisioningDeviceRegistration \
    DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic \
    'SWIFT_ACTIVE_COMPILATION_CONDITIONS=$(inherited) RAD3D_DEVICE_TEST' -quiet build
codesign --verify "$app"
xcrun devicectl device install app --device "$device" "$app"
xcrun devicectl device process launch --device "$device" --terminate-existing \
    --environment-variables "{\"RAD3D_RUN_ID\":\"$run\",\"RAD3D_SOAK_SECONDS\":\"$seconds\"}" \
    "$bundle" --verify-soak
echo "soak started run=$run seconds=$seconds out=$out"
deadline=$(( $(date +%s) + seconds + 300 ))
while true; do
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/soak-progress-$run.txt" --destination "$out/soak-progress.txt" \
        >"$out/progress.log" 2>&1; then
        tail -1 "$out/soak-progress.txt"
    fi
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/soak-$run.txt" --destination "$out/soak.txt" \
        >"$out/report.log" 2>&1; then
        cat "$out/soak.txt"
        echo "$out"
        exit 0
    fi
    if (( $(date +%s) > deadline )); then
        echo "soak timed out waiting for report" >&2
        exit 1
    fi
    sleep 30
done
