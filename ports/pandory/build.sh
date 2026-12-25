#!/bin/sh
# Cross-builds geolith for the Pandory DX.   build.sh <SDL 2.0.7 include folder> [toolchain checkout] [build folder]
set -e
[ $# -ge 1 ] || { echo "usage: $0 <SDL 2.0.7 include folder> [toolchain checkout, default /opt/pandorydx] [build folder]" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
SDL=$(cd "$1" && pwd)
SDK=${2:-/opt/pandorydx}
OUT=${3:-$HERE/../../build/pandory}
CC_OPT=""; if command -v ccache >/dev/null; then CC_OPT="-DCMAKE_C_COMPILER_LAUNCHER=ccache"; fi
cmake -S "$HERE" -B "$OUT" -DCMAKE_TOOLCHAIN_FILE="$HERE/linaro_armhf.cmake" -DGEOLITH_PANDORY_SDK="$SDK" \
    -DGEOLITH_SDL2_INCLUDE="$SDL" -DCMAKE_BUILD_TYPE=Release $CC_OPT
cmake --build "$OUT" --target geolith -j 6
"$SDK/existing_toolchain_gcc_6.3.1_linaro/bin/arm-linux-gnueabihf-strip" -o "$OUT/geolith.stripped" "$OUT/geolith"
if "$SDK/existing_toolchain_gcc_6.3.1_linaro/bin/arm-linux-gnueabihf-readelf" -d "$OUT/geolith.stripped" | grep -E "R(UN)?PATH"; then
    echo "a library path of this machine is in the program" >&2; exit 1
fi
echo "built $OUT/geolith.stripped"
