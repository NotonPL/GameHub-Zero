# GameHub Zero — ETAP 1: Audyt środowiska i ekosystemu

Data audytu: 2026-12-20
Metoda: analiza repozytoriów publicznych (GitHub API), dokumentacji Gh0st OS, oraz
parametrów środowiska budowania. **Żaden system nie został zmodyfikowany, żaden
emulator nie został zainstalowany** — zgodnie z poleceniem wstępnym.

> Uwaga o wiarygodności: poniższe fakty pochodzą z dokumentacji i repozytoriów
> projektów Cardputer Zero (stan na datę audytu). Testy na fizycznym urządzeniu
> nie były możliwie w tym środowisku roboczym — punkty wymagające testu na
> sprzęcie są oznaczone wprost w macierzy zgodności (sekcja 7).

---

## 1. Identyfikacja systemu: czym dokładnie jest Gh0stOS

**Gh0st OS to nie „Raspberry Pi OS z nakładką"** — to samodzielny system:

| Cecha | Wartość |
|---|---|
| Repozytorium | `therezor/CardPuterZeroOS` (ok. 336★, licencja MIT dla kodu Rust) |
| Wersja w dniu audytu | **v0.7.1 beta** (release z 2026-12-11) |
| Podstawa | **Debian 13 (trixie)**, budowany z przypiętych wejść w kontenerze (`docs/image-build.md`) |
| Menedżer pakietów | **apt / dpkg** ( Debian ) — NIE pacman, NIE apk |
| Repozytoria apt | oficjalne repo M5Stack: `m5stack/CardputerZeroRepository` (arch=arm64, `.deb` z GitHub Releases, podpisane GPG) |
| Model aplikacji | statyczne binarki musl (`aarch64-unknown-linux-musl`), każda aplikacja 1–2 MB, jeden wątek + pętla poll |
| SDK | **SDK v1** (`gh0st-app`): Rust, oraz **C / C++ / Python** przez ABI C (`libgh0st_app`) |
| Sandbox | każda aplikacja w własnym sandboxie i cgroupu, **żadna aplikacja nie dostaje roota** |
| Instalacja aplikacji | 4 pliki: binarka → `/usr/share/APPLaunch/bin/`, wpis `.desktop` → `/usr/share/APPLaunch/applications/`, ikona PNG, plik licencji SDK → opakowane w `.deb` |
| Build aplikacji | `cargo build --release --target aarch64-unknown-linux-musl` (linker `rust-lld`, bez krzyżowego gcc) lub narzędzia: `CardputerZero/AppBuilder` (`czdev`, CI buduje `.deb` aarch64) |

### Kontrakt aplikacji istotny dla launchera (z `docs/apps.md`, `docs/sdk.md`)

- **Ekran panela:** `LV_LINUX_FBDEV_DEVICE` / `APPLAUNCH_LINUX_FBDEV_DEVICE` → zwykle `/dev/fb_lcd`, panel **320×170**.
- **Klawiatura:** `LV_LINUX_KEYBOARD_DEVICE` → węzeł evdev klawiatury (w sandboxie: własny urządzenie uinput tworzone przez `gh0st-helper app-keyboard`). Symbol layer: `APPLAUNCH_LINUX_KEYBOARD_MAP`.
- **HDMI/TV:** wpis `.desktop` z `X-Gh0st-Screen=any` dostaje na TV okno **własnego rozmiaru** (bez tego: panel 320×170 skalowany). Aplikacje X11 otwierają się na TV z pełnym oknem — na Gh0st działa X11/Xwayland.
- **Klawisze:** aplikacje na „shell link" (`GH0ST_SHELL_FD`) dostają klawisze jako komunikaty; aplikacje rysujące własny ekran czytają evdev bezpośrednio.
- **Proces:** własna grupa procesów, cwd `/usr/share/APPLaunch`, stdout/stderr → journal.
- **Uwaga budowlana:** target Cortex-A53 CM0 **nie ma rozszerzeń krypto** — `-C target-feature=-aes,-sha2` (dla C: kompilacja bez `-march=armv8-a+aes`). Inaczej `SIGILL`.

