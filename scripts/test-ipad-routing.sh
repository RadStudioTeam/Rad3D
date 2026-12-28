#!/bin/bash
# Exercise the installed simulator build in two languages, with a fresh project namespace each time.
set -euo pipefail
device=${1:-booted}
bundle=org.rad3d.ipad
container=$(xcrun simctl get_app_container "$device" "$bundle" data)
for language in en zh-Hans; do
    run=$(uuidgen)
    report="$container/tmp/document-routing-$run.txt"
    SIMCTL_CHILD_RAD3D_RUN_ID="$run" xcrun simctl launch --terminate-running-process \
        "$device" "$bundle" --verify-document-routing -AppleLanguages "($language)" -AppleLocale fr_FR
    for ((attempt=0; attempt<180; ++attempt)); do
        if [[ -f "$report" ]]; then break; fi
        sleep 0.5
    done
    [[ -s "$report" ]] || { echo "Missing document routing report ($language)" >&2; exit 1; }
    result=$(<"$report")
    echo "$result"
    [[ "$result" == "PASS documentRouting language=$language "* ]] || exit 1

    run=$(uuidgen)
    report="$container/tmp/reference-diagnostic-$run.txt"
    SIMCTL_CHILD_RAD3D_RUN_ID="$run" xcrun simctl launch --terminate-running-process \
        "$device" "$bundle" --verify-reference-diagnostic --verify-rebind -AppleLanguages "($language)"
    for ((attempt=0; attempt<80; ++attempt)); do
        if [[ -f "$report" ]]; then break; fi
        sleep 0.5
    done
    [[ -s "$report" ]] || { echo "Missing reference diagnostic ($language)" >&2; exit 1; }
    result=$(<"$report")
    echo "$language $result"
    [[ "$result" == "PASS rebind cancel=1 ambiguous=1 confirm=1 reopen=1 undo=1 redo=1" ]] || exit 1
done
