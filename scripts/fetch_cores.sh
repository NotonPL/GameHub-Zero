#!/usr/bin/env bash
# GameHub Zero — pobiera rdzenie libretro z oficjalnego buildbot.libretro.com.
# LIBRETRO_ARCH=aarch64 (domyślnie), arm64 albo x86_64/amd64 wybiera
# właściwy katalog buildbota. Używane przez CI do pakietów .deb — wymaga sieci.
set -eu
OUT="${1:-cores}"
LIBRETRO_ARCH="${LIBRETRO_ARCH:-aarch64}"
case "$LIBRETRO_ARCH" in
    aarch64|arm64)
        BASES="https://buildbot.libretro.com/nightly/linux/aarch64/latest
https://buildbot.libretro.com/nightly/linux/arm64/latest"
        ;;
    x86_64|amd64)
        BASES="https://buildbot.libretro.com/nightly/linux/x86_64/latest"
        ;;
    *)
        echo "Nieznana LIBRETRO_ARCH=$LIBRETRO_ARCH (aarch64, arm64, x86_64, amd64)" >&2
        exit 1
        ;;
esac
# te same rdzenie co backends.cores w configu (docs/emulators.md §2)
CORES="nestopia snes9x snes9x2010 gambatte mgba genesis_plus_gx pcsx_rearmed mupen64plus_next puae mednafen_pce_fast stella prosystem handy mednafen_wswan race"
mkdir -p "$OUT"
for c in $CORES; do
    got=0
    for b in $BASES; do
        if curl -fsSL --retry 2 --connect-timeout 10 --max-time 120 \
                -o "$OUT/${c}.zip" "$b/${c}_libretro.so.zip"; then
            if command -v unzip >/dev/null 2>&1; then
                unzip -o -q "$OUT/${c}.zip" -d "$OUT"
            else
                python3 -c 'import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \
                    "$OUT/${c}.zip" "$OUT"
            fi
            rm -f "$OUT/${c}.zip"
            echo "OK: ${c}_libretro.so"
            got=1
            break
        fi
    done
    if [ "$got" = "0" ]; then
        echo "BRAK: ${c} — buildbot nie odpowiedział (sprawdź buildbot.libretro.com)" >&2
        exit 1
    fi
done
n=$(find "$OUT" -name '*_libretro.so' | wc -l)
expected=0
for c in $CORES; do expected=$((expected + 1)); done
echo "Rdzenie w $OUT: $n (oczekiwano: $expected)"
test "$n" -ge "$expected"
