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
install_one retroarch     # NES, SNES, GB, GBC, GBA, Sega, PS1 (przez rdzenie)
install_one dosbox        # gry DOS (obsługiwany też dosbox-staging)
install_one scummvm       # gry przygodowe

say "== 3/4 Rdzenie libretro (jeśli są w repozytorium) =="
# Nazwy pakietów różnią się między dystrybucjami — nie zgadujemy:
# pytmamy apt o wszystko z 'libretro-' (poza samymi plikami .info).
cores="$(apt-cache search --names-only '^libretro-' 2>/dev/null | awk '{print $1}' | grep -v -- '-core-info' || true)"
if [ -n "${cores:-}" ]; then
    for c in $cores; do
        $APT install -y "$c" >/dev/null 2>&1 && say "OK: rdzeń $c" || true
    done
    say "Zainstalowane pakiety libretro (jeśli jakieś były w repo)."
else
    say "— repo nie ma pakietów libretro-*"
    say "  pobierz rdzenie wg docs/emulators.md §2 (online updater / ręcznie)"
    say "  i wrzuć je do: ~/Games/Config/retroarch/cores/"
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
