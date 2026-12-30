#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# M4 cross-platform .rad3d round trip. Requires a booted iPad simulator and
# an Android device/emulator (or boots the rad3d-m2-api35 AVD). Each platform
# uses only the shared core/C ABI to create, edit, save and reopen the other
# platform's file; no UI editing is simulated here.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"

sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/opt/homebrew/share/android-commandlinetools}}"
adb="${ADB:-$sdk/platform-tools/adb}"
emulator="${ANDROID_EMULATOR:-$sdk/emulator/emulator}"
avd="${RAD3D_AVD:-rad3d-m2-api35}"
out="$root/build/interop"
mkdir -p "$out"

export ANDROID_HOME="$sdk"
export ANDROID_SDK_ROOT="$sdk"
export PATH="$sdk/platform-tools:$sdk/emulator:$PATH"

sim="${IPAD_SIMULATOR:-booted}"
app="$root/build/iphonesimulator/apps/ipad/Release-iphonesimulator/Rad3D.app"
bundle=org.rad3d.ipad
if ! xcrun simctl list devices booted | grep -q Booted; then
    echo "No booted iPad simulator; boot one and rerun." >&2
    exit 1
fi
if [[ ! -d "$app" ]]; then
    echo "Missing $app; build the iphonesimulator Rad3D target first." >&2
    exit 1
fi
xcrun simctl install "$sim" "$app"
container="$(xcrun simctl get_app_container "$sim" "$bundle" data)"
ios_dir="$container/tmp/m4-interop"
mkdir -p "$ios_dir"

started=0
emu_pid=""
serial="${ANDROID_SERIAL:-}"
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
"$adb" -s "$serial" install -r "$root/build/android/Rad3D-debug.apk" > "$out/adb-install.log"

ipad_run() {
    local action="$1" input="$2" output="$3" name="$4"
    rm -f "$ios_dir/$name"
    if [[ -n "$output" ]]; then rm -f "$output" "$output.lock"; fi
    SIMCTL_CHILD_RAD3D_INTEROP_ACTION="$action" \
    SIMCTL_CHILD_RAD3D_INTEROP_IN="$input" \
    SIMCTL_CHILD_RAD3D_INTEROP_OUT="$output" \
    SIMCTL_CHILD_RAD3D_INTEROP_REPORT="$ios_dir/$name" \
        xcrun simctl launch --terminate-running-process "$sim" "$bundle" --verify-interop >/dev/null
    for ((attempt = 0; attempt < 120; ++attempt)); do
        [[ -f "$ios_dir/$name" ]] && break
        sleep 0.25
    done
    if [[ ! -f "$ios_dir/$name" ]]; then
        echo "Missing iPad interop report $name" >&2
        exit 1
    fi
    cp "$ios_dir/$name" "$out/$name"
    cat "$out/$name"
    echo
}

android_put() {
    local host="$1" name="$2"
    "$adb" -s "$serial" push "$host" "/data/local/tmp/rad3d-m4-$name" >/dev/null
    "$adb" -s "$serial" shell "cat /data/local/tmp/rad3d-m4-$name | run-as org.rad3d.android sh -c 'cat > files/$name'"
}

android_get() {
    local name="$1" host="$2"
    "$adb" -s "$serial" exec-out run-as org.rad3d.android cat "files/$name" > "$host"
}

android_run() {
    local action="$1" input="$2" output="$3" name="$4"
    "$adb" -s "$serial" shell am force-stop org.rad3d.android
    if [[ "${5:-}" == collision ]]; then
        "$adb" -s "$serial" shell run-as org.rad3d.android rm -f files/interop-report.txt
    else
        "$adb" -s "$serial" shell run-as org.rad3d.android rm -f files/interop-report.txt ${output:+"files/$output"}
    fi
    local args=(--es mode interop --ei action "$action")
    [[ -n "$input" ]] && args+=(--es input "$input")
    [[ -n "$output" ]] && args+=(--es output "$output")
    "$adb" -s "$serial" shell am start -W -n org.rad3d.android/.MainActivity "${args[@]}" >/dev/null
    local report=""
    for ((attempt = 0; attempt < 120; ++attempt)); do
        report="$("$adb" -s "$serial" shell run-as org.rad3d.android cat files/interop-report.txt 2>/dev/null | tr -d '\r' || true)"
        [[ -n "$report" ]] && break
        sleep 0.25
    done
    printf '%s\n' "$report" | tee "$out/$name" >/dev/null
    cat "$out/$name"
    echo
    if [[ "${5:-}" == collision ]]; then
        [[ "$report" == "FAIL Project name already exists" ]] || { echo "Expected Android name conflict" >&2; exit 1; }
        echo "PASS Android duplicate creation rejected"
    else
        [[ "$report" == PASS* ]] || { echo "Android interop failed ($name)" >&2; exit 1; }
    fi
}

