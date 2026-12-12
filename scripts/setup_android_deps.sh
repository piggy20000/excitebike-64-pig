#!/usr/bin/env bash
# Builds SDL2 (shared, with the Java side android/ carries for the same version) and FreeType (static) for
# arm64-v8a into build-android-deps/, where android/app/build.gradle looks for them (EB64_ANDROID_SDL2_PREFIX and
# EB64_ANDROID_FREETYPE_PREFIX override that). Sources come from GitHub by git, at release tags.
#
# Needs ANDROID_HOME with the NDK android/gradle.properties names (eb64.ndkVersion), cmake and ninja.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"

SDL2_TAG="release-2.32.10"     # android/app/src/main/java/org/libsdl/app is this version's
FREETYPE_TAG="VER-2-13-3"
ABI=arm64-v8a
PLATFORM=28
JOBS="${JOBS:-$(nproc)}"
NDK_VERSION="$(grep -E '^eb64\.ndkVersion=' android/gradle.properties | cut -d= -f2)"
: "${ANDROID_HOME:=/opt/android-sdk}"
: "${ANDROID_NDK_HOME:=${ANDROID_HOME}/ndk/${NDK_VERSION}}"
TOOLCHAIN="${ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake"
[[ -f "$TOOLCHAIN" ]] || { echo "No NDK at $ANDROID_NDK_HOME" >&2; exit 1; }

deps="$root/build-android-deps"
src="$deps/src"
mkdir -p "$src"

clone() { # url tag dir
    [[ -d "$3/.git" ]] || git clone -q --depth 1 --branch "$2" "$1" "$3"
}

common=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DANDROID_ABI=$ABI -DANDROID_PLATFORM=android-$PLATFORM
    -DCMAKE_BUILD_TYPE=Release)

if [[ ! -f "$deps/SDL2/lib/libSDL2.so" ]]; then
    clone https://github.com/libsdl-org/SDL "$SDL2_TAG" "$src/SDL2"
    cmake -S "$src/SDL2" -B "$deps/build-sdl2" "${common[@]}" -DCMAKE_INSTALL_PREFIX="$deps/SDL2" \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
    cmake --build "$deps/build-sdl2" --parallel "$JOBS"
    cmake --install "$deps/build-sdl2"
fi

if [[ ! -f "$deps/freetype/lib/libfreetype.a" ]]; then
    clone https://github.com/freetype/freetype "$FREETYPE_TAG" "$src/freetype"
    cmake -S "$src/freetype" -B "$deps/build-freetype" "${common[@]}" -DCMAKE_INSTALL_PREFIX="$deps/freetype" \
        -DBUILD_SHARED_LIBS=OFF -DFT_DISABLE_ZLIB=TRUE -DFT_DISABLE_BZIP2=TRUE -DFT_DISABLE_PNG=TRUE \
        -DFT_DISABLE_HARFBUZZ=TRUE -DFT_DISABLE_BROTLI=TRUE
    cmake --build "$deps/build-freetype" --parallel "$JOBS"
    cmake --install "$deps/build-freetype"
fi

echo "SDL2:     $deps/SDL2"
echo "FreeType: $deps/freetype"