---

## 2. Sprzęt (fakty z dokumentacji, nie zgadywanie)

| Element | Wartość | Konsekwencja dla GameHub Zero |
|---|---|---|
| SoC | RP3A0 = Broadcom **BCM2837** (Raspberry Pi CM0 / SiP) | sterowniki Broadcom/VC4 jak w Pi, ale własna płyta |
| CPU | 4× **Cortex-A53 @ ~1 GHz**, bez crypto ext. | emulacja 8/16-bit OK; PS1/PSP/NDS pod znakiem zapytania |
| RAM | **512 MB LPDDR2** | jeden emulator naraz, launcher ≤ ~30–50 MB |
| GPU | VideoCore IV (GL stack jak Pi) | GLES2 dostępne (Retro-Zero używa EGL/GLES2) |
| Ekran wbudowany | 1.9″ **ST7789V3 SPI, 320×170 RGB565** | własny framebuffer `/dev/fb_lcd` |
| HDMI | wyjście do **1080p60** | DRM/KMS connector w `/sys/class/drm/` |
| Klawiatura | 46 klawiszy, kontroler **TCA8418** (I2C) | evdev; mapowanie symbol layer przez env |
| Sieć/SB | Wi-Fi 2.4 GHz (BCM43439), **BT 4.2/BLE**, Ethernet 10/100, USB 2.0 (dwc2 host-only) | pady USB/Bluetooth realne |
| Zasilanie | brak suspend-to-RAM (BCM2837) | polityka: szybki start + blanking |

---

## 3. Przegląd repozytoriów Cardputer Zero (wymagane przed startem)

### 3.1 System i SDK

| Repo | ★ | Rola w projekcie |
|---|---|---|
| `therezor/CardPuterZeroOS` | 336 | **Gh0st OS** — SDK v1, dokumentacja (`docs/sdk.md`, `apps.md`, `isolation.md`), wzorzec statycznych binarek musl |
| `m5stack/CardputerZeroRepository` | 65 | oficjalne repo apt `.deb` (arm64) dla aplikacji — kanał dystrybucji GameHub Zero |
| `m5stack/M5Cardputer-UserDemo` | 372 | demo M5, m.in. emulator `CardputerZero-Emulator` (pierwszy dowód rozdzielczości 320×170) |
| `m5stack/M5Cardputer` | 422 | oficjalna biblioteka M5 dla Cardputera (ADV) |

### 3.2 Ekosystem aplikacji / budowanie

| Repo | ★ | Uwagi |
|---|---|---|
| `CardputerZero/AppBuilder` | 74 | `czdev` (Python), CI cross-build dowolnego repo → `.deb` aarch64, publikacja do Store |
| `CardputerZero/Template` | 73 | oficjalny szablon aplikacji: **LVGL + CMake, desktop SDL preview + build na framebuffer urządzenia** |
| `CardputerZero/Emulator` | 26 | oficjalny emulator aplikacji na desktop (testy bez urządzenia) |
| `CardputerZero/launcher` | 91 | stock launcher M5 (APPLaunch) — kontrakt `.desktop` |
| `CardputerZero/CardputerZeroCollection` | 17 | katalog wszystkich projektów społeczności |
| `CardputerZero/skill`, `AdvaScript/cardputer-zero-skill` | 23 / 10 | skille agentów AI pod development aplikacji |
| `Prophet60191/m5stack-cardputer-zero-app-guide` | 15 | praktyczny przewodnik natywnych aplikacji |
| `kkazakov/cardputer-zero-alpine-linux` | — | fork Alpine: **dokumentacja hardware pass** (HDMI desktop Sway opt-in, LCD lock, hotplug HDMI consent-only, `cpz-desktop start`) — cenne źródło wiedzy o HDMI na tym sprzęcie |
| `eggfly/CardputerZero-AppBuilder-Release` | — | wcześniejszy build system apki M5 |

