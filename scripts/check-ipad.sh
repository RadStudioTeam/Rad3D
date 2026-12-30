#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Read-only host checks. No downloads, device access or signing changes.
set -u
failed=0
check() {
    local label="$1" result
    shift
    if result=$("$@" 2>&1); then
        printf '[OK]   %s · %s\n' "$label" "${result%%$'\n'*}"
    else
        printf '[FAIL] %s · %s\n' "$label" "${result%%$'\n'*}"
        failed=1
    fi
}
if [[ $(uname -s) != Darwin ]]; then
    echo '需要 macOS 主机'
    exit 1
fi
check '主机架构' uname -m
check '开发目录' xcode-select -p
check Xcode xcodebuild -version
check Swift xcrun swiftc --version
check 'Apple Clang' xcrun clang++ --version
for sdk in iphoneos iphonesimulator; do
    check "$sdk SDK" xcrun --sdk "$sdk" --show-sdk-path
done
cmake_version() {
    local version major minor
    version=$(cmake --version) || return 1
    echo "${version%%$'\n'*}"
    [[ $version =~ ^cmake[[:space:]]version[[:space:]]([0-9]+)\.([0-9]+) ]] || return 1
    major=${BASH_REMATCH[1]}
    minor=${BASH_REMATCH[2]}
    (( major > 3 || (major == 3 && minor >= 25) ))
}
check 'CMake >= 3.25' cmake_version
echo '仅检查主机工具。OCCT、RapidJSON、zlib、模拟器运行时和真机签名需另行验证。'
exit "$failed"
