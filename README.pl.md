<p align="center">
  <img src="docs/banner.png" alt="GameHub Zero" width="830">
</p>

<p align="center">
  <a href="../../actions/workflows/ci.yml"><img src="https://github.com/NotonPL/GameHub-Zero/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-green.svg" alt="Licencja: MIT"></a>
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/NotonPL/GameHub-Zero" alt="Wydanie"></a>
  <img src="https://img.shields.io/badge/testy-775%20OK-brightgreen.svg" alt="Testy: 775 OK">
  <img src="https://img.shields.io/badge/platformy-arm64%20%2B%20amd64-blue.svg" alt="Platformy: arm64 i amd64">
</p>

<p align="center">
  <a href="README.md">English</a> · <b>Polski</b>
</p>

**GameHub Zero** to launcher gier retro na **M5Stack Cardputer Zero**
(Gh0st OS). Skanuje folder `~/Games`, rozpoznaje co masz — gry DOS-owe,
kartridże, przygodówki ScummVM, natywne gry Linuksa — i uruchamia każdą przez
właściwy emulator. Obsługuje mały panel 320×170 i HDMI z hot-plugiem, do
czterech padów USB/Bluetooth i mówi w sześciu językach. Launcher to jedna
binarka w C bez zależności; emulatory działają jako osobne procesy.

## Pobieranie

