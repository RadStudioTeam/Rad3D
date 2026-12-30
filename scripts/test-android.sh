#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Build-independent Android M2 verification. Uses an already running device
# when present; otherwise boots the rad3d-m2-api35 arm64 emulator headlessly.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"

sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/opt/homebrew/share/android-commandlinetools}}"
jdk="${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}"
adb="${ADB:-$sdk/platform-tools/adb}"
emulator="${ANDROID_EMULATOR:-$sdk/emulator/emulator}"
avd="${RAD3D_AVD:-rad3d-m2-api35}"
apk="${1:-$root/build/android/Rad3D-debug.apk}"
out="$root/build/android"
package="org.rad3d.android"
activity="$package/.MainActivity"

export JAVA_HOME="$jdk"
export ANDROID_HOME="$sdk"
export ANDROID_SDK_ROOT="$sdk"
export PATH="$jdk/bin:$sdk/platform-tools:$sdk/emulator:$PATH"

mkdir -p "$out"
if [[ ! -f "$apk" ]]; then
    echo "Missing $apk; run scripts/build-android.sh all first." >&2
    exit 1
fi
if ! unzip -l "$apk" | grep -F 'lib/arm64-v8a/librad3d_android.so' >/dev/null; then
    echo "APK is missing lib/arm64-v8a/librad3d_android.so" >&2
    exit 1
fi
if ! unzip -l "$apk" | grep -F 'lib/arm64-v8a/libc++_shared.so' >/dev/null; then
    echo "APK is missing lib/arm64-v8a/libc++_shared.so" >&2
    exit 1
fi

serial="${ANDROID_SERIAL:-}"
started=0
emu_pid=""
cleanup() {
    if [[ "$started" == 1 && "${RAD3D_KEEP_EMULATOR:-0}" != 1 && -n "${serial:-}" ]]; then
        "$adb" -s "$serial" emu kill >/dev/null 2>&1 || true
        if [[ -n "$emu_pid" ]]; then wait "$emu_pid" 2>/dev/null || true; fi
    fi
}
trap cleanup EXIT

if [[ -z "$serial" ]]; then
    serial="$("$adb" devices | awk 'NR>1 && $2=="device" {print $1; exit}')"
fi
if [[ -z "$serial" ]]; then
    if ! "$emulator" -list-avds | grep -Fx "$avd" >/dev/null; then
        echo "No Android device and AVD '$avd' is missing." >&2
        echo "Create it with: avdmanager create avd -n $avd -k 'system-images;android-35;google_apis;arm64-v8a' -d medium_tablet" >&2
        exit 1
    fi
    echo "Starting headless AVD $avd..."
    "$emulator" -avd "$avd" -no-window -no-audio -no-boot-anim \
        -gpu swiftshader_indirect -no-snapshot > "$out/emulator.log" 2>&1 &
    emu_pid=$!
    started=1
    "$adb" start-server >/dev/null
    for ((attempt = 0; attempt < 180; ++attempt)); do
        serial="$("$adb" devices | awk 'NR>1 && $2=="device" {print $1; exit}')"
        if [[ -n "$serial" ]]; then
            boot="$("$adb" -s "$serial" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r' || true)"
            if [[ "$boot" == 1 ]]; then break; fi
        fi
        if ! kill -0 "$emu_pid" 2>/dev/null; then
            echo "Emulator exited before boot:" >&2
            tail -40 "$out/emulator.log" >&2
            exit 1
        fi
        sleep 2
    done
    boot="$("$adb" -s "$serial" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r' || true)"
    if [[ "$boot" != 1 ]]; then
        echo "Android emulator did not finish booting." >&2
        tail -40 "$out/emulator.log" >&2
        exit 1
    fi
fi

echo "Using Android device $serial"
{
    echo "model=$("$adb" -s "$serial" shell getprop ro.product.model | tr -d '\r')"
    echo "product=$("$adb" -s "$serial" shell getprop ro.product.device | tr -d '\r')"
    echo "android=$("$adb" -s "$serial" shell getprop ro.build.version.release | tr -d '\r')"
    echo "sdk=$("$adb" -s "$serial" shell getprop ro.build.version.sdk | tr -d '\r')"
    echo "abi=$("$adb" -s "$serial" shell getprop ro.product.cpu.abi | tr -d '\r')"
    echo "wm_size=$("$adb" -s "$serial" shell wm size | tr -d '\r')"
    echo "wm_density=$("$adb" -s "$serial" shell wm density | tr -d '\r')"
} > "$out/device-info.txt"
cat "$out/device-info.txt"

if [[ "$started" == 1 || "$serial" == emulator-* ]]; then
    "$adb" -s "$serial" shell settings put global window_animation_scale 0 >/dev/null
    "$adb" -s "$serial" shell settings put global transition_animation_scale 0 >/dev/null
    "$adb" -s "$serial" shell settings put global animator_duration_scale 0 >/dev/null
fi
"$adb" -s "$serial" install -r "$apk" > "$out/adb-install.log"
echo "Installed $apk"

