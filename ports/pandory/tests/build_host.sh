#!/bin/sh
# The port with the PC's own SDL2 and the test hooks:  build_host.sh <output program> [extra compiler flags]
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); OUT=$1; shift
O=$OUT.o; mkdir -p "$O"
sed -n 's#^ *${ROOT}/\(.*\.c\)$#\1#p' "$ROOT/ports/pandory/sources.cmake" | xargs -P5 -I{} sh -c '
  R=$1; O=$2; F=$3; shift 3
  ${CC:-gcc} -O2 -g -std=gnu99 -DGEO_FAST -DGEOLITH_TEST -I$R/src -I$R/deps -I$R/deps/miniz -I$R/deps/dr -I$R/ports/pandory \
    $(pkg-config --cflags sdl2) "$@" -c $R/$F -o $O/$(echo $F | tr / _).o' sh "$ROOT" "$O" {} "$@"
${CC:-gcc} "$@" "$O"/*.o -o "$OUT" $(pkg-config --libs sdl2) -lm -lpthread
