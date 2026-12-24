#!/usr/bin/env bash
# GameHub Zero — gamehub-zero-cores_<ver>_arm64.deb: najpopularniejsze
# rdzenie libretro (aarch64) do /usr/share/gamehub-zero/cores.
# Wymaga: cores/*_libretro.so (scripts/fetch_cores.sh), dpkg-deb.
# Osobny pakiet = brak konfliktów z przyszłymi libretro-* z Debiany.
set -eu
VER="${VER:-0.1.0}"
CORES_DIR="${CORES_DIR:-cores}"
OUT="dist/gamehub-zero-cores_${VER}_arm64"
ls "$CORES_DIR"/*_libretro.so >/dev/null 2>&1 || {
    echo "brak plików *_libretro.so w $CORES_DIR — uruchom scripts/fetch_cores.sh" >&2
    exit 1
}
rm -rf "$OUT"
mkdir -p "$OUT/DEBIAN" "$OUT/usr/share/gamehub-zero/cores" \
         "$OUT/usr/share/doc/gamehub-zero-cores"
cat > "$OUT/DEBIAN/control" <<CTRL
Package: gamehub-zero-cores
Version: ${VER}
Section: APPLaunch
Priority: optional
Architecture: arm64
Maintainer: GameHub Zero project <gamehub-zero@localhost>
Homepage: https://github.com/NotonPL/GameHub-Zero
Description: Popular libretro cores for GameHub Zero (aarch64)
 Prebuilt libretro cores (nestopia, snes9x, gambatte, mgba,
 genesis_plus_gx, pcsx_rearmed) fetched from the official libretro
 buildbot. Installed to /usr/share/gamehub-zero/cores, which
 gamehub-zero searches automatically. Companion of gamehub-zero.
CTRL
cp "$CORES_DIR"/*_libretro.so "$OUT/usr/share/gamehub-zero/cores/"
chmod 755 "$OUT/usr/share/gamehub-zero/cores"/*.so
cat > "$OUT/usr/share/doc/gamehub-zero-cores/copyright" <<'CR'
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: libretro cores

Files: *
Comment: Rdzenie libretro (buildbot.libretro.com albo scripts/build_cores.sh)
License: GPL-2+ and other licenses (per core)
 Rdzenie to niezależne programy dołączone agregatem — zachowują własne
 licencje:
 - nestopia: GPL-2+ (https://github.com/libretro/nestopia)
 - snes9x: Snes9x License — użycie niekomercyjne
   (https://github.com/libretro/snes9x); snes9x2010: ta sama licencja
 - gambatte: GPL-2+ (https://github.com/libretro/gambatte-libretro)
 - mGBA: MPL-2.0 (https://github.com/mgba-emu/mgba)
 - Genesis Plus GX: licencja niekomercyjna
   (https://github.com/libretro/Genesis-Plus-GX)
 - PCSX ReARMed: GPL-2+ (https://github.com/libretro/pcsx_rearmed)
 Pełne teksty licencji i źródła w powyższych repozytoriach.
CR
find "$OUT" -type d -exec chmod 755 {} +
dpkg-deb --build "$OUT" >/dev/null
echo "OK: ${OUT}.deb ($(du -h "${OUT}.deb" | cut -f1))"
