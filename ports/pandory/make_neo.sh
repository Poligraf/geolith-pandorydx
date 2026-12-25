#!/bin/sh
# On your PC: turns your own MAME Neo Geo sets into the .neo files Geolith plays.
#   sh make_neo.sh <folder with mslug.zip ..., or one .zip> <output folder>
# Needs git, a C compiler. Fetches lithogen (BSD-3-Clause, by Geolith's author) once, into the folder .lithogen here.
set -e
[ $# -eq 2 ] || { echo "usage: $0 <folder with your MAME .zip sets, or one .zip> <output folder>" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); L=$HERE/.lithogen
if [ ! -x "$L/lithogen-bin" ]; then
    [ -d "$L" ] || git clone --depth 1 https://github.com/carmiker/lithogen "$L"
    ${CC:-cc} -O2 -std=gnu99 -I"$L/src" -I"$L/src/crypt" -I"$L/miniz" "$L"/src/*.c "$L"/src/crypt/*.c "$L"/miniz/miniz.c -o "$L/lithogen-bin"
fi
mkdir -p "$2"
"$L/lithogen-bin" -o "$2" "$1"
echo "Copy the .neo files in $2 to <card>/roms_pandory/geolith/"
