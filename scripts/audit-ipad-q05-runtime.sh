#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Runtime Q05 evidence on one simulator: sample network sockets of the app via
# lsof, and capture left/right-hand, light/dark and pad screenshots.
# Env: SIMULATOR_UDID (defaults to booted), RAD3D_Q05_OUT (output directory).
# This is not airplane-mode, packet capture, VoiceOver, or human acceptance.
set -euo pipefail
cd "$(dirname "$0")/.."
device="${SIMULATOR_UDID:-booted}"
bundle=org.rad3d.ipad
dev_dir=$(xcode-select -p 2>/dev/null || true)
if [[ -n "$dev_dir" && -d "$dev_dir/../Applications/DeviceHub.app" ]]; then
    open "$dev_dir/../Applications/DeviceHub.app" >/dev/null 2>&1 || true
else
    open -a Simulator >/dev/null 2>&1 || true
fi
xcrun simctl bootstatus "$device" -b
run_id=$(uuidgen | tr '[:upper:]' '[:lower:]')
out=${RAD3D_Q05_OUT:-"build/q05-runtime/$run_id"}
mkdir -p "$out"
: > "$out/network.log"
xcrun simctl terminate "$device" "$bundle" >/dev/null 2>&1 || true
launch=$(xcrun simctl launch "$device" "$bundle")
pid=${launch##*: }
sleep 4
if [[ ! "$pid" =~ ^[0-9]+$ ]]; then
    echo "FAIL q05 runtime: simulator app process not found" >&2
    exit 1
fi
samples=0
socket_rows=0
with_sockets=0
for _ in $(seq 1 10); do
    if ! kill -0 "$pid" 2>/dev/null; then
        echo "FAIL q05 runtime: app process exited during socket sampling" >&2
        exit 1
    fi
    rows=$( (lsof -nP -a -i -p "$pid" 2>/dev/null || true) | tail -n +2 | wc -l | tr -d ' ')
    samples=$((samples + 1))
    socket_rows=$((socket_rows + rows))
    if (( rows > 0 )); then
        with_sockets=$((with_sockets + 1))
        (lsof -nP -a -i -p "$pid" 2>/dev/null || true) >> "$out/network.log"
    fi
    sleep 1
done
# Launch argument domain overrides avoid rewriting persistent user preferences.
capture() {
    local shot=$1 hand=$2 theme=$3
    shift 3
    local launch_line
    launch_line=$(xcrun simctl launch --terminate-running-process "$device" "$bundle" -leftHand "$hand" -appTheme "$theme" "$@")
    local shot_pid=${launch_line##*: }
    sleep 4
    if [[ ! "$shot_pid" =~ ^[0-9]+$ ]] || ! kill -0 "$shot_pid" 2>/dev/null; then
        echo "FAIL q05 runtime: app exited before screenshot $shot" >&2
        exit 1
    fi
    xcrun simctl io "$device" screenshot "$out/$shot.png" >/dev/null
    [[ -s "$out/$shot.png" ]] || {
        echo "FAIL q05 runtime: empty screenshot $shot.png" >&2
        exit 1
    }
}
capture left-hand YES dark --show-edge-tool
capture right-hand NO dark --show-edge-tool
capture light-pad NO light --show-inspector --show-pad
capture dark-pad NO dark --show-model-pad
capture system-light NO system --show-inspector --show-pad
capture light-canvas NO light --show-workspace
capture rotated NO dark --show-rotated-dimensions
capture extrude-keypad NO dark --show-extrude-keypad
xcrun simctl launch --terminate-running-process "$device" "$bundle" >/dev/null
echo "AUDIT q05 runtime socketsSamples=$samples socketRows=$socket_rows samplesWithSockets=$with_sockets idleOnly=1"
echo "AUDIT q05 screenshots=$out humanLeftHand=0 humanTheme=0 voiceOverAudit=0"
[[ "$socket_rows" == 0 ]]
