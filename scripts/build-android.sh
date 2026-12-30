#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Build the M2 Android arm64 client from the same top-level CMake source as
# the iPad core. Dependencies live under .deps; build outputs stay under build/.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"

sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/opt/homebrew/share/android-commandlinetools}}"
jdk="${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$sdk/ndk/${RAD3D_NDK_VERSION:-27.0.12077973}}}"
rapidjson="${RAPIDJSON_INCLUDE_DIR:-/opt/homebrew/include}"
gradle="${RAD3D_GRADLE:-$root/.deps/gradle/gradle-8.9/bin/gradle}"
[[ -x "$gradle" ]] || gradle="$root/apps/android/gradlew"

if [[ ! -x "$jdk/bin/java" ]]; then
    echo "JDK 17 is required. Set JAVA_HOME (for example /opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home)." >&2
    exit 1
fi
if [[ ! -f "$ndk/build/cmake/android.toolchain.cmake" ]]; then
    echo "Android NDK 27 is required. Set ANDROID_NDK_HOME or RAD3D_NDK_VERSION." >&2
    exit 1
fi
if [[ ! -f "$rapidjson/rapidjson/document.h" ]]; then
    echo "RapidJSON headers are required. Set RAPIDJSON_INCLUDE_DIR." >&2
    exit 1
fi
if [[ ! -x "$gradle" ]]; then
    echo "Gradle 8.9 is required. Put it in .deps/gradle/gradle-8.9 or set RAD3D_GRADLE." >&2
    exit 1
fi

export JAVA_HOME="$jdk"
export ANDROID_HOME="$sdk"
export ANDROID_SDK_ROOT="$sdk"
export ANDROID_NDK_HOME="$ndk"
export ANDROID_NDK_ROOT="$ndk"
export RAPIDJSON_INCLUDE_DIR="$rapidjson"
export GRADLE_USER_HOME="${GRADLE_USER_HOME:-$root/.deps/gradle-home}"
export PATH="$jdk/bin:$sdk/platform-tools:$sdk/emulator:$PATH"

toolchain="$ndk/build/cmake/android.toolchain.cmake"
android_flags=(
    -DCMAKE_TOOLCHAIN_FILE="$toolchain"
    -DANDROID_ABI=arm64-v8a
    -DANDROID_PLATFORM=android-26
    -DANDROID_STL=c++_shared
    -DCMAKE_BUILD_TYPE=Release
)
occt_build="$root/build/occt-android-arm64"
occt_prefix="$root/.deps/android-arm64"
occt_src="$root/.deps/OCCT-83f9abe9477af36e4ca218e1468068aed052779f"
occt_archive="$root/.deps/occt-83f9abe9477af36e4ca218e1468068aed052779f.tar.gz"
occt_digest="bfa7135a86b3c88db174637e5aa5eda72a32a21951b14ae82c79df6d7ffd4d8b"

prepare_occt_source() {
    if [[ ! -f "$occt_archive" ]]; then
        curl -fsSL --retry 2 \
            "https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/83f9abe9477af36e4ca218e1468068aed052779f" \
            -o "$occt_archive.part"
        mv "$occt_archive.part" "$occt_archive"
    fi
    echo "$occt_digest  $occt_archive" | shasum -a 256 -c -
    if [[ ! -d "$occt_src" ]]; then
        staging="$(mktemp -d "$root/.deps/extract.XXXXXX")"
        tar -xzf "$occt_archive" -C "$staging"
        mv "$staging/OCCT-83f9abe9477af36e4ca218e1468068aed052779f" "$occt_src"
        rmdir "$staging"
    fi
}

build_interaction() {
    mkdir -p "$root/build"
    cmake -S "$root" -B "$root/build/android-interaction" -G "Unix Makefiles" \
        "${android_flags[@]}" -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=OFF
    cmake --build "$root/build/android-interaction" --target rad3d_interaction \
        --parallel "${RAD3D_JOBS:-4}"
    echo "Android arm64 interaction library: $root/build/android-interaction/librad3d_interaction.a"
}

build_occt() {
    prepare_occt_source
    if [[ ! -f "$occt_build/CMakeCache.txt" ]]; then
        cmake -S "$occt_src" -B "$occt_build" -G "Unix Makefiles" \
            "${android_flags[@]}" \
            -DCMAKE_INSTALL_PREFIX="$occt_prefix" -DINSTALL_DIR="$occt_prefix" \
            -DINSTALL_DIR_LAYOUT=Unix -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON \
            -DBUILD_LIBRARY_TYPE=Static -DBUILD_RELEASE_DISABLE_EXCEPTIONS=OFF \
            -DBUILD_USE_PCH=ON -DBUILD_MODULE_Draw=OFF -DBUILD_MODULE_Visualization=OFF \
            -DBUILD_MODULE_ApplicationFramework=OFF -DBUILD_MODULE_DataExchange=OFF \
            -DBUILD_MODULE_ModelingAlgorithms=OFF -DBUILD_MODULE_ModelingData=OFF \
            -DBUILD_ADDITIONAL_TOOLKITS="TKPrim TKBO TKFillet TKOffset TKDESTEP TKDESTL TKMesh" \
            -DUSE_FREETYPE=OFF -DUSE_TK=OFF -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG"
    fi
    cmake --build "$occt_build" --parallel "${RAD3D_JOBS:-4}" --target install
    echo "Android arm64 OCCT prefix: $occt_prefix"
}

build_app() {
    if [[ ! -f "$occt_build/CMakeCache.txt" ]]; then
        echo "Run '$0 occt' before building the app." >&2
        exit 1
    fi
    (
        cd "$root/apps/android"
        "$gradle" --no-daemon assembleDebug
    )
    mkdir -p "$root/build/android"
    cp "$root/apps/android/app/build/outputs/apk/debug/app-debug.apk" \
        "$root/build/android/Rad3D-debug.apk"
    echo "Android APK: $root/build/android/Rad3D-debug.apk"
}

case "${1:-all}" in
    all)
        build_interaction
        build_occt
        build_app
        ;;
    interaction) build_interaction ;;
    occt) build_occt ;;
    app) build_app ;;
    *)
        echo "Usage: build-android.sh [all|interaction|occt|app]" >&2
        exit 2
        ;;
esac