### 3.3 Bezpośrednio gry / emulacja (najbliższe referencje)

| Repo | ★ | Uwagi |
|---|---|---|
| `geo-tp/Retro-Zero` | 78 | **frontend libretro na Cardputer Zero**: LVGL + EGL/GLES2, prebuilt rdzenie `.so` aarch64 pobierane on-demand, ROM-y w `/home/pi/roms/*`, pady USB/BT, zapisy per system. Dowód, że NES→GBA→MD→PS1 odpalają się na tym sprzęcie |
| `toyoshim-i/czx` | — | **C++20 multi-emulator** (m.in. `dosbox_pure` dla IBM PC/DOS, quasi88, MSX…), na Zero: **natywny fbdev + evdev** (bez SDL), na desktopie X11/SDL2; cross-build arm64 przez Docker; `install-on-device.sh` |
| `sipjjeo/cardputer-g850` | — | port emulatora kieszonkowego PC na Zero: czysty **fbdev + evdev**, `.deb` pod APPLaunch — wzorzec minimalnej aplikacji bez LVGL/SDL |
| `shapeless-kNt/cardputer-zero-keyboard-hotplug` | 2 | hotplug zewnętrznych klawiatur do APPLaunch |
| `dianjixz/M5CardputerZero-UserDemo` (emulator) | — | oryginalny emulator w demo M5 |
| `OSRdesign/cyberdeck-zero-launcher` | 21 | LVGL launcher/Store dla Pi cyberdecków (inspiracja UX) |
| `on-my-machine-works/kali-on-cardputerzero` | 98 | Kali na Zero — przykład cięższej dystrybucji na sprzęcie |

### 3.4 Upstream emulatorów (dostępność ARM64)

| Projekt | ★ | Licencja | ARM64 Linux | Status audytu |
|---|---|---|---|---|
| `libretro/RetroArch` + rdzenie | 14889 | GPL-3.0 | tak (buildbot/paczki aarch64) | rdzenie potwierdzone na Zero przez Retro-Zero |
| `scummvm/scummvm` | 2944 | GPL-3.0 | tak (oficjalne buildy) | **wymaga testu na urządzeniu** |
| `dosbox-staging/dosbox-staging` | 1858 | GPL-3.0 | tak (buildy aarch64) | wariant `dosbox_pure` (rdzeń libretro) udowodniony na Zero w czx |
| `duckstation` / PPSSPP | — | — | tak | **nie rekomendowane na A53@1GHz/512MB** |

---

## 4. Środowisko budowania tej sesji (fakty, nie założenia)

| Narzędzie | Status |
|---|---|
| gcc / g++ / make | jest (x86_64 Debian 12) |
| Python 3.11 + pip | jest |
| Node 22 + npm | jest |
| `gh` CLI | jest |
| cargo / rustc | **BRAK** — i **crates.io oraz static.rust-lang.org są niedostępne z sieci roboczej** |
| apt (repo Debian) | **niedostępne z sieci roboczej** (`deb.debian.org` zablokowany) |
| cmake / pkg-config / SDL2 | brak (cmożliwe do pozyskania z pypi) |
| Sieć | ✅ github.com, codeload, api.github.com, pypi.org — ❌ crates.io, deb.debian.org |

