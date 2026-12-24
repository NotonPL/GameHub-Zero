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
    if command -v "$pkg" >/dev/null 2>&1; then
        say "OK: $pkg już zainstalowany ($(command -v "$pkg"))"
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
install_one mupen64plus-ui-console  # N64 (opcjonalnie — alternatywa dla rdzeni libretro)
install_one fs-uae        # Amiga (opcjonalnie)
install_one unzip          # rozpakowywanie gier DOS z .zip

say "== 3/4 Rdzenie libretro — najpopularniejsze (dynamiczne szukanie) =="
# Nie zgadujemy nazw pakietów: szukamy po kluczach i instalujemy to,
# co apt znajdzie. Klucze = rdzenia domyślne GameHub Zero
# (docs/emulators.md §2: nestopia, snes9x, gambatte, mgba,
#  genesis_plus_gx, pcsx_rearmed).
CORE_KEYS="nestopia snes9x gambatte mgba genesisplusgx genesis_plus_gx pcsx"
avail="$(apt-cache search --names-only 'libretro-' 2>/dev/null | awk '{print $1}' | grep -v -- '-core-info' || true)"
installed=0
if [ -n "${avail:-}" ]; then
    for k in $CORE_KEYS; do
        for p in $avail; do
            case "$p" in
                *"$k"*)
                    if $APT install -y "$p" >/dev/null 2>&1; then
                        say "OK: rdzeń $p"
                        installed=1
                    fi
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
