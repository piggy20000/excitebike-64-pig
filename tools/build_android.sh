#!/usr/bin/env bash
# Builds the Android APK (android/, docs/android.md) where the ROM is: roms/excitebike64.us.z64, as for a desktop build.
#
#   1. tools/recompile.sh: RecompiledFuncs/ from the ROM.
#   2. A desktop configure in build-linux/ and its PatchesLib and file_to_c: RecompiledPatches/ (the MIPS patches,
#      which need the host's clang and N64Recomp) and the host's file_to_c, both of which the Gradle build takes.
#   3. scripts/setup_android_deps.sh: SDL2 and FreeType for arm64-v8a.
#   4. Gradle's assembleRelease, signed with the keystore in EB64_KEYSTORE (made there the first time, kept outside
#      the repo: an update installs over the app only when it is signed with the same key).
#
# Needs ANDROID_HOME (an Android SDK with platform 36, build-tools and the NDK of android/gradle.properties), JDK 17+,
# clang/lld, cmake 3.31 and ninja. The APK ends up in android/app/build/outputs/apk/release/.
set -euo pipefail
cd "$(dirname "$0")/.."

[[ -f roms/excitebike64.us.z64 ]] || { echo "roms/excitebike64.us.z64 is missing" >&2; exit 1; }

bash tools/recompile.sh -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
if [[ ! -f build-linux/build.ninja ]]; then
    cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
fi
ninja -C build-linux PatchesLib file_to_c

# The SDK's cmake (3.31) and ninja, for the dependencies as for Gradle's own native build.
export PATH="${ANDROID_HOME:-/opt/android-sdk}/cmake/3.31.6/bin:$PATH"
bash scripts/setup_android_deps.sh

: "${EB64_KEYSTORE:=$HOME/.eb64/excitebike64-release.jks}"
: "${EB64_KEYSTORE_PASSWORD:=excitebike64}"
if [[ ! -f "$EB64_KEYSTORE" ]]; then
    mkdir -p "$(dirname "$EB64_KEYSTORE")"
    keytool -genkeypair -keystore "$EB64_KEYSTORE" -storepass "$EB64_KEYSTORE_PASSWORD" -keypass "$EB64_KEYSTORE_PASSWORD" \
        -alias excitebike64 -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Excitebike 64 Android"
fi

cd android
ANDROID_KEYSTORE_PATH="$EB64_KEYSTORE" ANDROID_KEYSTORE_PASSWORD="$EB64_KEYSTORE_PASSWORD" \
ANDROID_KEY_ALIAS=excitebike64 ANDROID_KEY_PASSWORD="$EB64_KEYSTORE_PASSWORD" \
    ./gradlew --no-daemon assembleRelease
ls -l app/build/outputs/apk/release/
