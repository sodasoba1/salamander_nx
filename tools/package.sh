#!/bin/sh
# Pack the SD-card layout into salamander_nx.zip (run after launcher/build.sh):
#
#   switch/salamander_nx/salamander_nx.nro
#   switch/salamander_nx/translate.tsv
#   switch/salamander_nx/override/assets/...
#
# Unzip it at the root of the SD card and add your own APK to switch/salamander_nx/.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
NRO="$HERE/launcher/salamander_nx.nro"
OUT="${1:-$HERE/salamander_nx.zip}"
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT" ;; esac
[ -f "$NRO" ] || { echo "package.sh: $NRO not found (run launcher/build.sh first)" >&2; exit 1; }
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
DEST="$STAGE/switch/salamander_nx"
mkdir -p "$DEST"
cp "$NRO" "$DEST/salamander_nx.nro"
cp "$HERE/translate.tsv" "$DEST/translate.tsv"
cp -R "$HERE/override" "$DEST/override"
rm -f "$OUT"
(cd "$STAGE" && zip -qr "$OUT" switch)
echo "wrote $OUT"
