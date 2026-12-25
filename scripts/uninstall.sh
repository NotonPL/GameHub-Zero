#!/bin/sh
# GameHub Zero — usuwanie aplikacji (działa nawet gdy binarka nie odpowiada).
# Użycie:
#   sh uninstall.sh            → usuń aplikację, dane zostają
#   sh uninstall.sh --purge    → czyste usunięcie (aplikacja + jej dane)
#   sh uninstall.sh --dryrun [--purge]  → pokaż plan, nic nie rób
#   sh uninstall.sh --yes [--purge]     → bez pytania o potwierdzenie
# Twoje GRY (~/Games/<platformy>/), save'y, stany i BIOS NIGDY nie są usuwane.
set -e

PURGE=0; YES=0; DRY=0
for a in "$@"; do
    case "$a" in
        --purge)   PURGE=1 ;;
        --yes|-y)  YES=1 ;;
        --dryrun)  DRY=1 ;;
        -h|--help)
            sed -n '2,8p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) echo "nieznana opcja: $a (patrz --help)"; exit 2 ;;
    esac
done

HOME_DIR="${GAMEHUB_HOME:-$HOME}"
DATA="$HOME_DIR/.local/share/gamehub-zero"
CFG="$HOME_DIR/Games/Config"

# kandydaci na czyste usunięcie — tylko pliki tworzone przez launcher
TARGETS="$DATA
$CFG/config.json
$CFG/keybinds.json
$CFG/keymap.json
$CFG/dosbox
$CFG/retroarch/append.cfg"

echo "GameHub Zero — usuwanie aplikacji"
echo "To spowoduje:"
echo "  - usunięcie aplikacji: sudo dpkg -r gamehub-zero"
if [ "$PURGE" = 1 ]; then
    echo "  - usunięcie danych aplikacji:"
    echo "$TARGETS" | while IFS= read -r t; do
        if [ -e "$t" ]; then echo "      $t"; fi
    done
else
    echo "  (konfiguracja i baza biblioteki zostają — dodaj --purge żeby je usunąć)"
fi
echo "Twoje GRY, zapisy, stany i pliki BIOS NIE są ruszane."

if [ "$DRY" = 1 ]; then
    echo "Próba sucha — nic nie zostało usunięte."
    exit 0
fi

if [ "$YES" != 1 ]; then
    printf "Kontynuować? [t/n] "
    read -r ans || ans=n
    case "$ans" in t|T|y|Y) ;; *) echo "Anulowano."; exit 0 ;; esac
fi

if [ "$PURGE" = 1 ]; then
    echo "$TARGETS" | while IFS= read -r t; do
        if [ -e "$t" ]; then
            echo "Usuwam $t..."
            rm -rf "$t"
        fi
    done
fi

echo "Usuwam pakiet (dpkg -r gamehub-zero)..."
if [ "$(id -u)" = 0 ]; then
    dpkg -r gamehub-zero
else
    sudo dpkg -r gamehub-zero
fi
echo "GameHub Zero usunięte. Twoje gry nadal są w $HOME_DIR/Games."
if [ "$PURGE" != 1 ]; then
    echo "Dane zostają: $DATA i $CFG/config.json (usuń: sh uninstall.sh --purge)"
fi
