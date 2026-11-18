#!/usr/bin/env bash
# Baut best3dgame für Android (arm64) als APK und startet es auf dem angeschlossenen Handy.
# Aufruf: ./build-android.sh [Release|Debug] [nur-bauen]
# Braucht: Android SDK ($ANDROID_HOME oder ~/Android/Sdk) mit ndk, build-tools, platforms; ein JDK (javac, keytool);
# CMake und Ninja. Siehe android/README.md
set -euo pipefail
CONFIG="${1:-Release}"
SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
if [ ! -d "$SDK/ndk" ]; then
  echo "Android SDK mit NDK nicht gefunden: $SDK" >&2
  exit 1
fi
NDK="$SDK/ndk/$(ls "$SDK/ndk" | sort -V | tail -n 1)" # neuestes NDK
DIR="$(cd "$(dirname "$0")" && pwd)"
B="$DIR/build/android-$CONFIG"

cmake -S "$DIR" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 \
  -DVulkan_GLSLC_EXECUTABLE="$NDK/shader-tools/linux-x86_64/glslc" -DANDROID_SDK="$SDK"
cmake --build "$B" --target apk

if [ "${2:-}" = "nur-bauen" ]; then exit 0; fi
ADB="$SDK/platform-tools/adb"
"$ADB" install -r "$B/best3dgame.apk"
"$ADB" shell am start -n org.best3dgame.spiel/.B3dActivity
echo
echo "Gestartet. Ausgaben: $ADB logcat -s best3dgame SDL"