report_path="$out/m2-report.txt"
"$adb" -s "$serial" shell am force-stop "$package"
"$adb" -s "$serial" shell run-as "$package" rm -f files/m2-report.txt files/ui-report.txt >/dev/null 2>&1 || true
# Two otherwise editable sketches verify the document guard independently
# of the normal per-sketch read-only rule for a feature's hidden input.
python3 -B - "$root/tests/fixtures/arch-p1.1-broken.rad3d" "$out/p25-guard.rad3d" <<'FIXTURE'
import json, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as src, zipfile.ZipFile(sys.argv[2], "w") as dst:
    def put(name, data):
        # Match the deterministic ZIP32 STORE header expected by archive.cpp.
        entry = zipfile.ZipInfo(name)
        entry.create_system = 0
        dst.writestr(entry, data)
        entry.external_attr = 0
    manifest = json.loads(src.read("manifest.json"))
    for name in src.namelist():
        if name != "manifest.json":
            put(name, src.read(name))
    for index in (2, 3):
        manifest["sketches"].append({"id": index, "name": f"Independent {index}", "visible": True})
        sketch = json.loads(src.read("sketches/1.json"))
        for profile in sketch["profiles"]:
            for element in [profile, *profile["segments"]]:
                element["elementId"] = manifest["elementFloor"]
                manifest["elementFloor"] = str(int(manifest["elementFloor"]) + 1)
        put(f"sketches/{index}.json", json.dumps(sketch))
    manifest["nextSketchId"] = 4
    put("manifest.json", json.dumps(manifest))
FIXTURE
"$adb" -s "$serial" shell -T "run-as $package sh -c 'mkdir -p files && cat > files/p25-guard.rad3d'" \
    < "$out/p25-guard.rad3d"
"$adb" -s "$serial" shell am start -W -n "$activity" --es mode verify > "$out/verify-start.log" 2>&1
report=""
for ((attempt = 0; attempt < 120; ++attempt)); do
    report="$("$adb" -s "$serial" shell run-as "$package" cat files/m2-report.txt 2>/dev/null | tr -d '\r' || true)"
    if [[ "$report" == PASS* || "$report" == FAIL* ]]; then break; fi
    sleep 0.5
done
printf '%s\n' "$report" > "$report_path"
cat "$report_path"
if [[ -z "$report" || "$report" == FAIL* ]]; then
    "$adb" -s "$serial" logcat -d -s AndroidRuntime:E Rad3D:E | tail -80 >&2 || true
    exit 1
fi
for expected in \
    'PASS p25 readOnly=1 broken=2 editBlocked=1 saveBlocked=1 sourceUnchanged=1 switch=1' \
    'PASS m2 load=1' 'PASS m3 selection=1 measure=1' \
    'PASS m3 motion=1 edit=1 recognition=1 slot=1' 'PASS m4 solid3d=1' \
    'PASS m2 core=1' 'PASS m2 dependencyGraph=1' 'PASS m2 affectedFeatures=1' 'PASS m2 readScope=1' 'PASS m2 preview=1' 'PASS m2 commit=1' \
    'PASS m2 reopen=1' 'PASS m2 undo=1' 'PASS m2 cancel=1' 'PASS m2 stale=abort'; do
    if ! grep -Fq "$expected" "$report_path"; then
        echo "Missing report assertion: $expected" >&2
        exit 1
    fi
done

"$adb" -s "$serial" shell am force-stop "$package"
"$adb" -s "$serial" shell am start -W -n "$activity" --es mode ui > "$out/ui-start.log" 2>&1
ui_report=""
for ((attempt = 0; attempt < 120; ++attempt)); do
    ui_report="$("$adb" -s "$serial" shell run-as "$package" cat files/ui-report.txt 2>/dev/null | tr -d '\r' || true)"
    if [[ "$ui_report" == PASS* || "$ui_report" == FAIL* ]]; then break; fi
    sleep 0.5
done
printf '%s\n' "$ui_report" > "$out/ui-report.txt"
cat "$out/ui-report.txt"
if [[ "$ui_report" != 'PASS ui stylus=1 history=1 cancel=1 pointer=1 transform=1'* ]]; then
    "$adb" -s "$serial" logcat -d -s AndroidRuntime:E Rad3D:E | tail -120 >&2 || true
    exit 1
fi
sleep 1
"$adb" -s "$serial" exec-out screencap -p > "$out/m2-ui.png"
if [[ ! -s "$out/m2-ui.png" ]]; then
    echo "Screenshot capture failed." >&2
    exit 1
fi
file "$out/m2-ui.png"
"$adb" -s "$serial" shell run-as "$package" rm -f files/ui-cycle-report.txt >/dev/null 2>&1 || true
"$adb" -s "$serial" shell am force-stop "$package"
"$adb" -s "$serial" shell am start -W -n "$activity" --es mode ui-cycle > "$out/ui-cycle-start.log" 2>&1
cycle_report=""
for ((attempt = 0; attempt < 120; ++attempt)); do
    cycle_report="$("$adb" -s "$serial" shell run-as "$package" cat files/ui-cycle-report.txt 2>/dev/null | tr -d '\r' || true)"
    if [[ "$cycle_report" == PASS* || "$cycle_report" == FAIL* ]]; then break; fi
    sleep 0.5
done
printf '%s\n' "$cycle_report" > "$out/ui-cycle-report.txt"
cat "$out/ui-cycle-report.txt"
if [[ "$cycle_report" != 'PASS ui-sketch-cycle '* ]]; then
    "$adb" -s "$serial" logcat -d -s AndroidRuntime:E Rad3D:E | tail -120 >&2 || true
    exit 1
fi
echo "Android M2 verification passed. Reports are in $out"
