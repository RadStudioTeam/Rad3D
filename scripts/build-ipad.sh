#!/bin/bash
# Run from any directory. Build for a single SDK or both, without device signing.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
case "${1:-all}" in
    all) platforms=(iphonesimulator iphoneos) ;;
    iphoneos|iphonesimulator) platforms=("$1") ;;
    *) echo 'Usage: build-ipad.sh [iphonesimulator|iphoneos|all]' >&2; exit 2 ;;
esac

rapid="${RAPIDJSON_INCLUDE_DIR:-/opt/homebrew/opt/rapidjson/include}"
if [[ ! -f "$rapid/rapidjson/document.h" ]]; then
    echo 'Install RapidJSON headers or set RAPIDJSON_INCLUDE_DIR' >&2
    exit 1
fi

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
    kernel="$root/build/occt-$sdk"
    prefix="$root/.deps/$sdk"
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

    cmake -S . -B "build/$sdk" -G Xcode "${platform[@]}" \
        -DBUILD_TESTING=OFF -DRAD3D_UI_PREVIEW=OFF \
        -DOpenCASCADE_DIR="$kernel" -DRAPIDJSON_INCLUDE_DIR="$rapid"
    flags=(-quiet)
    if [[ "$sdk" == iphoneos ]]; then flags+=(CODE_SIGNING_ALLOWED=NO); fi
    cmake --build "build/$sdk" --config Release --target Rad3DiPad -- "${flags[@]}"
done