**Wniosek językowy (zgodnie z klauzulą „możesz zaproponować inne rozwiązanie"):**
Rust z SDK Gh0st był pierwszym wyborem, ale w tym środowisku roboczym niemożliwym
do uruchomienia (brak toolchainu i blokada crates.io). Implementacja GameHub Zero
prowadzi w **C99 + Linux (fbdev/evdev/uevent)** — co jest wprost wspierane przez
Gh0st SDK (C ABI `libgh0st_app`), zgodne ze wzorcami czx/g850 (najlepsze
udokumentowane aplikacje pełnoekranowe na Zero), i budowalne bez zewnętrznych
zależności. Opcjonalna warstwa SDL2 (dla TV/X11 i desktopowego podglądu) jest
projektowana jako backend wykrywany w runtime — nie twarda zależność.

Zasoby pobrane z GitHub (dozwolone hosty) na potrzeby implementacji:
- `azadkuh/sqlite-amalgamation` — amalgamation SQLite (`sqlite3.c/h`, domena publiczna),
- `dhepper/font8x8` — bitmapowy font 8×8 (do weryfikacji licencji przy integracji).

---

## 5. Kontrakt dwóch ekranów — co wiadomo ze sprzętu

| Fakt | Źródło | Wniosek |
|---|---|---|
| Panel = framebuffer (`/dev/fb_lcd`), 320×170 | Gh0st `apps.md` (env), czx/g850 (fbdev) | launcher rysuje przez **fbdev** — brak potrzeby X11 na panelu |
| HDMI = DRM/KMS, do 1080p60 | specyfikacja + `/sys/class/drm/` | detekcja hot-plug przez **status connectora + netlink uevent** (bez libudev) |
| Na TV Gh0st daje okno X11 aplikacjom `X-Gh0st-Screen=any` | `apps.md` | przy HDMI launcher/emulatory mogą użyć **X11/SDL2**, jeśli `DISPLAY` ustawione |
| Alpine fork: HDMI desktop opt-in, hotplug „consent-only", LCD lock po HDMI | `kkazakov/cardputer-zero-alpine-linux` | na tym sprzęcie **nie zakłada się niezależnych obrazów na dwóch ekranach bez sprawdzenia** — projektujemy tryby: Panel-only / HDMI-primary / TV+panel jako panel sterowania |
| Retro-Zero: GLES2 działa | README Retro-Zero | VideoCore IV ma sprawny EGL/GLES2 |

**Otwarte pytania do testu na urządzeniu (ETAP 4):**
1. Czy zewnętrzny proces emulatora (np. retroarch) w sandboxie Gh0st dostaje dostęp do `/dev/fb_lcd` i/lub X11?
2. Czy DRM na Gh0st obsługuje przełączanie hot-plug bez restartu procesu (KMS hotplug)?
3. Jaka jest realna wydajność PS1/PSP — oczekiwania: PS1 marginalnie, PSP nie.

---

## 6. Macierz zgodności platform (wynik audytu)

Legenda: ✅ udowodnione na sprzęcie (community) · 🟡 prawdopodobne, wymaga testu · 🔴 nie rekomendowane

| Platforma | Backend | ARM64 | Pasuje do Gh0stOS | RAM (szac.) | CPU (szac.) | Panel | HDMI | Pady | Test na Zero |
|---|---|---|---|---|---|---|---|---|---|
| NES | RetroArch (Nestopia/FCEUmm/QuickNES) | ✅ | ✅ | ~30–60 MB | niski | 🟡 | 🟡 | ✅ | ✅ Retro-Zero |
| SNES | RetroArch (Snes9x) | ✅ | ✅ | ~50–80 MB | niski/śr. | 🟡 | 🟡 | ✅ | ✅ Retro-Zero |
| GB / GBC | RetroArch (Gambatte/Gearboy) | ✅ | ✅ | ~30–50 MB | niski | 🟡 | 🟡 | ✅ | ✅ Retro-Zero |
| GBA | RetroArch (mGBA) | ✅ | ✅ | ~50–80 MB | średni | 🟡 | 🟡 | ✅ | ✅ Retro-Zero |
| SMS / Game Gear / Mega Drive | RetroArch (Genesis Plus GX) | ✅ | ✅ | ~40–70 MB | niski/śr. | 🟡 | 🟡 | ✅ | ✅ Retro-Zero |
| DOS | **DOSBox** (dosbox-staging / dosbox_pure) | ✅ | 🟡 | ~80–150 MB | średni/wysoki | 🟡 | 🟡 | ✅ | 🟡 czx (dosbox_pure) |
| ScummVM | ScummVM | ✅ | 🟡 | ~60–120 MB | niski/śr. | 🟡 | 🟡 | ✅ | 🔴 brak dowodu na Zero |
| PS1 | RetroArch (PCSX ReARMed) | ✅ | 🟡 | ~120–200 MB | wysoki | 🟡 | 🟡 | ✅ | 🟡 Retro-Zero (wymaga pomiaru FPS) |
| PSP | PPSSPP | ✅ | 🔴 | >250 MB | za wysoki | — | — | — | 🔴 odradza się (A53@1GHz) |
| NDS | — | 🟡 | 🔴 | — | za wysoki | — | — | — | 🔴 poza zakresem |
| Gry Linux ARM64 | natywnie / box64 (opcjonalnie) | ✅ | 🟡 | zależnie od gry | — | 🟡 | 🟡 | 🟡 | 🔴 wymaga gry x86→box64 tylko eksperymentalnie |
| GOG/Steam (pliki lokalne) | import plików; DOS → DOSBox; natywne ARM64 → Linux; x86 → komunikat | — | ✅ (tylko menedżer plików) | — | — | — | — | — | ✅ (to funkcja launchera, nie emulatora) |

**Priorytet wdrożenia:** NES → SNES → GB/GBC → GBA → Sega → DOS → ScummVM → (PS1 po testach) → reszta tylko po dowodach.

---

## 7. Ryzyka i ograniczenia (jawne)

1. **Brak testu na fizycznym urządzeniu w tej sesji** — wszystkie punkty „Panel/HDMI" oznaczone 🟡 wymagają ETAP 4 na sprzęcie. Nie tworzymy fikcyjnych wyników testów.
2. **Sandbox Gh0st a dostępy dzieci (procesy emulatorów)** — do zweryfikowania; na wypadek braku dostępu do fbdev/X11 przewidziano warianty: (a) emulator w procesie launchera przez libretro `dlopen` (jak Retro-Zero/czx), (b) wyłączenie izolacji dla launchera przez użytkownika (jawna prośba w UI, zgodna z mechanizmem Gh0st).
3. **512 MB RAM** — twarde limity: jeden emulator naraz, brak daemonów, bufor framebuffera 320×170×2 B ≈ 107 kB.
4. **Brak Rust w środowisku budowania** — patrz sekcja 4; C99 to świadoma zamiana, zgodna z kontraktem SDK (C ABI).
5. **Pobieranie BIOS/rdzeni** — launcher nigdy nie pobiera chronionych plików; tylko raportuje braki (checksumy wg znanych sum, jeśli dostępne lokalnie).
6. **Liczba bajtów kodu vs. zakres** — etapami: najpierw działający launcher (ETAP 2), potem RetroArch+DOSBox (ETAP 3), HDMI (ETAP 4), kontrolery (ETAP 5).

---

## 8. Wnioski architektoniczne wynikające z audytu

1. **Launcher = frontend + zewnętrzne backendy** (osobne procesy), zgodnie z założeniem projektu; kontrakt backendu opisany w `docs/architecture.md`.
2. **Panel przez fbdev, TV przez X11/SDL2 (jeśli dostępne), detekcja HDMI przez DRM sysfs + uevent** — bez zależności od libudev/SDL w jądrze launchera.
3. **Dystrybucja jako `.deb`** (apt + ewentualnie M5 CardputerZeroRepository / Store przez `czdev`), ikona PNG, wpis `.desktop` z `X-Gh0st-Screen=any` (bez `X-Gh0st-Permissions` —
  klawiatura sandboxa jest domyślna; `keyboard` dodamy przy ETAP 5).
4. **Budowanie statyczne/musl lub proste dinamiczne** — bez ciężkich zależności; SQLite amalgamation i font wbudowane w repo.
5. **Nie implementować PSP/NDS**; PS1 wyłącznie po pomiarach na urządzeniu.
