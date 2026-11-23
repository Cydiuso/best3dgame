#!/usr/bin/env bash
# Builds best3dgame under Linux. Usage: ./build.sh [Release|Debug]   (default: Release)
#
# Needs (Arch/CachyOS):     sudo pacman -S --needed base-devel cmake ninja vulkan-headers vulkan-icd-loader \
#                                          shaderc sdl3 freetype2 fontconfig
#           (Debian/Ubuntu): sudo apt install build-essential cmake ninja-build libvulkan-dev glslc \
#                                          libsdl3-dev libfreetype-dev libfontconfig-dev
# Optional for debug builds: vulkan-validation-layers
set -euo pipefail
CONFIG="${1:-Release}"
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="$DIR/build/linux-$CONFIG"

GENERATOR=()
command -v ninja >/dev/null 2>&1 && GENERATOR=(-G Ninja)

cmake -S "$DIR" -B "$OUT" "${GENERATOR[@]}" -DCMAKE_BUILD_TYPE="$CONFIG" "${@:2}"
cmake --build "$OUT" --parallel
echo
echo "Done: $OUT/best3dgame         (game)"
echo "      $OUT/best3dgame_server  (dedicated server)"
