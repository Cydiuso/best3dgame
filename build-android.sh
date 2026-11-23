#!/usr/bin/env bash
# Builds best3dgame for Android (arm64) as an APK and starts it on the connected phone.
# Usage: ./build-android.sh [Release|Debug] [build-only]
# Needs: Android SDK ($ANDROID_HOME or ~/Android/Sdk) with ndk, build-tools, platforms; a JDK (javac, keytool);
# CMake and Ninja. See android/README.md
set -euo pipefail
CONFIG="${1:-Release}"
SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
if [ ! -d "$SDK/ndk" ]; then
  echo "Android SDK with NDK not found: $SDK" >&2
  exit 1
fi
NDK="$SDK/ndk/$(ls "$SDK/ndk" | sort -V | tail -n 1)" # newest NDK
DIR="$(cd "$(dirname "$0")" && pwd)"
B="$DIR/build/android-$CONFIG"

cmake -S "$DIR" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 \
  -DVulkan_GLSLC_EXECUTABLE="$NDK/shader-tools/linux-x86_64/glslc" -DANDROID_SDK="$SDK"
cmake --build "$B" --target apk

if [ "${2:-}" = "build-only" ]; then exit 0; fi
ADB="$SDK/platform-tools/adb"
"$ADB" install -r "$B/best3dgame.apk"
"$ADB" shell am start -n org.best3dgame.game/.B3dActivity
echo
echo "Started. Output: $ADB logcat -s best3dgame SDL"
