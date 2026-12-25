#!/bin/bash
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
case "$seconds" in ''|*[!0-9]*) echo 'SECONDS must be a positive integer' >&2; exit 2 ;; esac
if (( seconds <= 0 )); then echo 'SECONDS must be > 0' >&2; exit 2; fi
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
    python3 - "$1" "$report_prefix" "$seconds" <<'PY'
import math
import sys

path, prefix, requested_raw = sys.argv[1:4]
requested = float(requested_raw)
effective_requested = min(max(requested, 5.0), 3600.0)
with open(path, encoding="utf-8", errors="replace") as handle:
    text = handle.read().strip()
if not text.startswith(prefix) or "FAIL" in text:
    sys.exit(f"FAIL soak report is not a clean {prefix!r} report: {text[:200]!r}")
fields = {}
for token in text.split():
    if "=" in token:
        key, value = token.split("=", 1)
        fields[key] = value
if "seconds" not in fields:
    sys.exit("FAIL soak report missing seconds")
try:
    elapsed = float(fields["seconds"])
except ValueError as exc:
    sys.exit(f"FAIL soak non-numeric seconds: {exc}")
if not math.isfinite(elapsed) or elapsed <= 0:
    sys.exit(f"FAIL soak seconds must be positive and finite, got {elapsed}")
min_elapsed = max(0.0, 0.99 * effective_requested - 2.0)
if elapsed < min_elapsed:
    sys.exit(f"FAIL soak seconds={elapsed:g} below minimum {min_elapsed:g} for requested {requested:g}s")
required_one = ["autoSaveUnder5", "undo30", "redo30"]
if prefix == "PASS mixedSoak ":
    required_one.append("footprintPlateauOk")
for key in required_one:
    if fields.get(key) != "1":
        sys.exit(f"FAIL soak requires {key}=1, got {fields.get(key)!r}")
if prefix == "PASS mixedSoak ":
    numeric_nonnegative = (
        "residentBaselineMB", "residentPeakMB", "residentEndMB",
        "physFootprintBaselineMB", "physFootprintPeakMB", "physFootprintEndMB",
        "maxAutoSaveSeconds", "maxAutoSaveWriteSeconds", "maxCommitToSaveStartSeconds",
    )
    for key in numeric_nonnegative:
        if key not in fields:
            sys.exit(f"FAIL mixedSoak missing {key}")
        try:
            value = float(fields[key])
        except ValueError:
            sys.exit(f"FAIL mixedSoak non-numeric {key}: {fields[key]!r}")
        if not math.isfinite(value) or value < 0:
            sys.exit(f"FAIL mixedSoak {key} must be finite and non-negative, got {fields[key]!r}")
    for key in ("maxAutoSaveSeconds", "maxAutoSaveWriteSeconds", "maxCommitToSaveStartSeconds"):
        if float(fields[key]) >= 5:
            sys.exit(f"FAIL mixedSoak {key}={fields[key]} must be < 5 seconds")
    for key, minimum in (("expectedRejects", 3), ("lifecycleNotifications", 4),
                         ("reopens", 1), ("exportReadbacks", 1),
                         ("checkpoints", 1), ("recoveryChecks", 1), ("edits", 1)):
        try:
            value = float(fields.get(key, "nan"))
        except ValueError:
            value = float("nan")
        if not math.isfinite(value) or value < minimum:
            sys.exit(f"FAIL mixedSoak requires {key}>={minimum}, got {fields.get(key)!r}")
print(f"CHECK soak report ok seconds={elapsed:g}>={min_elapsed:g} " +
      " ".join(f"{key}=1" for key in required_one))
PY
}

process_state() {
    # 0 = running, 1 = confirmed absent (query succeeded), 2 = query failed.
    local listing
    if listing=$(xcrun devicectl device info processes --device "$device" 2>/dev/null); then
        if printf '%s\n' "$listing" | grep -Eq '(^|[[:space:]])Rad3D([[:space:]]|$)|org\.rad3d\.ipad'; then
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
