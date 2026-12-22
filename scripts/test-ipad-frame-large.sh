#!/bin/bash
# Q01-first 100k-triangle / 60-second synthetic-camera viewport probe on one
# physical iPad. The app generates a closed UV-sphere STL in its temp dir,
# imports it as a mesh body, and samples actual MTKView draw timestamps.
# Usage: test-ipad-frame-large.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# < 2 || -z "$1" || -z "$2" ]]; then
    echo 'Usage: test-ipad-frame-large.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]' >&2
    exit 2
fi
device=$1
team=$2
seconds=${3:-60}
bundle=org.rad3d.ipad
app=build/iphoneos/apps/ipad/Debug-iphoneos/Rad3DiPad.app
run=$(uuidgen)
out="build/ipad-frame-large/$run"
mkdir -p "$out"
xcodebuild -project build/iphoneos/Rad3D.xcodeproj -scheme Rad3DiPad \
    -configuration Debug -destination "platform=iOS,id=$device" \
    -allowProvisioningUpdates -allowProvisioningDeviceRegistration \
    DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic \
    'SWIFT_ACTIVE_COMPILATION_CONDITIONS=$(inherited) RAD3D_DEVICE_TEST' -quiet build
codesign --verify "$app"
xcrun devicectl device install app --device "$device" "$app"
xcrun devicectl device process launch --device "$device" --terminate-existing \
    --environment-variables "{\"RAD3D_RUN_ID\":\"$run\",\"RAD3D_FRAME_SECONDS\":\"$seconds\"}" \
    "$bundle" --verify-frame-rate-large
echo "frame-large started run=$run seconds=$seconds out=$out"
deadline=$(( $(date +%s) + seconds + 240 ))
while true; do
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/frame-rate-$run.txt" --destination "$out/frame-rate.txt" \
        >"$out/copy.log" 2>&1; then
        cat "$out/frame-rate.txt"
        echo "$out"
        exit 0
    fi
    if (( $(date +%s) > deadline )); then
        echo "frame-large timed out waiting for report" >&2
        exit 1
    fi
    sleep 10
done
