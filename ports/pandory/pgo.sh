#!/bin/sh
# Profile-guided build for the Pandory DX: the emulator first plays your own games under qemu, without a window and with
# scripted buttons, and counts what it does; then the program is built with those counts. Nothing of a game gets into it.
#   pgo.sh <SDL 2.0.7 include folder> <neogeo.zip> <folder with .neo files> [toolchain checkout] [build folder] [frames]
# Take different kinds of games: code that none of them used is built small instead of fast.
set -e
[ $# -ge 3 ] || { sed -n 4p "$0" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); SDL=$(cd "$1" && pwd); BIOS=$(realpath "$2"); GAMES=$(cd "$3" && pwd)
SDK=${4:-/opt/pandorydx}; OUT=${5:-$HERE/../../build/pandory-pgo}; FRAMES=${6:-3600}   # shorter runs may not get past the menus
LIBS=$SDK/libraries_from_pandoradx
mkdir -p "$OUT/sysroot" "$OUT/log"; OUT=$(cd "$OUT" && pwd); ln -sfn "$LIBS" "$OUT/sysroot/lib"
rm -rf "$OUT/raw" "$OUT/profile"; mkdir -p "$OUT/raw" "$OUT/profile"
configure() { # folder, mode; no ccache: the counts are an input it may not see
    cmake -S "$HERE" -B "$OUT/$1" -DCMAKE_TOOLCHAIN_FILE="$HERE/linaro_armhf.cmake" -DGEOLITH_PANDORY_SDK="$SDK" \
        -DGEOLITH_SDL2_INCLUDE="$SDL" -DCMAKE_BUILD_TYPE=Release -DGEOLITH_PGO=$2 -DGEOLITH_PGO_DIR="$OUT/profile" >"$OUT/log/$1.cmake"
}
configure train generate
cmake --build "$OUT/train" --target core_train -j 6 >"$OUT/log/train.build" 2>&1 || { tail -20 "$OUT/log/train.build"; exit 1; }
# Seven at a time; the runs add their counts to the same files, which gcc's library locks
export SDK OUT BIOS FRAMES LIBS
find -L "$GAMES" -maxdepth 1 -name '*.neo' | sort | tr '\n' '\0' | xargs -0 -P7 -I{} sh -c '
    n=$(basename "$1" .neo)
    GCOV_PREFIX="$OUT/raw" CORE_RUN_YMRATE=55555 qemu-arm-static -L "$OUT/sysroot" -E LD_LIBRARY_PATH="$LIBS" \
        "$OUT/train/core_train" "$BIOS" "$1" "$FRAMES" 1 >"$OUT/log/$n.run" 2>"$OUT/log/$n.err" &&
        echo "trained: $n, $(grep -c "^[0-9]* v" "$OUT/log/$n.run") frames" || { echo "FAILED: $n"; exit 1; }' sh {}
find "$OUT/raw" -name '*.gcda' ! -name core_run.c.gcda -exec cp {} "$OUT/profile/" \;
echo "counts for $(ls "$OUT/profile" | wc -l) source files"
configure use use
cmake --build "$OUT/use" --target geolith -j 6 >"$OUT/log/use.build" 2>&1 || { tail -20 "$OUT/log/use.build"; exit 1; }
T=$SDK/existing_toolchain_gcc_6.3.1_linaro/bin/arm-linux-gnueabihf
"$T-strip" -o "$OUT/geolith.stripped" "$OUT/use/geolith"
if "$T-readelf" -d "$OUT/geolith.stripped" | grep -E "R(UN)?PATH"; then echo "a library path of this machine is in the program" >&2; exit 1; fi
echo "built $OUT/geolith.stripped"
