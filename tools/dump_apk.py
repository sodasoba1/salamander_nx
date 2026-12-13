#!/usr/bin/env python3
"""dump_apk.py -- unpack a Salamander APK's assets and list the Chinese text in it.

usage: python3 tools/dump_apk.py <Salamander.apk> <out_dir>

  <out_dir>/assets/...    every assets/ entry, same paths. Copy the ones you
                          edit to <game folder>/override/assets/<same path>:
                          a loose file there wins over the APK's.
  <out_dir>/images.txt    the PNG/JPG entries (path, bytes), largest first
  <out_dir>/unscanned.txt non-text, non-image entries that were not searched
  <out_dir>/translate.tsv zh<TAB>en<TAB>source -- fill in column 2 and copy the
                          file to <game folder>/translate.tsv. Lines with an empty
                          column 2 or starting with # are ignored by the port.

Chinese runs are searched in text-type entries (csv, json, ExportJson, ccb, xml, plist, txt, tmx,
ini, lua) and in lib/armeabi/libgame.so (runs of 2+ characters). Other entries
(binary or packed data) are not searched, to keep random bytes out of the list;
they are named in unscanned.txt. The port's debug.log ([text-str] lines) lists
every string the game really draws, packed or not. Standard library only.
"""
import os
import re
import sys
import zipfile

TEXT_EXT = {".csv", ".json", ".exportjson", ".ccb", ".xml", ".plist", ".txt", ".tmx", ".ini", ".lua"}
SKIP_EXT = {".png", ".jpg", ".jpeg", ".webp", ".mp3", ".ogg", ".wav", ".ttf", ".otf", ".pvr", ".ccz"}
# CJK ideographs, CJK punctuation (U+3000-303F), full-width forms (U+FF00-FFEF)
RUN = re.compile(rb"(?:[\xe4-\xe9][\x80-\xbf]{2}|\xe3[\x80-\x83][\x80-\xbf]|\xef[\xbc-\xbf][\x80-\xbf])+")


def esc(s):
    return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    apk, out = sys.argv[1], sys.argv[2]
    found = {}  # zh -> [sources]
    images = []
    unscanned = []
    nassets = 0
    with zipfile.ZipFile(apk) as z:
        for info in z.infolist():
            if info.is_dir():
                continue
            name = info.filename
            ext = os.path.splitext(name)[1].lower()
            data = None
            if name.startswith("assets/"):
                dest = os.path.normpath(os.path.join(out, name))
                if not dest.startswith(os.path.normpath(out) + os.sep):
                    continue  # a path that climbs out of out_dir
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                data = z.read(info)
                nassets += 1
                with open(dest, "wb") as f:
                    f.write(data)
                if ext in (".png", ".jpg", ".jpeg"):
                    images.append((info.file_size, name))
            is_so = name == "lib/armeabi/libgame.so"
            if ext in SKIP_EXT:
                continue
            if name.startswith("assets/") and ext not in TEXT_EXT:
                unscanned.append((info.file_size, name))
                continue
            if not (name.startswith("assets/") or is_so):
                continue
            if data is None:
                data = z.read(info)
            for m in RUN.finditer(data):
                try:
                    t = m.group().decode("utf-8")
                except UnicodeDecodeError:
                    continue
                if is_so and len(t) < 2:
                    continue
                srcs = found.setdefault(t, [])
                if len(srcs) < 3 and name not in srcs:
                    srcs.append(name)
    images.sort(reverse=True)
    with open(os.path.join(out, "images.txt"), "w", encoding="utf-8") as f:
        for size, name in images:
            f.write("%d\t%s\n" % (size, name))
    unscanned.sort(reverse=True)
    with open(os.path.join(out, "unscanned.txt"), "w", encoding="utf-8") as f:
        for size, name in unscanned:
            f.write("%d\t%s\n" % (size, name))
    with open(os.path.join(out, "translate.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# zh<TAB>en<TAB>source -- fill in the en column\n")
        for t in sorted(found, key=lambda s: (found[s][0], s)):
            f.write("%s\t\t%s\n" % (esc(t), ",".join(found[t])))
    print("%d asset files (%d images, %d not searched for text), %d distinct Chinese strings -> %s"
          % (nassets, len(images), len(unscanned), len(found), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
