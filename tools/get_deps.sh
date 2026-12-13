#!/bin/sh
# Put the two single-header libraries the port's sound and text need into
# ./source (about 250 KB together):
#   minimp3.h       MP3 decoder, CC0            github.com/lieff/minimp3
#   stb_truetype.h  font rasterizer, public domain / MIT   github.com/nothings/stb
# Without them the port still builds: no sound (sl_audio.c), empty text labels
# (sl_text.c). Run once, then ./build.sh.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
get() { # <file> <url> <text the file must contain>
  if [ -s "$HERE/source/$1" ]; then
    echo "source/$1: already there"
    return 0
  fi
  echo "downloading $2"
  curl -fL "$2" -o "$HERE/source/$1.part"
  grep -q "$3" "$HERE/source/$1.part" || { echo "get_deps.sh: $2 is not $1" >&2; rm -f "$HERE/source/$1.part"; exit 1; }
  mv "$HERE/source/$1.part" "$HERE/source/$1"
}
get minimp3.h https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h mp3dec_decode_frame
get stb_truetype.h https://raw.githubusercontent.com/nothings/stb/master/stb_truetype.h stbtt_MakeGlyphBitmap
# the wrapper is rebuilt with them: sl_audio.c and sl_text.c look for the headers
touch "$HERE/source/sl_audio.c" "$HERE/source/sl_text.c"
echo "done: now ./build.sh, then launcher/build.sh"
