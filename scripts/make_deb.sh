#!/bin/sh
# GameHub Zero — pakiet .deb dla APPLaunch / Gh0st OS (prompt §13, §14)
set -e
cd "$(dirname "$0")/.."
VER=$(grep -o 'GZ_VERSION "[^"]*"' src/ui/gz_ui.h | cut -d'"' -f2)
ARCH="${ARCH:-arm64}"
BIN="${BIN:-./gamehub-zero}"

if [ ! -x "$BIN" ]; then
    echo "Najpierw zbuduj: make (x86_64) lub make zig (aarch64 static)"
    exit 1
fi
# Weryfikacja architektury pythonem (file bywa niedostępne — przez to
# x86_64 trafił do wydania v0.1.0 i aplikacja nie startowała na arm64).
python3 - "$BIN" <<'PYCHK'
import struct, sys
d = open(sys.argv[1], 'rb').read(20)
if d[:4] != b'\x7fELF':
    print("UWAGA: %s nie jest plikiem ELF" % sys.argv[1]); sys.exit(0)
machine = struct.unpack('<H', d[18:20])[0]   # 183 = aarch64, 62 = x86-64
names = {183: 'aarch64', 62: 'x86-64', 40: 'arm'}
arch = names.get(machine, 'machine=%d' % machine)
if arch != 'aarch64':
    print("UWAGA: %s to %s — pakiet NIE zadziała na arm64 (Cardputer Zero)!" % (sys.argv[1], arch))
else:
    print("architektura OK: aarch64")
PYCHK

DIST="dist/gamehub-zero_${VER}_${ARCH}"
rm -rf "$DIST"
mkdir -p "$DIST/DEBIAN" \
         "$DIST/usr/share/APPLaunch/bin" \
         "$DIST/usr/share/APPLaunch/applications" \
         "$DIST/usr/share/APPLaunch/share/images" \
         "$DIST/usr/share/doc/gamehub-zero"

cp DEBIAN/control "$DIST/DEBIAN/control"
sed -i "s/^Version:.*/Version: $VER/" "$DIST/DEBIAN/control"
sed -i "s/^Architecture:.*/Architecture: $ARCH/" "$DIST/DEBIAN/control"
install -m 0755 "$BIN" "$DIST/usr/share/APPLaunch/bin/gamehub-zero"
cp packaging/gamehub-zero.desktop "$DIST/usr/share/APPLaunch/applications/gamehub-zero.desktop"
# ikona: nowa grafika z repo (ImageMagick, jeśli jest) → fallback: font8x8
if command -v convert >/dev/null 2>&1; then
    convert packaging/icon.png -resize 512x512 \
        "$DIST/usr/share/APPLaunch/share/images/gamehub-zero.png"
else
    python3 scripts/make_icon.py vendor/font8x8-master/font8x8_basic.h \
        "$DIST/usr/share/APPLaunch/share/images/gamehub-zero.png"
fi
{
    echo "GameHub Zero wbudowane zasoby:"
    echo "- SQLite (amalgamation, https://www.sqlite.org — domena publiczna)"
    echo "- font8x8 (Daniel Hepper, Public Domain)"
} > "$DIST/usr/share/doc/gamehub-zero/copyright"

dpkg-deb --build "$DIST" >/dev/null
echo "OK: ${DIST}.deb"
