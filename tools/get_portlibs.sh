#!/bin/sh
# Put the AArch32 Mesa build (mesa32's lib/ and include/) into ./portlibs32,
# which the runtime's build looks for (a copy: Docker cannot follow a link out
# of the mounted folder). Downloads mesa32's release (about 5 MB), or set
# MESA32 to the prefix folder of a build of your own.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
if [ -n "$MESA32" ]; then
  SRC="$MESA32"
else
  TMP="$(mktemp -d)"
  URL="https://github.com/aks796/mesa32/releases/download/release/mesa32.zip"
  echo "downloading $URL"
  curl -fL "$URL" -o "$TMP/mesa32.zip"
  unzip -q "$TMP/mesa32.zip" -d "$TMP"
  SRC="$TMP/mesa32"
fi
[ -f "$SRC/lib/libEGL.a" ] || { echo "get_portlibs.sh: no Mesa build at $SRC" >&2; exit 1; }
mkdir -p "$HERE/portlibs32"
cp -R "$SRC/lib" "$SRC/include" "$HERE/portlibs32/"
echo "portlibs32/ <- $SRC"