**[⬇ gamehub-zero_arm64.deb](https://github.com/NotonPL/GameHub-Zero/releases/latest)**
— jeden plik: launcher **plus 7 dołączonych rdzeni libretro** (NES, SNES,
GB/GBC, GBA, Master System/Game Gear/Mega Drive, PS1), więc konsolki
działają od razu. Sumy kontrolne w pliku `SHA256SUMS` przy każdym wydaniu.

## Instalacja

Najszybciej — wpisz to **wprost na Cardputerze**:

```sh
wget https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb \
  && sudo apt install ./gamehub-zero_arm64.deb
```

<details>
<summary>Z weryfikacją sumy sha256 (opcjonalnie)</summary>

```sh
wget https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb \
     https://github.com/NotonPL/GameHub-Zero/releases/latest/download/SHA256SUMS
sha256sum -c --ignore-missing SHA256SUMS && sudo apt install ./gamehub-zero_arm64.deb
```

</details>

Nie masz `wget`? Użyj `curl -fLO <adres>`. Wolisz przeglądarkę? Pobierz `.deb`
z [najnowszego wydania](../../releases/latest) i prześlij na urządzenie.
Potem:

```sh
sudo apt install retroarch dosbox scummvm   # emulatory z Debiany
gamehub-zero --check                        # pokaże, co gotowe, czego brakuje
```

Aktualizujesz z 0.1.x, gdzie rdzenie były osobnym pakietem
`gamehub-zero-cores`? Wersja 0.2.1 przejmuje go automatycznie — nic nie
musisz usuwać ręcznie.

Gry wrzuć do `~/Games/` (struktura tworzy się przy pierwszym uruchomieniu —
układ opisany niżej), uruchom **GameHub Zero** z menu APPLaunch i graj.

## Aktualizacje

Koniec z ręcznym przegrywaniem plików — gdy tu pojawi się nowa wersja:

```sh
sudo gamehub-zero --update         # pobiera najnowsze wydanie, weryfikuje sha256, instaluje przez dpkg
sudo gamehub-zero --update-check   # tylko sprawdza, czy jest coś nowego
```

Wydania zawierają pakiety **arm64** (Cardputer Zero) i **amd64** (Debian/x86-64);
aktualizator automatycznie wybiera architekturę. Zapytania sieciowe mają
twardy limit czasu i zgłaszają timeout zamiast zawieszać się bez końca.

Masz wersję starszą niż 0.2.3 i powłoka pisze `gamehub-zero: nie znaleziono
polecenia`? Binarka leżała tylko w `/usr/share/APPLaunch/bin/` — wywołaj ją
raz pełną ścieżką (przy okazji zainstaluje się komenda `gamehub-zero`):

```sh
sudo /usr/share/APPLaunch/bin/gamehub-zero --update
```

Albo zainstaluj ponownie jedną komendą (działa z każdej wersji):

```sh
curl -fsSL https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb -o /tmp/gz.deb && sudo dpkg -i /tmp/gz.deb
```

To jedyna funkcja sieciowa aplikacji i nigdy nie działa sama z siebie.

## Odinstalowanie

```sh
sudo gamehub-zero --uninstall          # usuń aplikację (dpkg -r); konfiguracja i baza zostają
sudo gamehub-zero --uninstall-purge    # czyste usunięcie: aplikacja + jej konfiguracja, baza i logi
```

Obie komendy pytają o potwierdzenie (`--yes` pomija pytanie). **Twoje gry,
zapisy, stany i pliki BIOS nigdy nie są ruszane** — czyste usunięcie kasuje
tylko pliki launchera (`~/.local/share/gamehub-zero/`,
`~/Games/Config/config.json`, `keybinds.json`, `keymap.json`, `dosbox/`,
`retroarch/append.cfg`). Chcesz zobaczyć plan bez usuwania? Użyj zmiennej
`GAMEHUB_UNINSTALL_DRYRUN=1`.

Masz wersję starszą niż 0.2.4, bez tych komend? Usuń pakiet wprost albo
użyj awaryjnego skryptu z tego repozytorium:

```sh
sudo dpkg -r gamehub-zero                                   # usuń aplikację
curl -fsSL https://raw.githubusercontent.com/NotonPL/GameHub-Zero/main/scripts/uninstall.sh -o /tmp/gz-uninstall.sh
sh /tmp/gz-uninstall.sh --purge                             # czyste usunięcie, działa z każdej wersji
```

## Rozwiązywanie problemów

**Nie wykrywa gier albo `--update` mówi, że GitHub jest nieosiągalny?**
Uruchom wbudowaną diagnostykę i wklej raport, prosząc o pomoc:

```sh
gamehub-zero --doctor          # ścieżki, uprawnienia, wykryte gry, baza, sieć, zegar
sudo gamehub-zero --doctor     # to samo jako root (INNY katalog domowy!)
```

Raport sprawdza, gdzie launcher szuka gier (domyślnie `~/Games` — i ostrzega,
jeśli `games_path` w configu wskazuje gdzie indziej), wypisuje widziane pliki,
uruchamia próbny skan i testuje połączenie z GitHubem z konkretną wskazówką
(DNS? brak sieci? przestawiony zegar — certyfikaty TLS wymagają sensownej daty?).

Najczęstsze przyczyny „nie wykrywa gier":
- launcher uruchomiony przez `sudo`/jako root, a gry leżą w `~/Games`
  zwykłego użytkownika (katalog domowy roota to `/root`) — uruchom normalnie
  albo sprawdź `sudo gamehub-zero --doctor`, jakie ścieżki widzi root;
- gry wrzucone poza `~/Games/<platforma>/`;
- `games_path` w `~/Games/Config/config.json` wskazuje inny folder
  (Ustawienia → przywróć domyślne albo popraw plik).

## Zrzuty ekranu

| Ekran główny | Biblioteka | Szczegóły gry |
|---|---|---|
| ![home](docs/screens/home-pl.png) | ![library](docs/screens/library.png) | ![game](docs/screens/game.png) |

| Emulatory | Ustawienia | Keybindy per gra |
|---|---|---|
| ![emulators](docs/screens/emulators.png) | ![settings](docs/screens/settings-pl.png) | ![keybinds](docs/screens/keybinds.png) |

Interfejs dostępny po angielsku, polsku, hiszpańsku, francusku, chińsku
i japońsku (znaki CJK wbudowane, bez fontów systemowych):
![zh](docs/screens/home-zh.png)

## Możliwości

- **Biblioteka gier** — automatyczne wykrywanie 20+ platform po typach plików
  i układzie folderów; przeniesiesz albo zmienisz nazwę gry — wpis idzie za
  nią, bez duplikatów. Wykrywanie DOS-a sięga cztery poziomy w głąb, więc
  wydania w stylu GOG (TES2 Daggerfall, Arena) to DOS, nie Windows. Wpisy po
  brakujących plikach usuniesz z poziomu detali gry.
- **Rdzenie libretro w pakiecie** — nestopia, snes9x, snes9x2010 (szybszy na
  A53), gambatte, mGBA, Genesis Plus GX i PCSX ReARMed są w środku `.deb`;
  RetroArch znajduje je sam.
- **HDMI** — wykrywanie hot-plug, przełączanie rozdzielczości, pełny ekran
  z ramką albo wygaszenie panelu podczas gry na TV.
- **Kontrolery** — do czterech padów USB/Bluetooth z hot-plugiem; mapowanie
  przycisków per pad (A/B/X/Y/L/R/Select/Start → dowolna akcja UI) zapisywane
  po nazwie urządzenia — przeżywa przełączenie portu.
- **Keybindy per gra** — wszystkie 24 akcje RetroPada (z gałkami) na dowolny
  klawisz, osobno dla każdej gry, z wyszukiwarką na żywo (`/`).
- **Porządek w zapisach** — każda gra ma własne `saves/`, `states/`
  i `config/`; config RetroArch zapisywany per gra, a ręczna edycja wygrywa
  z generowaną.
- **Edytowalność** — wbudowana przeglądarka plików i edytor tekstu: Enter na
  emulatorze otwiera jego lokalizację i edytuje config (F2 zapisuje),
  przeglądarka backupów w Ustawieniach, wszystko jako zwykłe pliki.
- **Sześć języków** — EN/PL/ES/FR/ZH/JA, przełączane w Ustawieniach.
- **Uczciwa diagnostyka** — `gamehub-zero --check` mówi dokładnie, czego
  brakuje (emulator, rdzeń, BIOS) i jak to doinstalować; `--bench` mierzy
  czasy skanu/renderów oraz CPU/RSS launchera na urządzeniu.
- **Gry natywne** — binarki i foldery Linux aarch64 też są grami.

## Obsługiwane platformy

| Platformy | Na czym działa | Instalujesz |
|---|---|---|
| NES, SNES, GB, GBC, GBA, SMS, GG, Mega Drive, PS1 | RetroArch + dołączone rdzenie | `retroarch` |
| N64, Amiga, C64, ZX Spectrum, Atari ST/2600 | Mupen64Plus, FS-UAE, VICE, Fuse, Hatari, Stella (albo rdzenie libretro) | `scripts/install_emulators.sh` |
| DOS (pliki, foldery, `.zip`) | DOSBox / DOSBox Staging / DOSBox-X | `dosbox` |
| Przygodówki | ScummVM (szukany w PATH, `/usr/games`, snap, flatpak, `~/.local/bin`) | `scummvm` |
| Linux aarch64 | sama gra | — |
| Windows `.exe` | widoczne w bibliotece, start z jasnym komunikatem (klasa sprzętu bez Wine/Box64) | — |

Szczegóły, uwagi per platforma i polityka BIOS-ów: [docs/emulators.md](docs/emulators.md).

## Struktura repozytorium

```
src/core/        silnik: skaner, biblioteka, config, backendy, wejście, i18n, aktualizacja
src/ui/          interfejs: ekrany, renderer, wbudowane fonty (z podzbiorem CJK), splash
src/main.c       punkt wejścia: --sim, --check, --bench, --update
tests/           asercje jednostkowe i integracyjne (make test)
scripts/         budowanie i wydania (pakiet .deb, budowa rdzeni, generator fontu CJK, symulator)
docs/            przewodnik emulatorów, architektura, audyt, lista platform, zrzuty
packaging/       wpis .desktop i ikona dla APPLaunch
vendor/          amalgamacja SQLite, font8x8 — statyczne zasoby repo, zero twardych zależności
DEBIAN/          plik control pakietu .deb
```

## Układ na urządzeniu

```
~/Games/
├── Nintendo/{NES,SNES,GameBoy,GameBoyColor,GameBoyAdvance,NintendoDS,N64}/
├── Sega/{MasterSystem,GameGear,MegaDrive}/
├── Sony/{PS1,PSP}/
├── Amiga/  DOS/<NazwaGry>/  ScummVM/  Linux/  Other/
├── BIOS/                    # tylko wykrywanie — launcher nigdy nie pobiera BIOS-ów
├── Saves/<platforma>/<gra>/ # plus foldery saves/, states/, config/ każdej gry
└── Config/                  # config.json, keymap.json, keybinds.json, backupy
```

## Budowanie ze źródeł

```sh
make            # build natywny (x86_64 — symulator i testy)
make test       # testy jednostkowe
./scripts/run_sim.sh          # symulator UI: klatki bez sprzętu
make zig        # statyczna binarka aarch64 przez zig (pip install ziglang)
CROSS=1 ./scripts/build_cores.sh   # budowa dołączanych rdzeni libretro ze źródeł
CORES_DIR=cores BIN=gamehub-zero-aarch64 ./scripts/make_deb.sh   # złożenie .deb
```

Build to czysty C99 bez bibliotek zewnętrznych — sqlite i fonty są w repo.
CI uruchamia testy; wydania budują i dołączają pakiety arm64 oraz amd64
z rdzeniami libretro dopasowanymi do architektury.

## Dokumentacja

- [docs/emulators.md](docs/emulators.md) — jaki emulator, jakie pliki, zasady BIOS, rozwiązywanie problemów
- [docs/architecture.md](docs/architecture.md) — moduły, kontrakt backendów, roadmapa
- [docs/platforms.md](docs/platforms.md) — lista zgodności platform
- [CHANGELOG.md](CHANGELOG.md) — co się zmieniło między wydaniami

## Licencja

[MIT](LICENSE) — używaj, modyfikuj i dystrybuuj swobodnie, także komercyjnie.
Dołączone zasoby zachowują własne licencje: SQLite (domena publiczna),
font8x8 Daniela Heppera (domena publiczna), podzbiór GNU Unifont (OFL 1.1 /
GPL2+ z wyjątkiem fontowym) oraz rdzenie libretro opisane w
[docs/emulators.md §12](docs/emulators.md) (GPL-2+, MPL-2.0 i licencje
niekomercyjne Snes9x / Genesis Plus GX — pakiet jest dystrybuowany
nieodpłatnie).
