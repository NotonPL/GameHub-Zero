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
# Nie pakujemy błędnej binarki: domyślny cel to arm64, ale jawne ARCH=amd64
# lub ARCH=armhf pozwala zbudować pakiet dla innej platformy.
python3 - "$BIN" "$ARCH" <<'PYCHK'
import struct, sys
path, package_arch = sys.argv[1:3]
expected = {'arm64': 183, 'amd64': 62, 'armhf': 40}.get(package_arch)
if expected is None:
    print("BŁĄD: nieznane ARCH=%s (arm64, amd64 albo armhf)" % package_arch)
    sys.exit(1)
try:
    with open(path, 'rb') as f:
        d = f.read(20)
except OSError as e:
    print("BŁĄD: nie można odczytać %s: %s" % (path, e))
    sys.exit(1)
if len(d) < 20 or d[:4] != b'\x7fELF':
    print("BŁĄD: %s nie jest plikiem ELF" % path)
    sys.exit(1)
machine = struct.unpack('<H', d[18:20])[0]   # 183 = aarch64, 62 = x86-64
names = {183: 'aarch64', 62: 'x86-64', 40: 'arm'}
actual = names.get(machine, 'machine=%d' % machine)
if machine != expected:
    print("BŁĄD: %s to %s, a pakiet ma być %s — przerywam" %
          (path, actual, package_arch))
    sys.exit(1)
print("architektura OK: %s (%s)" % (package_arch, actual))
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

# --- rdzenie libretro dołączone do głównego pakietu („połącz cores z aplikacją"):
# jeśli w CORES_DIR (domyślnie cores/) są *_libretro.so, trafiają do
# /usr/share/gamehub-zero/cores — launcher przeszukuje ten katalog sam
# (gz_core_find: ~/Games/Config/retroarch/cores → katalogi libretro Debiany
# → /usr/share/gamehub-zero/cores). Brak katalogu = pakiet bez rdzeni
# (jak dotąd) + informacja w opisie.
CORES_DIR="${CORES_DIR:-cores}"
CORES_N=0
if ls "$CORES_DIR"/*_libretro.so >/dev/null 2>&1; then
    mkdir -p "$DIST/usr/share/gamehub-zero/cores"
    cp "$CORES_DIR"/*_libretro.so "$DIST/usr/share/gamehub-zero/cores/"
    # Nie wolno dołączyć rdzenia aarch64 do pakietu amd64 (albo odwrotnie):
    # dpkg nie wykrywa tego konfliktu, a launcher zgłosi dopiero błąd ładowania.
    python3 - "$ARCH" "$DIST/usr/share/gamehub-zero/cores" <<'PYCORE'
import glob, struct, sys
package_arch, directory = sys.argv[1:3]
expected = {'arm64': 183, 'amd64': 62, 'armhf': 40}[package_arch]
for path in glob.glob(directory + '/*_libretro.so'):
    with open(path, 'rb') as f:
        header = f.read(20)
    if len(header) < 20 or header[:4] != b'\x7fELF':
        print('BŁĄD: rdzeń nie jest ELF: %s' % path, file=sys.stderr)
        sys.exit(1)
    machine = struct.unpack('<H', header[18:20])[0]
    if machine != expected:
        print('BŁĄD: rdzeń %s ma architekturę ELF %d, pakiet wymaga %d' %
              (path, machine, expected), file=sys.stderr)
        sys.exit(1)
print('architektura rdzeni OK dla %s' % package_arch)
PYCORE
    chmod 755 "$DIST/usr/share/gamehub-zero/cores"/*.so
    CORES_N=$(ls "$DIST/usr/share/gamehub-zero/cores"/*_libretro.so | wc -l)
    sed -i "s/^Description:.*/& (with $CORES_N bundled libretro cores)/" "$DIST/DEBIAN/control"
    echo "dołączono rdzeni libretro: $CORES_N (z $CORES_DIR/)"
else
    echo "uwaga: brak $CORES_DIR/*_libretro.so — pakiet BEZ rdzeni (uruchom scripts/fetch_cores.sh albo scripts/build_cores.sh)"
fi
install -m 0755 "$BIN" "$DIST/usr/share/APPLaunch/bin/gamehub-zero"
# symlink w /usr/bin — dzięki temu „gamehub-zero --update” działa z terminala
# (bez niego binarka była tylko w /usr/share/APPLaunch/bin i „gamehub-zero”
# nie było znajdowane jako komenda — zgłoszenie z urządzenia, v0.2.2).
mkdir -p "$DIST/usr/bin"
ln -sf ../share/APPLaunch/bin/gamehub-zero "$DIST/usr/bin/gamehub-zero"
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
    echo "- podzbiór GNU Unifont (glify CJK 16x16, (c) Roman Czyborra i inni,"
    echo "  OFL 1.1 / GPL2+ z wyjątkiem fontowym — src/ui/gz_font_cjk.c)"
    if [ "$CORES_N" -gt 0 ]; then
        echo
        echo "Dołączone rdzenie libretro (niezależne programy, agregat):"
        echo "- nestopia (NES) — GPL-2+ — https://github.com/libretro/nestopia"
        echo "- snes9x (SNES) — Snes9x License (użycie niekomercyjne) —"
        echo "  https://github.com/libretro/snes9x"
        echo "- snes9x2010 (SNES, szybszy wariant) — Snes9x License (niekomercyjne) —"
        echo "  https://github.com/libretro/snes9x2010"
        echo "- gambatte (GB/GBC) — GPL-2+ — https://github.com/libretro/gambatte-libretro"
        echo "- mGBA (GBA) — MPL-2.0 — https://github.com/mgba-emu/mgba (0.9.3)"
        echo "- Genesis Plus GX (SMS/GG/MD) — licencja niekomercyjna —"
        echo "  https://github.com/libretro/Genesis-Plus-GX"
        echo "- PCSX ReARMed (PS1) — GPL-2+ — https://github.com/libretro/pcsx_rearmed"
        echo "Źródła rdzeni dostępne w powyższych repozytoriach (GPL/MPL"
        echo "spełnione linkiem do źródeł); rdzenie zachowują własne licencje."
    fi
} > "$DIST/usr/share/doc/gamehub-zero/copyright"

dpkg-deb --build "$DIST" >/dev/null
echo "OK: ${DIST}.deb"
