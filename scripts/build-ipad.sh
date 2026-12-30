#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Run from any directory. Build for a single SDK or both, without device signing.
# Optional env:
#   RAPIDJSON_INCLUDE_DIR  RapidJSON header root (overrides automatic lookup)
#   RAD3D_BUILD_ROOT       App/OCCT build tree root (default: <repo>/build)
#   RAD3D_IPAD_CONFIG      Xcode app configuration (default: Release)
#   RAD3D_JOBS             Parallel OCCT build jobs (default: 4)
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
case "${1:-all}" in
    all) platforms=(iphonesimulator iphoneos) ;;
    macos-kernel) platforms=(macos) ;;
    iphoneos|iphonesimulator) platforms=("$1") ;;
    *) echo 'Usage: build-ipad.sh [iphonesimulator|iphoneos|all|macos-kernel]' >&2; exit 2 ;;
esac

if [[ -n "${RAPIDJSON_INCLUDE_DIR:-}" ]]; then
    rapid="$RAPIDJSON_INCLUDE_DIR"
elif [[ -d /opt/homebrew/opt/rapidjson/include ]]; then
    rapid=/opt/homebrew/opt/rapidjson/include
else
    brew_rapid="$(brew --prefix rapidjson 2>/dev/null || true)"
    if [[ -n "$brew_rapid" && -d "$brew_rapid/include" ]]; then
        rapid="$brew_rapid/include"
    else
        rapid=/usr/local/opt/rapidjson/include
    fi
fi
if [[ ! -f "$rapid/rapidjson/document.h" ]]; then
    echo "Install RapidJSON headers or set RAPIDJSON_INCLUDE_DIR (checked $rapid)" >&2
    exit 1
fi

build_root=${RAD3D_BUILD_ROOT:-$root/build}
case "$build_root" in
    /*) ;;
    *) build_root="$root/$build_root" ;;
esac
config=${RAD3D_IPAD_CONFIG:-Release}
mkdir -p "$build_root"

revision=83f9abe9477af36e4ca218e1468068aed052779f
digest=bfa7135a86b3c88db174637e5aa5eda72a32a21951b14ae82c79df6d7ffd4d8b
archive="$root/.deps/occt-$revision.tar.gz"
source_dir="$root/.deps/OCCT-$revision"
mkdir -p .deps
if [[ ! -f "$archive" ]]; then
    curl -fsSL --retry 2 "https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/$revision" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
echo "$digest  $archive" | shasum -a 256 -c -
if [[ ! -d "$source_dir" ]]; then
    staging=$(mktemp -d "$root/.deps/extract.XXXXXX")
    tar -xzf "$archive" -C "$staging"
    mv "$staging/OCCT-$revision" "$source_dir"
    rmdir "$staging"
fi

for sdk in "${platforms[@]}"; do
    platform=(-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdk"
              -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0)
    if [[ "$sdk" == macos ]]; then
        platform=(-DCMAKE_OSX_SYSROOT=macosx -DCMAKE_OSX_ARCHITECTURES=arm64)
    fi
    kernel="$build_root/occt-$sdk"
    prefix="$root/.deps/$sdk"
    # Cached OCCT build trees are only reusable when their recorded source path matches.
    if [[ -f "$kernel/CMakeCache.txt" ]] && ! grep -Fqx "CMAKE_HOME_DIRECTORY:INTERNAL=$source_dir" "$kernel/CMakeCache.txt"; then
        echo "Discarding stale OCCT CMake cache in $kernel" >&2
        rm -rf "$kernel"
    fi
    cmake -S "$source_dir" -B "$kernel" -G "Unix Makefiles" "${platform[@]}" \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DINSTALL_DIR="$prefix" -DINSTALL_DIR_LAYOUT=Unix \
        -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON -DBUILD_LIBRARY_TYPE=Static \
        -DBUILD_RELEASE_DISABLE_EXCEPTIONS=OFF -DBUILD_USE_PCH=ON \
        -DBUILD_MODULE_Draw=OFF -DBUILD_MODULE_Visualization=OFF \
        -DBUILD_MODULE_ApplicationFramework=OFF -DBUILD_MODULE_DataExchange=OFF \
        -DBUILD_MODULE_ModelingAlgorithms=OFF -DBUILD_MODULE_ModelingData=OFF \
        -DBUILD_ADDITIONAL_TOOLKITS="TKPrim TKBO TKFillet TKOffset TKDESTEP TKDESTL TKMesh" \
        -DUSE_FREETYPE=OFF -DUSE_TK=OFF -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS_RELEASE="-O1 -DNDEBUG"
    cmake --build "$kernel" --parallel "${RAD3D_JOBS:-4}" --target install

    if [[ "$sdk" == macos ]]; then continue; fi
    app_build="$build_root/$sdk"
    if [[ -f "$app_build/CMakeCache.txt" ]] && ! grep -Fqx "CMAKE_HOME_DIRECTORY:INTERNAL=$root" "$app_build/CMakeCache.txt"; then
        echo "Discarding stale app CMake cache in $app_build" >&2
        rm -rf "$app_build"
    fi
    cmake -S . -B "$app_build" -G Xcode "${platform[@]}" \
        -DBUILD_TESTING=OFF -DRAD3D_UI_PREVIEW=OFF \
        -DOpenCASCADE_DIR="$kernel" -DRAPIDJSON_INCLUDE_DIR="$rapid"
    flags=(-quiet)
    if [[ "$sdk" == iphoneos ]]; then
        flags+=(CODE_SIGNING_ALLOWED=NO)
        # Xcode incremental builds leave old provisioning and signature files
        # inside the bundle when switching from signed to unsigned builds.
        # Preserve the complete prior product, never strip the resulting app.
        bundle="$app_build/apps/ipad/Release-iphoneos/Rad3D.app"
        if [[ "$config" == Release && ( -e "$bundle/embedded.mobileprovision" || -d "$bundle/_CodeSignature" ) ]]; then
            previous=$(mktemp -d "$build_root/previous-iphoneos.XXXXXXXX")
            mv "$bundle" "$previous/Rad3D.app"
            echo "Preserved previous signed product in $previous" >&2
        fi
    fi
    cmake --build "$app_build" --config "$config" --target Rad3D -- "${flags[@]}"
done