# 1. iPad creates the blank stage-1 plate.
ipad_run create "" "$ios_dir/A-ipad.rad3d" ipad-create.txt
cp "$ios_dir/A-ipad.rad3d" "$out/A-ipad.rad3d"
# 2. Android opens the iPad file, bores the hole, saves stage 2.
android_put "$out/A-ipad.rad3d" A-ipad.rad3d
android_run 1 A-ipad.rad3d B-android.rad3d android-edit.txt
android_get B-android.rad3d "$out/B-android.rad3d"
# 3. iPad opens Android's stage 2, rounds the corners, saves stage 3.
cp "$out/B-android.rad3d" "$ios_dir/B-android.rad3d"
ipad_run edit "$ios_dir/B-android.rad3d" "$ios_dir/C-ipad.rad3d" ipad-edit.txt
cp "$ios_dir/C-ipad.rad3d" "$out/C-ipad.rad3d"
# 4. Android verifies and re-saves the iPad-edited stage 3 as D.
android_put "$out/C-ipad.rad3d" C-ipad.rad3d
android_run 2 C-ipad.rad3d "" android-verify-C.txt
android_run 3 C-ipad.rad3d D-android.rad3d android-resave.txt
android_get D-android.rad3d "$out/D-android.rad3d"
# 5. iPad reopens D.
cp "$out/D-android.rad3d" "$ios_dir/D-android.rad3d"
ipad_run verify "$ios_dir/D-android.rad3d" "" ipad-verify-D.txt
# 6. Android creates a new baseline E; iPad opens it.
android_run 0 "" E-android.rad3d android-create.txt
android_get E-android.rad3d "$out/E-android.rad3d"
android_run 0 "" E-android.rad3d android-collision.txt collision
android_get E-android.rad3d "$out/E-after-conflict.rad3d"
cmp "$out/E-android.rad3d" "$out/E-after-conflict.rad3d"
cp "$out/E-android.rad3d" "$ios_dir/E-android.rad3d"
ipad_run verify "$ios_dir/E-android.rad3d" "" ipad-verify-E.txt

grep -Fq "stage=1 body=1 volume=24000.000000 revision=1" "$out/ipad-create.txt"
grep -Fq "stage=2 body=1 volume=23528.761102 revision=2" "$out/android-edit.txt"
grep -Fq "stage=3 body=1 volume=23482.407105 revision=3" "$out/ipad-edit.txt"
grep -Fq "stage=3 body=1 volume=23482.407105 revision=3" "$out/android-verify-C.txt"
grep -Fq "stage=3 body=1 volume=23482.407105 revision=3" "$out/android-resave.txt"
grep -Fq "stage=3 body=1 volume=23482.407105 revision=3" "$out/ipad-verify-D.txt"
grep -Fq "stage=1 body=1 volume=24000.000000 revision=1" "$out/android-create.txt"
grep -Fq "stage=1 body=1 volume=24000.000000 revision=1" "$out/ipad-verify-E.txt"

# Optional freeform (sketch + feature body) file from the latest iPad suite.
sample="$(ls -t "$root"/build/ipad-samples/*/自由建模验证.rad3d 2>/dev/null | head -1 || true)"
if [[ -n "$sample" ]]; then
    echo "Checking freeform iPad project on Android: $(dirname "$sample")"
    cp "$sample" "$out/F-ipad-freeform.rad3d"
    android_put "$out/F-ipad-freeform.rad3d" F-ipad-freeform.rad3d
    android_run 2 F-ipad-freeform.rad3d "" android-freeform-verify.txt
    android_run 3 F-ipad-freeform.rad3d G-android-freeform.rad3d android-freeform-resave.txt
    android_get G-android-freeform.rad3d "$out/G-android-freeform.rad3d"
    cp "$out/G-android-freeform.rad3d" "$ios_dir/G-android-freeform.rad3d"
    ipad_run verify "$ios_dir/G-android-freeform.rad3d" "" ipad-freeform-verify.txt
    grep -Fq "stage=0 body=1 volume=23482.407105" "$out/android-freeform-verify.txt"
    grep -Fq "body=1 volume=23482.407105" "$out/ipad-freeform-verify.txt"
fi

# A sweep must survive Android re-save as an editable feature, including both inputs.
ipad_run create-sweep "" "$ios_dir/H-sweep.rad3d" ipad-create-sweep.txt
android_put "$ios_dir/H-sweep.rad3d" H-sweep.rad3d
android_run 3 H-sweep.rad3d I-sweep.rad3d android-sweep-resave.txt
android_get I-sweep.rad3d "$out/I-sweep.rad3d"
cp "$out/I-sweep.rad3d" "$ios_dir/I-sweep.rad3d"
ipad_run verify-sweep "$ios_dir/I-sweep.rad3d" "" ipad-rebuild-sweep.txt
grep -Fq "body=1 volume=125.663706" "$out/android-sweep-resave.txt"
grep -Fq "body=1 volume=282.743339" "$out/ipad-rebuild-sweep.txt"

# TX12 runs only with the host verifier supplied by the transaction suite.
if [[ -n "${RAD3D_TX_HOST:-}" ]]; then
    verifier="$RAD3D_TX_HOST/rad3d_transactions_test"
    "$verifier" --tx-export "$out"
    for kind in whole cell; do
        cp "$out/$kind.rad3d" "$ios_dir/$kind.rad3d"
        ipad_run resave "$ios_dir/$kind.rad3d" "$ios_dir/$kind-ios.rad3d" "$kind-ios.txt"
        android_put "$ios_dir/$kind-ios.rad3d" "$kind-ios.rad3d"
        android_run 3 "$kind-ios.rad3d" "$kind-return.rad3d" "$kind-android.txt"
        android_get "$kind-return.rad3d" "$out/$kind-return.rad3d"
        cp "$out/$kind-return.rad3d" "$ios_dir/$kind-return.rad3d"
        ipad_run verify "$ios_dir/$kind-return.rad3d" "" "$kind-check.txt"
        grep -Fq "body=1 volume=24000.000000" "$out/$kind-check.txt"
    done
    "$verifier" --tx-reopen "$out"
fi

echo "M4 cross-platform interop passed. Files and reports: $out"
