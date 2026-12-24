#!/bin/sh
# Uruchamia symulator: fixture gier + skrypt klawiszy + klatki PNG
set -e
cd "$(dirname "$0")/.."
make gamehub-zero >/dev/null
DEMO="${GAMEHUB_HOME:-/tmp/gamehub-demo}"
FRAMES=/tmp/gamehub-frames

if [ ! -d "$DEMO/Games/Nintendo/NES" ]; then
    mkdir -p "$DEMO/Games/Nintendo/NES" "$DEMO/Games/DOS/MortalKombat" "$DEMO/Games/ScummVM"
    printf 'FAKE' > "$DEMO/Games/Nintendo/NES/Super Mario Bros.nes"
    printf 'FAKE' > "$DEMO/Games/Nintendo/NES/Zelda.nes"
    printf 'MZ' > "$DEMO/Games/DOS/MortalKombat/MK.EXE"
    printf 'monkey' > "$DEMO/Games/ScummVM/Monkey Island.scummvm"
fi

rm -rf "$FRAMES"
GAMEHUB_HOME="$DEMO" ./gamehub-zero --sim "$FRAMES" <<'KEYS'
key enter
key back
key down
key down
key down
key down
key down
key down
key down
key down
key down
key enter
key back
key down
key enter
key back
quit
KEYS
python3 scripts/sim2png.py "$FRAMES"
echo "Klatki PNG: $FRAMES-png/"
