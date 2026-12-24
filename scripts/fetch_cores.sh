#!/usr/bin/env bash
# GameHub Zero — pobiera najpopularniejsze rdzenie libretro (aarch64)
# z oficjalnego buildbot.libretro.com do katalogu (domyślnie cores/).
# Używane przez CI do pakietu gamehub-zero-cores — wymaga sieci.
# Ścieżki buildbot sprawdzane po kolei (aarch64, potem arm64).
set -eu
OUT="${1:-cores}"
BASES="https://buildbot.libretro.com/nightly/linux/aarch64/latest
https://buildbot.libretro.com/nightly/linux/arm64/latest"
# te same rdzenie co backends.cores w configu (docs/emulators.md §2)
CORES="nestopia snes9x gambatte mgba genesis_plus_gx pcsx_rearmed"
mkdir -p "$OUT"
for c in $CORES; do
    got=0
    for b in $BASES; do
        if curl -fsSL --retry 2 --connect-timeout 10 \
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
echo "Rdzenie w $OUT: $n"
test "$n" -ge 6
