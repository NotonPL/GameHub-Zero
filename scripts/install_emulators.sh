#!/usr/bin/env bash
# GameHub Zero — instalacja emulatorów na urządzeniu (Gh0st OS / Debian).
# TO RĘCZNY SKRYPT TERMINALOWY: uruchamia go UŻYTKOWNIK w terminalu
# (stąd sudo/apt — aplikacja NIE uruchamia go nigdy i NIE jest w .deb).
# Uruchom na Cardputer Zero z dostępem do sieci:
#     ./scripts/install_emulators.sh
# Potem:  gamehub-zero --check     (0 = wszystko gotowe, 1 = są braki)
set -u

say()  { printf '%s\n' "$*"; }
fail() { printf 'BŁĄD: %s\n' "$*" >&2; exit 1; }

command -v apt-get >/dev/null 2>&1 || fail "brak apt-get — to nie jest system Debian/Gh0st OS"
APT="apt-get"
[ "$(id -u)" = "0" ] || {
    command -v sudo >/dev/null 2>&1 || fail "potrzebne root albo sudo"
    APT="sudo apt-get"
}

say "== 1/4 Aktualizacja indeksów pakietów =="
if ! $APT update; then
    say "OSTRZEŻENIE: apt update nie powiodło się (brak sieci?) — kontynuuję z lokalnymi indeksami"
fi

install_one() {
    local pkg="$1"
    local bin="${2:-$1}"
    # Package names and executable names are not always identical (vice ->
    # x64sc, fuse-emulator -> fuse).  dpkg also detects packages whose binary
    # is in /usr/games and therefore absent from the GUI's PATH.
    if command -v dpkg-query >/dev/null 2>&1 && \
       dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q 'ok installed'; then
        say "OK: pakiet $pkg już zainstalowany"
        return 0
    fi
    if command -v "$bin" >/dev/null 2>&1; then
        say "OK: $bin już zainstalowany ($(command -v "$bin"))"
        return 0
    fi
    say "→ instaluję $pkg ..."
    if $APT install -y "$pkg"; then
        say "OK: $pkg"
    else
        say "BRAK: $pkg niedostępny w repo — zainstaluj ręcznie albo zobacz docs/emulators.md"
    fi
}

say "== 2/4 Emulatory =="
install_one retroarch     # NES, SNES, GB, GBC, GBA, N64, Sega, PS1, Amiga (przez rdzenie)
install_one dosbox        # gry DOS (obsługiwane też dosbox-staging i dosbox-x)
install_one scummvm       # gry przygodowe
install_one vice x64sc    # C64 (pakiet vice, binarka x64sc)
install_one fuse-emulator fuse  # ZX Spectrum (nie mylić z systemowym fuse)
install_one hatari        # Atari ST
install_one stella        # Atari 2600
install_one mupen64plus-ui-console mupen64plus  # N64 (alternatywa dla rdzenia)
install_one fs-uae        # Amiga (alternatywa dla rdzenia)
install_one unzip         # rozpakowywanie gier DOS z .zip

say "== 3/4 Rdzenie libretro — najpopularniejsze (dynamiczne szukanie) =="
# Klucze są znormalizowanymi nazwami rdzeni domyślnych z gz_config.c.
# Porównujemy końcówkę znormalizowanej nazwy pakietu: libretro-genesis-plus-gx
# i libretro_genesis_plus_gx są równoważne, ale snes9x2010 nie jest błędnie
# uznawany za domyślny snes9x, a mupen64plus_next_develop za mupen64plus_next.
CORE_KEYS="nestopia snes9x gambatte mgba genesisplusgx pcsxrearmed mupen64plusnext puae mednafenpcefast stella prosystem handy mednafenwswan race"
avail="$(apt-cache search --names-only 'libretro-' 2>/dev/null | awk '{print $1}' | grep -v -- '-core-info' || true)"
installed=0
if [ -n "${avail:-}" ]; then
    for p in $avail; do
        pnorm="$(printf '%s' "$p" | tr '[:upper:]' '[:lower:]' | tr -cd 'a-z0-9')"
        for k in $CORE_KEYS; do
            case "$pnorm" in
                *"$k")
                    if $APT install -y "$p" >/dev/null 2>&1; then
                        say "OK: rdzeń $p"
                        installed=1
                    fi
                    break
                    ;;
            esac
        done
    done
fi
if [ "$installed" = "0" ]; then
    say "— nie znaleziono pakietów libretro w repo"
    say "  opcja A: zainstaluj gamehub-zero-cores z release GitHub"
    say "           (sudo apt install ./gamehub-zero-cores_*_arm64.deb)"
    say "  opcja B: wg docs/emulators.md §2 i wrzuć do:"
    say "           ~/Games/Config/retroarch/cores/"
fi

say "== 4/4 Diagnostyka GameHub Zero =="
mkdir -p ~/Games/Config/retroarch/cores 2>/dev/null || true
if command -v gamehub-zero >/dev/null 2>&1; then
    gamehub-zero --check || true
else
    say "gamehub-zero nie jest w PATH — uruchom z katalogu repo:"
    say "    ./gamehub-zero --check"
fi

say ""
say "Gotowe. Szczegóły: docs/emulators.md  |  lista platform: docs/platforms.md"
