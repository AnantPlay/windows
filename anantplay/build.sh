#!/bin/sh
# Stages AnantPlay for Windows in build/AnantPlay (what anantplay.iss installs) from a staged Win.apk folder: the
# runtime, AnantPlay.exe (launcher.c) and AnantPlay's APK. Also the files an installed copy fetches to update its APK
# (AnantPlay.exe --update): build/AnantPlay-Windows.apk and build/windows-update.txt.
#
# Runs in an MSYS2 CLANG64 shell (clang, windres, zip, sha256sum); .github/workflows/anantplay.yml shows the whole chain.
# Usage: anantplay/build.sh <staged Win.apk folder> <AnantPlay TV APK with the Windows WARP helper in it> <version>
set -e
cd "$(dirname "$0")/.."
SRC=$1 APK=$2 VER=$3
[ -x "$SRC/bin/winapk-runtime.exe" ] && [ -f "$APK" ] && [ -n "$VER" ] || { sed -n '7p' "$0" >&2; exit 1; }
OUT=build/AnantPlay
WORK=build/anantplay-stage
rm -rf "$OUT" "$WORK"
mkdir -p build "$WORK"
cp -r "$SRC" "$OUT"
cp "$APK" "$OUT/AnantPlay.apk"
cp LICENSE "$OUT/"
cp THIRD_PARTY_NOTICES.txt "$OUT/"

# The launcher, with AnantPlay's icon and its version in the file's details
IFS=. read -r A B C <<EOF
$VER
EOF
printf '#define VER_COMMA %d,%d,%d,0\n#define VER_TEXT "%s"\n' "$A" "$B" "$C" "$VER" > "$WORK/ver.h"
cp anantplay/launcher.rc anantplay/icon.ico "$WORK/"
(cd "$WORK" && windres -I . launcher.rc -O coff -o launcher.res)
clang -O2 -Wall -municode -mwindows -DANANTPLAY_VERSION="L\"$VER\"" anantplay/launcher.c "$WORK/launcher.res" \
  -lws2_32 -lwinhttp -lbcrypt -lshell32 -o "$OUT/AnantPlay.exe"
echo "Staged: $OUT ($(du -sh "$OUT" | cut -f1))"

cp "$APK" build/AnantPlay-Windows.apk
printf 'version=%s\nruntime=%s\nsha256=%s\n' "$VER" "$(sed -n 's/^#define RUNTIME_LEVEL \([0-9]*\).*/\1/p' anantplay/launcher.c)" \
  "$(sha256sum build/AnantPlay-Windows.apk | cut -d' ' -f1)" > build/windows-update.txt
echo "Update files: build/AnantPlay-Windows.apk, build/windows-update.txt ($(tr '\n' ' ' < build/windows-update.txt))"
