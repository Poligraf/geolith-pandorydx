#!/bin/sh
# package.sh <output folder> [built program]: the zip for the card's root
set -e
[ $# -ge 1 ] || { echo "usage: $0 <output folder> [built program]" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$HERE/../..; mkdir -p "$1"; OUT=$(cd "$1" && pwd)
BIN=${2:-$ROOT/build/pandory/geolith.stripped}; T=$(mktemp -d); S=$T/geolith; G=$S/pandory/geolith
mkdir -p "$G/licenses" "$S/roms_pandory/scripts"
cp "$BIN" "$G/geolith"; cp "$HERE/README.txt" "$G/"; cp "$ROOT/LICENSE" "$G/LICENSE.txt"; cp "$ROOT/LICENSES" "$G/licenses/LICENSES.txt"
cp "$HERE/geolith.sh" "$S/roms_pandory/scripts/"
chmod 755 "$G/geolith" "$S/roms_pandory/scripts/geolith.sh"; chmod 644 "$G"/*.txt "$G/licenses/"*
rm -f "$OUT/geolith.zip"; (cd "$T" && zip -q -r -X "$OUT/geolith.zip" geolith); rm -rf "$T"
echo "$OUT/geolith.zip"
