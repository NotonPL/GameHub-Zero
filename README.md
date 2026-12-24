# GameHub Zero

[![CI](https://github.com/NotonPL/GameHub-Zero/actions/workflows/ci.yml/badge.svg)](https://github.com/NotonPL/GameHub-Zero/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![Release v0.1.0](https://img.shields.io/badge/release-v0.1.0-blue.svg)](https://github.com/NotonPL/GameHub-Zero/releases)
[![Testy: 273 OK](https://img.shields.io/badge/testy-273%20OK-brightgreen.svg)](tests/test_all.c)

![GameHub Zero — retro launcher](docs/hero.png)

**Uniwersalny launcher emulatorów i gier dla M5Stack Cardputer Zero / Gh0st OS.**

GameHub Zero to frontend, nie monolityczny emulator: skanuje `~/Games/`
(auto-wykrywanie nowych gier — bez restartu), zarządza biblioteką i
uruchamia **zewnętrzne emulatory jako osobne procesy** (RetroArch, DOSBox,
ScummVM, gry natywne). Dodanie platformy = deskryptor backendu, bez
przebudowy launchera.

**Wykrywanie gier**: ROM-y po rozszerzeniu, **katalogi gier** po zawartości
(DOS = MZ bez PE, Windows = PE, Linux = ELF/<nazwa>), instalatory GOG
(`setup_*.exe` → kategoria *Windows*), **przeniesienie gry = ten sam wpis**
(stary wpis [missing] podąża za plikiem — bez duplikatów w All Games).

**Język interfejsu: angielski (domyślnie)**, polski, hiszpański i francuski
do przełączenia w *Settings → Language* (cykl EN → PL → ES → FR, zapis w
`config.json → ui.language`; zh/ja odroczone do czasu fontu CJK — bez
pudełek zamiast znaków).

**[⬇ Pobierz gamehub-zero_0.1.0_arm64.deb (arm64, ~0.65 MB)](https://github.com/NotonPL/GameHub-Zero/raw/v0.1.0/releases/gamehub-zero_0.1.0_arm64.deb)** ·
**[Jak dodać emulatory](docs/emulators.md)** ·
**[Diagnostyka `--check`](README.md#emulatory--jak-dodać-różne-platformy)**

![Ekran biblioteki gier — GameHub Zero](docs/screens/library.png)

| | |
|---|---|
| Panel | 320×170 (ST7789, framebuffer `/dev/fb_lcd`) |
| HDMI | hot-plug DRM/uevent + przełączanie fb, tryby z sysfs, pełny ekran z ramką; gra na TV (DRM, „Gra na TV”: Monitor 1/2/wyłącz); czarne wyjście po Esc |
| Wejście | evdev (TCA8418), `keymap.json` + **keybindy per gra** (`keybinds.json`) |
| Dane | SQLite (wbudowany amalgamation), config JSON |
| Build | C99, zero twardych zależności; statyczne zasoby w repo |

## Szybki start (PC / testy)

```sh
make            # build (x86_64)
make test       # testy jednostkowe (bez urządzeń)
./scripts/run_sim.sh   # symulator UI → klatki PNG
```

Tryb symulatora (wzorowany na `--sim` Gh0st SDK):

```sh
./gamehub-zero --sim out/
# stdin: key up | key down | key enter | key back | key f5 | key char:x
#        wait <ms> | scan | tick | quit
```

## Instalacja na urządzeniu (Gh0st OS)

Najprościej: **[pobierz `gamehub-zero_0.1.0_arm64.deb`](https://github.com/NotonPL/GameHub-Zero/raw/v0.1.0/releases/gamehub-zero_0.1.0_arm64.deb)**
(~0.65 MB — link prowadzi prosto do pliku; kopia także w katalogu `releases/`,
SHA256 w [notatce release'a](https://github.com/NotonPL/GameHub-Zero/releases/tag/v0.1.0))
i na urządzeniu:

```sh
sudo apt install ./gamehub-zero_0.1.0_arm64.deb
```

Budowanie od zera (statyczne musl, bez krzyżowego gcc — potrzebny tylko Python):

```sh
pip install ziglang
make zig                            # gamehub-zero-aarch64 (static, aarch64-linux-musl)
BIN=gamehub-zero-aarch64 ./scripts/make_deb.sh
```

Wariant klasyczny: `make TARGET=aarch64-linux-gnu && make deb` (gcc-aarch64-linux-gnu).

Uwaga: binarka budowana jest z `-mcpu=cortex_a53-aes-sha2` — bez rozszerzeń
krypto (na RP3A0 inaczej `SIGILL`, patrz `docs/audit.md`).

Aplikacja pojawi się w APPLaunch (wpis `X-Gh0st-Screen=any`; bez
`X-Gh0st-Permissions` — launcher czyta własną klawiaturę sandboxa, zgoda
pady USB/BT są obsługiwane przez evdev (do4 urządzeń, hotplug,
mapping A/B/Start/X → akcje — *Settings → Kontrolery*).
Bez roota — zgodnie z kontraktem Gh0st i skillami `gh0st-app`.

Wymagane emulatory (osobno, wg audytu `docs/audit.md`):

```sh
sudo apt install retroarch dosbox scummvm   # Debian 13 / repo Gh0st
```

Brakujący emulator = komunikat w UI („Brak emulatora: apt install …"), nigdy awaria.

## Emulatory — jak dodać różne platformy

Launcher sam nie emuluje — wykrywa zainstalowane emulatory i uruchamia
właściwy dla platformy gry. Pełna instrukcja: [`docs/emulators.md`](docs/emulators.md).

**Na urządzeniu (najszybciej):**

```sh
./scripts/install_emulators.sh   # apt: retroarch + dosbox + scummvm (+ rdzenie, jeśli są w repo)
gamehub-zero --check             # 0 = wszystko gotowe, 1 = są braki — pokaże, co doinstalować
```

**Co z czym działa:**

| Platformy | Backend | Pakiet |
|---|---|---|
| NES, SNES, GB, GBC, GBA, SMS, GG, MD, PS1 | RetroArch + osobne rdzenie `*_libretro.so` | `sudo apt install retroarch` |
| DOS (plik, **katalog gry**, `.zip`) | DOSBox / DOSBox-Staging — launcher sam znajduje `exe/com/bat` w katalogu, zip rozpakowuje (`unzip`) | `sudo apt install dosbox` |
| Przygodowe (katalog + plik `.scummvm`) | ScummVM | `sudo apt install scummvm` |
| Linux aarch64 (plik **lub katalog** z `gra`/`gra.sh`) | binarka gry (ELF ARM64) | — |
| Windows / instalatory GOG (`setup_*.exe`) | **bez backendu** — gra jest widoczna w bibliotece, start pokazuje jawny komunikat (brak Wine/Box64) | — |

**Rdzenie libretro** (bez nich RetroArch nie odpali żadnej z 9 platform):
skopiuj pliki `*_libretro.so` do `~/Games/Config/retroarch/cores/`
(albo `apt-cache search libretro` — jeśli repo je ma). Domyślne mapowanie
platforma → rdzeń, warianty i rozwiązywanie problemów:
`docs/emulators.md` §2 i §8.

**Własny emulator bez programowania:** plik JSON w
`~/Games/Config/backends/` — `{ "id", "platforms", "exe", "argv": ["{rom}"] }`
(pełny format w `docs/emulators.md` §6). Po każdej zmianie: `gamehub-zero --check`.

## Struktura gier (prompt §5)

```
~/Games/
├── Nintendo/{NES,SNES,GameBoy,GameBoyColor,GameBoyAdvance,NintendoDS}/
├── Sega/{MasterSystem,GameGear,MegaDrive}/
├── Sony/{PS1,PSP}/
├── DOS/<NazwaGry>/          # EXE, COM, BAT, ZIP (z exe/com/bat w środku)
├── ScummVM/                 # pliki *.scummvm
├── Linux/                   # ELF aarch64
├── Other/
├── BIOS/                    # tylko wykrywanie — launcher nigdy nie pobiera BIOS
├── Saves/<platforma>/<gra>/
├── States/<platforma>/<gra>/
├── Screenshots/
└── Config/
    ├── config.json          # ustawienia (domyślne tworzone przy starcie)
    ├── keymap.json          # mapowanie klawiszy (F4 na ekranie Kontrolery)
    ├── keybinds.json        # keybindy per gra (Szczegóły → Keybindy)
    └── backends/*.json      # własne backendy (pluginy JSON)
```

## Skróty klawiszowe (domyślne)

| Klawisz | Akcja |
|---|---|
| ↑ ↓ ← → | nawigacja / zmiana wartości (też bez Fn: **F/X/Z/C**) |
| w grach (RetroArch) | kierunki **F/X/Z/C bez Fn**, A=Spacja, B=Shift; zmiana: Szczegóły → Keybindy |
| Enter | wybierz / uruchom |
| Esc | powrót; na Home — wyjście; w grze — zakończ (2×) |
| F1 / F2 / F3 | Wszystkie gry / Ulubione / Emulatory |
| F5 | szybkie uruchomienie gry z listy |
| F4 | zapis `keymap.json` (ekran Kontrolery) |
| F10 | Ustawienia (pełne; Display i System Info na końcu listy Ustawień) |

## Architektura i etapy

- `docs/audit.md` — ETAP 1: audyt Gh0st OS, sprzętu i repozytoriów Cardputer Zero
  (macierz zgodności platform, ograniczenia, ryzyka).
- `docs/architecture.md` — moduły, kontrakt backendu, display manager, testy, roadmap.
- `docs/platforms.md` — żywa checklista zgodności platform (uzupełniana po testach na sprzęcie).

| Etap | Zakres | Status |
|---|---|---|
| 1 | Audyt środowiska i ekosystemu | ✅ `docs/audit.md` |
| 2 | Minimalny launcher (UI, skan, biblioteka, procesy, config, klawiatura) | ✅ `make test` (273 testy), symulator |
| 3 | Emulator Manager: RetroArch (NES…PS1) + DOSBox + ScummVM | ✅ detekcja/argv/eksport configów; ⏳ test na urządzeniu |
| 4 | HDMI: hot-plug, przełączanie, polityki, rozdzielczości | ✅ detekcja + przełączanie fb + tryby sysfs + ramka (mock w testach); ⏳ na sprzęcie |
| 5 | Kontrolery USB/BT + profile mapowania | ⏳ |
| 6–8 | PS1 po testach, optymalizacja, finalizacja | ⏳ |

## Bezpieczeństwo

- launcher tylko **czyta** pliki gier; nie usuwa zapisów bez potwierdzenia w UI;
- nie pobiera BIOS/rdzeni/skryptów; nie używa `system()` — wyłącznie `execvp` z listy argv;
- logi: `~/.local/share/gamehub-zero/logs/` (rotacja 512 KB × 5);
- konfiguracja i biblioteka przeżywają awarię launchera (pliki na dysku).

## Zrzuty (tryb `--sim`, panel 320×170)

| Home | Biblioteka | Emulatory |
|---|---|---|
| ![home](docs/screens/home.png) | ![library](docs/screens/library.png) | ![emulators](docs/screens/emulators.png) |

| Wyświetlacz | System | Dialog braku emulatora |
|---|---|---|
| ![display](docs/screens/display.png) | ![system](docs/screens/system.png) | ![dialog](docs/screens/dialog.png) |

## Licencja

**MIT** — otwarta dla wszystkich: możesz używać, modyfikować i
dystrybuować (także komercyjnie), pod warunkiem zachowania informacji
o autorstwie. Pełny tekst: [`LICENSE`](LICENSE).

## Zasoby wbudowane (licencje)

- **SQLite amalgamation** — domena publiczna (`vendor/sqlite-amalgamation-master/`)
- **font8x8** (Daniel Hepper) — Public Domain (`vendor/font8x8-master/`)
