#!/bin/bash
# Runtime Q05 evidence on the booted simulator: sample network sockets of the
# idle app via lsof, and capture left-hand/right-hand toolbar screenshots.
# This is not airplane-mode, packet capture, VoiceOver, or human acceptance.
set -euo pipefail
cd "$(dirname "$0")/.."
bundle=org.rad3d.ipad
out=build/m29-q05-runtime
mkdir -p "$out"
: > "$out/network.log"
xcrun simctl terminate booted "$bundle" >/dev/null 2>&1 || true
xcrun simctl launch booted "$bundle" >/dev/null
sleep 4
pid=$(pgrep -f 'Rad3DiPad.app/Rad3DiPad' | head -1 || true)
if [[ -z "$pid" ]]; then
    echo "FAIL q05 runtime: simulator app process not found" >&2
    exit 1
fi
samples=0
socket_rows=0
with_sockets=0
for _ in $(seq 1 10); do
    rows=$( (lsof -nP -a -i -p "$pid" 2>/dev/null || true) | tail -n +2 | wc -l | tr -d ' ')
    samples=$((samples + 1))
    socket_rows=$((socket_rows + rows))
    if (( rows > 0 )); then
        with_sockets=$((with_sockets + 1))
        (lsof -nP -a -i -p "$pid" 2>/dev/null || true) >> "$out/network.log"
    fi
    sleep 1
done
xcrun simctl spawn booted defaults write "$bundle" leftHand -bool true
xcrun simctl terminate booted "$bundle" >/dev/null 2>&1 || true
xcrun simctl launch booted "$bundle" >/dev/null
sleep 4
xcrun simctl io booted screenshot "$out/left-hand.png" >/dev/null
xcrun simctl spawn booted defaults write "$bundle" leftHand -bool false
xcrun simctl terminate booted "$bundle" >/dev/null 2>&1 || true
xcrun simctl launch booted "$bundle" >/dev/null
sleep 4
xcrun simctl io booted screenshot "$out/right-hand.png" >/dev/null
echo "AUDIT q05 runtime socketsSamples=$samples socketRows=$socket_rows samplesWithSockets=$with_sockets idleOnly=1"
echo "AUDIT q05 runtime screenshots leftHand=$out/left-hand.png rightHand=$out/right-hand.png humanLeftHand=0"
