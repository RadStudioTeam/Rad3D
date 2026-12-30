#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Q01-first 100k-triangle / 60-second synthetic-camera viewport probe on one
# physical iPad. The app generates a closed UV-sphere STL in its temp dir,
# imports it as a mesh body, and samples actual MTKView draw timestamps.
# Usage: test-ipad-frame-large.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]
# IPAD-015 thresholds (overridable via MIN_FPS / MAX_P95_MS):
#   MIN_FPS default 59.0 (60 Hz display target 60 FPS with measurement jitter),
#   MAX_P95_MS default 20.0. Thresholds are enforced for custom SECONDS too.
# Optional env for automation: RAD3D_POLL_SECONDS (default 10),
# RAD3D_TIMEOUT_GRACE (seconds added to SECONDS for deadline, default 240).
# For a quick diagnostic only, RAD3D_ALLOW_SHORT_PROBE=1 permits SECONDS < 60;
# such output is not valid IPAD-015 acceptance evidence.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# < 2 || -z "$1" || -z "$2" ]]; then
    echo 'Usage: test-ipad-frame-large.sh DEVICE_UDID DEVELOPMENT_TEAM [SECONDS]' >&2
    exit 2
fi
device=$1
team=$2
seconds=${3:-60}
case "$seconds" in ''|*[!0-9]*) echo 'SECONDS must be a positive integer' >&2; exit 2 ;; esac
if (( seconds <= 0 )); then echo 'SECONDS must be > 0' >&2; exit 2; fi
if (( seconds < 60 )) && [[ "${RAD3D_ALLOW_SHORT_PROBE:-0}" != 1 ]]; then
    echo 'FAIL frame-large acceptance requires SECONDS >= 60; set RAD3D_ALLOW_SHORT_PROBE=1 only for a short diagnostic probe' >&2
    exit 2
fi
min_fps=${MIN_FPS:-59.0}
max_p95_ms=${MAX_P95_MS:-20.0}
poll_interval=${RAD3D_POLL_SECONDS:-10}
grace=${RAD3D_TIMEOUT_GRACE:-240}
bundle=org.rad3d.ipad
app=build/iphoneos/apps/ipad/Debug-iphoneos/Rad3D.app
run=$(uuidgen | tr '[:lower:]' '[:upper:]')
out="build/ipad-frame-large/$run"
mkdir -p "$out"

validate_frame_report() {
    python3 - "$1" "$min_fps" "$max_p95_ms" "$seconds" <<'PY'
import math
import sys

path, min_fps_raw, max_p95_raw, requested_raw = sys.argv[1:5]
try:
    min_fps = float(min_fps_raw)
    max_p95 = float(max_p95_raw)
except ValueError as exc:
    sys.exit(f"FAIL frame-large invalid threshold: {exc}")
if not (math.isfinite(min_fps) and math.isfinite(max_p95)) or min_fps < 0 or max_p95 < 0:
    sys.exit(f"FAIL frame-large thresholds must be finite and non-negative: {min_fps_raw}, {max_p95_raw}")
try:
    requested = float(requested_raw)
except ValueError as exc:
    sys.exit(f"FAIL frame-large invalid requested seconds: {exc}")
if not math.isfinite(requested) or requested <= 0:
    sys.exit(f"FAIL frame-large requested seconds must be positive and finite: {requested_raw}")

with open(path, encoding="utf-8", errors="replace") as handle:
    text = handle.read().strip()
if not text.startswith("PASS frameRateLarge ") or "FAIL" in text:
    sys.exit(f"FAIL frame-large report is not a clean PASS frameRateLarge line: {text[:200]!r}")
fields = {}
for token in text.split():
    if "=" in token:
        key, value = token.split("=", 1)
        fields[key] = value
for key in ("fps", "p95ms", "triangles", "seconds"):
    if key not in fields:
        sys.exit(f"FAIL frame-large report missing {key}: {text}")
try:
    fps = float(fields["fps"])
    p95 = float(fields["p95ms"])
    triangles = float(fields["triangles"])
    seconds_reported = float(fields["seconds"])
except ValueError as exc:
    sys.exit(f"FAIL frame-large non-numeric metrics: {exc}")
for name, value in (("fps", fps), ("p95ms", p95), ("triangles", triangles), ("seconds", seconds_reported)):
    if not math.isfinite(value):
        sys.exit(f"FAIL frame-large {name} is not finite: {value}")
if triangles < 99000:
    sys.exit(f"FAIL frame-large triangles={triangles:g} < 99000")
if fps < min_fps:
    sys.exit(f"FAIL frame-large fps={fps:g} < MIN_FPS={min_fps:g}")
if p95 > max_p95:
    sys.exit(f"FAIL frame-large p95ms={p95:g} > MAX_P95_MS={max_p95:g}")
min_seconds = max(0.0, 0.99 * requested - 2.0)
if seconds_reported < min_seconds:
    sys.exit(f"FAIL frame-large seconds={seconds_reported:g} below minimum {min_seconds:g} for requested {requested:g}s")
print(f"CHECK frameRateLarge thresholds ok fps={fps:g}>={min_fps:g} p95ms={p95:g}<={max_p95:g} triangles={triangles:g} seconds={seconds_reported:g}>={min_seconds:g}")
PY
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

xcodebuild -project build/iphoneos/Rad3D.xcodeproj -scheme Rad3D \
    -configuration Debug -destination "platform=iOS,id=$device" \
    -allowProvisioningUpdates -allowProvisioningDeviceRegistration \
    DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic \
    'SWIFT_ACTIVE_COMPILATION_CONDITIONS=$(inherited) RAD3D_DEVICE_TEST' -quiet build
codesign --verify "$app"
xcrun devicectl device install app --device "$device" "$app"
xcrun devicectl device process launch --device "$device" --terminate-existing \
    --environment-variables "{\"RAD3D_RUN_ID\":\"$run\",\"RAD3D_FRAME_SECONDS\":\"$seconds\"}" \
    "$bundle" --verify-frame-rate-large
echo "frame-large started run=$run seconds=$seconds out=$out minFps=$min_fps maxP95Ms=$max_p95_ms"
deadline=$(( $(date +%s) + seconds + grace ))
misses=0
while true; do
    if xcrun devicectl device copy from --device "$device" \
        --domain-type appDataContainer --domain-identifier "$bundle" \
        --source "tmp/frame-rate-$run.txt" --destination "$out/frame-rate.txt" \
        >"$out/copy.log" 2>&1; then
        cat "$out/frame-rate.txt"
        if validate_frame_report "$out/frame-rate.txt"; then
            echo "$out"
            exit 0
        fi
        echo "FAIL frame-large probe report rejected ($out/frame-rate.txt)" >&2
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
            echo "FAIL frame-large app process exited before report was produced" >&2
            exit 1
        fi
    fi
    if (( $(date +%s) > deadline )); then
        echo "FAIL frame-large timed out waiting for report" >&2
        exit 1
    fi
    sleep "$poll_interval"
done
