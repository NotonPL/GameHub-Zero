#!/usr/bin/env bash
# GameHub Zero — buduje najpopularniejsze rdzenie libretro ZE ŹRÓDEŁ (aarch64).
# Dwie drogi:
#   ./scripts/build_cores.sh              # natywnie (na Cardputerze / Debian arm64, gcc/g++)
#   CROSS=1 ./scripts/build_cores.sh      # cross x86_64→aarch64 przez zig (pip install ziglang)
# Źródła pobierane z github.com/libretro (i mgba-emu/mgba) — wymaga sieci
# (uruchamia UŻYTKOWNIK; aplikacja nigdy nic nie pobiera — kontrakt repo).
# Wynik: <OUT>/*_libretro.so (domyślnie cores/).
set -eu
OUT="${1:-cores}"
WORK="${WORK:-$(mktemp -d /tmp/gz-cores-build.XXXXXX)}"
JOBS="${JOBS:-$(nproc)}"
CORES="${CORES:-nestopia snes9x snes9x2010 gambatte mgba genesis_plus_gx pcsx_rearmed}"

say() { printf '%s\n' "$*"; }
mkdir -p "$OUT" "$WORK"

if [ "${CROSS:-0}" = "1" ]; then
    command -v python3 >/dev/null || { say "brak python3"; exit 1; }
    python3 -c "import ziglang" 2>/dev/null || { say "brak ziglang — pip install ziglang"; exit 1; }
    TRIPLE="aarch64-linux-gnu.2.31"
    CPUF="-mcpu=cortex_a53-aes-sha2"     # bez rozszerzeń krypto — SIGILL na RP3A0
    printf '#!/bin/sh\nexec python3 -m ziglang cc -target %s %s -Wno-date-time -Wl,-s "$@"\n' "$TRIPLE" "$CPUF" > "$WORK/cc"
    printf '#!/bin/sh\nexec python3 -m ziglang c++ -target %s %s -Wno-date-time -Wl,-s "$@"\n' "$TRIPLE" "$CPUF" > "$WORK/cxx"
    chmod +x "$WORK/cc" "$WORK/cxx"
    CC="$WORK/cc"; CXX="$WORK/cxx"
    CMAKE_EXTRA="-DCMAKE_TOOLCHAIN_FILE=$WORK/toolchain.cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
    cat > "$WORK/toolchain.cmake" <<TC
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER $WORK/cc)
set(CMAKE_CXX_COMPILER $WORK/cxx)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
TC
    say "tryb: CROSS przez zig ($TRIPLE, $CPUF)"
else
    CC="${CC:-cc}"; CXX="${CXX:-c++}"
    CMAKE_EXTRA=""
    command -v "$CC" >/dev/null || { say "brak $CC — sudo apt install build-essential"; exit 1; }
    say "tryb: natywny ($CC)"
fi

fetch() { # fetch <repo> <ref> <katalog>
    local repo="$1" ref="$2" dir="$3"
    [ -d "$WORK/$dir" ] && return 0
    say "→ pobieram $repo ($ref)..."
    mkdir -p "$WORK/$dir"
    curl -fsSL --retry 2 "https://codeload.github.com/$repo/tar.gz/refs/heads/$ref" \
        -o "$WORK/$dir.tar.gz" 2>/dev/null \
    || curl -fsSL --retry 2 "https://codeload.github.com/$repo/tar.gz/refs/tags/$ref" \
        -o "$WORK/$dir.tar.gz"
    tar xzf "$WORK/$dir.tar.gz" -C "$WORK/$dir" --strip-components=1
}

mk() { # mk <katalog> <makefile...args>
    local dir="$1"; shift
    make -C "$dir" platform=unix CC="$CC" CXX="$CXX" -j"$JOBS" "$@" >/dev/null 2>&1 \
    || make -C "$dir" platform=unix CC="$CC" CXX="$CXX" -j"$JOBS" "$@"
}

for core in $CORES; do
    case "$core" in
    nestopia)
        fetch libretro/nestopia master nestopia
        # zig/clang nie zna -Wl,-no-undefined (bez drugiego myślnika)
        sed -i 's/---no-undefined/--no-undefined/g; s/-no-undefined/--no-undefined/g' \
            "$WORK/nestopia/libretro/Makefile"
        mk "$WORK/nestopia/libretro"
        cp "$WORK/nestopia/libretro/nestopia_libretro.so" "$OUT/"
        ;;
    snes9x)
        fetch libretro/snes9x master snes9x
        mk "$WORK/snes9x/libretro"
        cp "$WORK/snes9x/libretro/snes9x_libretro.so" "$OUT/"
        ;;
    snes9x2010)
        fetch libretro/snes9x2010 master snes9x2010
        mk "$WORK/snes9x2010"
        cp "$WORK/snes9x2010/snes9x2010_libretro.so" "$OUT/"
        ;;
    gambatte)
        fetch libretro/gambatte-libretro master gambatte
        mk "$WORK/gambatte"
        cp "$WORK/gambatte/gambatte_libretro.so" "$OUT/"
        ;;
    mgba)
        # nowsze mGBA nie ma już Makefile.libretro — tag 0.9.3 + CMake
        fetch mgba-emu/mgba 0.9.3 mgba
        command -v cmake >/dev/null 2>&1 || { say "brak cmake (pip install cmake / apt install cmake)"; exit 1; }
        ( cd "$WORK/mgba" && cmake -B build-arm64 $CMAKE_EXTRA \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-s" \
            -DBUILD_LIBRETRO=ON -DSKIP_LIBRARY=ON -DBUILD_QT=OFF -DBUILD_SDL=OFF \
            -DBUILD_GL=OFF -DBUILD_GLES2=OFF -DBUILD_ROM_TEST=OFF -DBUILD_SUITE=OFF \
            -DUSE_FFMPEG=OFF -DUSE_ZLIB=OFF -DUSE_MINIZIP=OFF -DUSE_PNG=OFF \
            -DUSE_LIBZIP=OFF -DUSE_SQLITE3=OFF -DUSE_ELF=OFF -DUSE_JSON_C=OFF \
            -DUSE_LZMA=OFF >/dev/null && \
          cmake --build build-arm64 --target mgba_libretro -j"$JOBS" >/dev/null )
        cp "$WORK/mgba/build-arm64/mgba_libretro.so" "$OUT/"
        ;;
    genesis_plus_gx)
        fetch libretro/Genesis-Plus-GX master genesis_plus_gx
        mk "$WORK/genesis_plus_gx" -f Makefile.libretro
        cp "$WORK/genesis_plus_gx/genesis_plus_gx_libretro.so" "$OUT/"
        ;;
    pcsx_rearmed)
        fetch libretro/pcsx_rearmed master pcsx_rearmed
        mk "$WORK/pcsx_rearmed" -f Makefile.libretro
        cp "$WORK/pcsx_rearmed/pcsx_rearmed_libretro.so" "$OUT/"
        ;;
    *)
        say "nieznany rdzeń: $core (dostępne: nestopia snes9x snes9x2010 gambatte mgba genesis_plus_gx pcsx_rearmed)"
        exit 1
        ;;
    esac
    say "OK: $core"
done

n=$(ls "$OUT"/*_libretro.so 2>/dev/null | wc -l)
say "Gotowe: $n rdzeni w $OUT/ ($(du -sh "$OUT" | cut -f1))"
say "Następnie: CORES_DIR=$OUT ./scripts/make_deb.sh  (rdzenie trafią do głównego .deb)"
