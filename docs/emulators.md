# Emulatory — jak dodać i uruchomić gry z różnych platform

GameHub Zero **nie jest emulatorem** — to launcher: wykrywa grę, dobiera
odpowiedni backend (emulator), generuje konfigurację i uruchamia go jako
osobny proces. Dzięki temu jeden launcher obsługuje dowolną liczbę
emulatorów, a Ty możesz dodawać kolejne bez ruszania kodu.

**Najszybsza ścieżka na urządzeniu:**

```bash
scripts/install_emulators.sh     # domyślne backendy i rdzenie przez apt
gamehub-zero --check             # co jest, czego brakuje — od razu po instalacji
```

## Jak launcher wykrywa zainstalowane emulatory

Odpytanie nie jest działającym w tle demonem — odbywa się w czterech
momentach, zawsze **odświeżone** (bez cache'a między odpytaniami):

| Moment | Co się dzieje |
|---|---|
| **Start launchera** | szukanie `retroarch` / `dosbox` / `scummvm` w `PATH` + ścieżkach `/usr/bin`, `/usr/local/bin`, `/opt/retroarch/bin` (i warianty `dosbox-staging`); wynik na ekranie **Emulators** |
| **Ekran Emulators → Enter** | ponowne odświeżenie (status „Detection refreshed") |
| **Próba uruchomienia gry** | jeśli backend był oznaczony jako brakujący — **ponowne odpytanie przed komunikatem**: `apt install` w innym terminalu i kliknięcie gry wystarczy, bez restartu launchera |
| `gamehub-zero --check` | świeże odpytanie przy każdym uruchomieniu + status każdego rdzenia libretro (kod wyjścia 0/1) |

Osobno, **przy każdej próbie uruchomienia gry RetroArch**, sprawdzana jest
obecność pliku rdzenia (`<rdzeń>.so` w katalogu rdzeni) — brak pliku to
dialog „Missing core" ze ścieżką, zanim RetroArch w ogóle wystartuje.

Własne backendy z `backends/*.json` (§6) są odpytywane identycznie —
wystarczy pole `exe` w `PATH` albo ścieżka absolutna.

---

## 1. Tabela platform → emulator → pliki

| Platforma | Katalog w `~/Games/` | Rozszerzenia / układ | Backend | Pakiet (Debian/apt) | BIOS |
|---|---|---|---|---|---|
| NES | `Nintendo/NES/` | `.nes .fds .unf .unif` | RetroArch (Nestopia) | `retroarch` + rdzeń | nie |
| SNES | `Nintendo/SNES/` | `.sfc .smc .fig .swc` | RetroArch (Snes9x) | `retroarch` + rdzeń | nie |
| Game Boy | `Nintendo/GameBoy/` | `.gb` | RetroArch (Gambatte) | `retroarch` + rdzeń | nie |
| Game Boy Color | `Nintendo/GameBoyColor/` | `.gbc` | RetroArch (Gambatte) | `retroarch` + rdzeń | nie |
| Game Boy Advance | `Nintendo/GameBoyAdvance/` | `.gba` | RetroArch (mGBA) | `retroarch` + rdzeń | nie |
| Sega Master System | `Sega/MasterSystem/` | `.sms` | RetroArch (Genesis Plus GX) | `retroarch` + rdzeń | nie (opcjonalny) |
| Sega Game Gear | `Sega/GameGear/` | `.gg` | RetroArch (Genesis Plus GX) | `retroarch` + rdzeń | nie |
| Sega Mega Drive | `Sega/MegaDrive/` | `.md .gen .smd` | RetroArch (Genesis Plus GX) | `retroarch` + rdzeń | nie |
| Sony PS1 | `Sony/PS1/` | `.bin/.cue/.chd/.pbp/.iso/.img/.mdf/…` — tylko w tym katalogu; CUE z `FILE` nie dubluje BIN | RetroArch (PCSX ReARmed) | `retroarch` + rdzeń | **nie wymagany** (HLE); opcjonalnie `scph5501.bin` |
| Nintendo 64 | `Nintendo/N64/` | `.n64 .z64 .v64` | Mupen64Plus (albo rdzeń libretro `mupen64plus_next`) | `mupen64plus-ui-console` | nie |
| Amiga | `Amiga/` | `.adf .adz .dms` | FS-UAE (albo rdzeń libretro `puae`) | `fs-uae` | opcjonalnie Kickstart w `BIOS/` |
| DOS | `DOS/` | `.exe .com .bat` albo `.zip` (z .exe/.com/.bat w środku) — plik lub katalog gry; launcher szukany także **do 3 poziomów w głąb** (wydania GOG w stylu TES2 Daggerfall: `setup.exe` na górze + gra DOS głębiej = nadal DOS, nie Windows) | DOSBox / DOSBox-Staging / DOSBox-X | `dosbox` | nie |
| Przygodowe | `ScummVM/` | katalog z danymi gry + plik `<nazwa>.scummvm` | ScummVM — wykrywany w PATH, `/usr/games`, snap, flatpak i `~/.local/bin` | `scummvm` | nie |
| Gry natywne | `Linux/` | ELF aarch64, wykonywalny | — (binarka sama) | — | — |

Rozszerzenia spoza katalogów specjalistycznych trafiają do `Other/`
(np. `.nes` w `Other/` nadal zostanie rozpoznany — katalog jest ważny
tylko przy rozstrzyganiu konfliktów, np. `.gb` vs `.gbc`).

Sufiksy obrazów dysków nie są jednoznaczne: poza `Sony/PS1/` i
`Sony/PSP/` pliki `.iso`, `.img`, `.cue` i `.chd` nie są zgadywane jako
PS1; takie pliki pozostają w bibliotece jako `unknown` do ręcznego
przypisania. `.pbp` poza katalogiem PS1 jest klasyfikowane jako PSP. W
`Sony/PS1/` skaner rozpoznaje również `.mdf`, `.toc`, `.cbn`, `.m3u`,
`.ccd` i `.exe` obsługiwane przez PCSX ReARMed. WonderSwan obsługuje
`.ws`, `.wsc`, `.pc2` i `.pcv2`.

**Platformy celowo obsłużone jako „brak backendu" (z ostrym komunikatem
zamiast awarii):** NDS i PSP — patrz `docs/platforms.md` (ograniczenia
hardware'u: 512 MB / Cortex-A53 1 GHz; PSP „nie wdrażamy", NDS „poza
zakresem"). Gry tych platform są widoczne w bibliotece, a ich start
pokazuje jawny komunikat. Pozostałe platformy retro (PCE, NGP, WS,
A2600, A7800, Lynx) mają backendy: rdzenie libretro w configu (§2)
albo Stella dla A2600.

---

## 2. RetroArch + rdzenie libretro

RetroArch to jeden program, a „emulatory" to osobne pliki rdzeni
(`*_libretro.so`). GameHub Zero przy starcie gry generuje tymczasową
konfigurację (`~/Games/Config/retroarch/append.cfg`) z zapisami per gra
i odpala: `retroarch -L <rdzeń> --appendconfig <cfg> -f <gra>`.

### Instalacja RetroArch

```bash
sudo apt update
sudo apt install retroarch
```

### Skąd wziąć rdzenie (4 metody — wybierz jedną)

Launcher szuka `<rdzeń>.so` **we wszystkich katalogach naraz** przy
każdej próbie uruchomienia (i w `--check`); pierwszy trafiony plik
wygrywa, a RetroArch dostaje pełną ścieżkę przez `-L`:

1. `~/Games/Config/retroarch/cores/` — katalog użytkownika
2. `/usr/lib/aarch64-linux-gnu/libretro/` — pakiety apt `libretro-*`
3. `/usr/lib/libretro/`, `/usr/local/lib/libretro/`
4. `/usr/share/gamehub-zero/cores/` — główny pakiet **gamehub-zero**
   (od 0.2.0 rdzenie są w środku; wcześniej osobny gamehub-zero-cores)
5. zmienna środowiskowa `GAMEHUB_CORE_DIR` (nadpisuje wszystko)

**Metoda A — główny pakiet gamehub-zero (najłatwiejsza):** od wersji
0.2.0 `.deb` z release **zawiera 7 najpopularniejszych rdzeni**
(nestopia, snes9x, snes9x2010, gambatte, mgba, genesis_plus_gx,
pcsx_rearmed) w `/usr/share/gamehub-zero/cores/` — nie musisz nic
instalować osobno. Osobny pakiet `gamehub-zero-cores` z wydania v0.1.0
jest już niepotrzebny (CI nie buduje go ani nie dołącza do nowych wydań);
w razie potrzeby można go zbudować ręcznie: `./scripts/make_cores_deb.sh`.

**Metoda B — z internetu na urządzeniu (RetroArch Online Updater):**
uruchom `retroarch` w terminalu → *Online Updater → Update Installed
Cores* (pobiera do katalogu konfiguracji RetroArch) i skopiuj pliki do
`~/Games/Config/retroarch/cores/`, albo od razu wstaw je tam z innego
źródła.

**Metoda C — z pakietów apt (dynamicznie, bez zgadywania nazw):**

```bash
./scripts/install_emulators.sh   # krok3: szuka po kluczach
                                # nestopia/snes9x/gambatte/mgba/…
apt-cache search libretro       # albo ręcznie: co znajdziesz
```

**Metoda D — ręcznie:** skopiuj gotowe pliki `*_libretro.so`
(skompilowane dla aarch64) do `~/Games/Config/retroarch/cores/`.

### Domyślne mapowanie platforma → rdzeń

Konfiguracja: `~/Games/Config/config.json`, klucz `backends.cores`:

| Platforma | Rdzeń (domyślnie) |
|---|---|
| nes | `nestopia_libretro` |
| snes | `snes9x_libretro` |
| gb, gbc | `gambatte_libretro` |
| gba | `mgba_libretro` |
| sms, gg, md | `genesis_plus_gx_libretro` |
| ps1 | `pcsx_rearmed_libretro` |
| n64 | `mupen64plus_next_libretro` |
| amiga | `puae_libretro` |
| pce | `mednafen_pce_fast_libretro` |
| a2600 | `stella_libretro` |
| a7800 | `prosystem_libretro` |
| lynx | `handy_libretro` |
| ws | `mednafen_wswan_libretro` |
| ngp | `race_libretro` |

Chcesz inny rdzeń (np. Mesen zamiast Nestopii)? Zmień wartość w configu:

```json
{ "backends": { "cores": { "nes": "mesen_libretro" } } }
```

Plik rdzenia musi się nazywać `<wartość>.so` (np. `mesen_libretro.so`).
Po zmianie uruchom `gamehub-zero --check` — od razu widać, czy rdzeń
znaleziono.

---

## 3. DOSBox (gry DOS: Mortal Kombat, Elder Scrolls: Arena…)

```bash
sudo apt install dosbox        # albo dosbox-staging — oba rozpoznawane
```

Układ gry — **dwa warianty:**

```
~/Games/DOS/MortalKombat/
├── MK.exe            ← plik gry (albo .com / .bat)
└── (dane gry)

~/Games/DOS/Arena.zip         ← zip zawierający .exe/.com/.bat
                                 (launcher sam zagląda do środka i
                                  rozpoznaje, że to gra DOS)
```

Launcher generuje konfigurację DOSBoxa (`[autoexec]` wskazuje katalog gry)
i odpala grę. **Launcher w podkatalogu działa** (typowy układ
`Gra/GRA.EXE` — także wewnątrz rozpakowanego zipa): sam znajduje
`exe/com/bat` poziom niżej i uruchamia `PODKATALOG\GRA.EXE`. Katalog
zapisów gry jest montowany w DOSBoxie jako **D:** — zapisy trafiają do
aktywnego katalogu danych gry (per-game `<gra>/saves`, a dla gier sprzed
migracji: `~/Games/Saves/dos/<nazwa gry>/`).
Gry z wieloma dyskami/katalogami: trzymaj wszystko w jednym katalogu gry.

---

## 4. ScummVM (Monkey Island, Day of the Tentacle…)

```bash
sudo apt install scummvm
```

Układ gry:

```
~/Games/ScummVM/MonkeyIsland/     ← katalog z danami gry (tak, jak je
├── monkey.vol                      rozpakowałaś/rozpakowałeś)
├── monkey.exe
└── MonkeyIsland.scummvm           ← plik tekstowy z ID gry, np. "monkey"
```

**Ważne — rejestracja gry w ScummVM:** launcher startuje
`scummvm -f -c <config> <id-z-pliku-.scummvm>`, więc ScummVM musi znać
to ID. Pierwszy raz zarejestruj grę ręcznie:

```bash
scummvm                 # interfejs → Add Game → wskaż katalog gry
# ScummVM zapisze ID; wpisz je do pliku <nazwa>.scummvm
```

Potem gra pojawi się w GameHub Zero i wystarczy kliknąć.

---

## 5. Gry natywne (Linux, ELF aarch64)

Plik wykonywalny dla ARM64 w `~/Games/Linux/` (lub gdziekolwiek —
rozszerzenie `.elf`/brak rozszerzenia + bit wykonywalny). Launcher
sprawdza architekturę (musi być aarch64 — binarki x86 nie zadziałają na
Cardputer Zero). Zapisy: `~/Games/Saves/linux/<nazwa>/`.

---

## 6. Dodanie własnego emulatora (bez programowania)

To jest odpowiedź na „emulatory różnego rodzaju": **każdy emulator,
który da się uruchomić z linii poleceń**, można podpiąć przez plik JSON.

Utwórz `~/Games/Config/backends/<nazwa>.json`:

```json
{
  "id": "mednafen",
  "name": "Mednafen (przykładowy własny backend)",
  "platforms": ["pce", "ngp"],
  "exe": "mednafen",
  "argv": ["-noquick", "{rom}"],
  "notes": "importowane ręcznie przez użytkownika"
}
```

| Pole | Znaczenie |
|---|---|
| `id` | unikalny identyfikator; może nadpisywać wbudowany (np. `"dosbox"`) |
| `platforms` | list platform, które ten backend obsługuje |
| `exe` | nazwa binarki w PATH albo ścieżka absolutna |
| `argv` | wzorzec argumentów; placeholdery: `{rom}` (ścieżka gry), `{rom_dir}` (katalog gry), `{core}` (rdzeń z configa), `{name}` (nazwa gry), `{platform}` |
| `notes` | tekst pokazywany w UI |

Po pliku JSON wystarczy `gamehub-zero --check` — backend pojawi się
w diagnostyce. Jeśli `platforms` zawiera platformę obsługiwaną też przez
inny backend, pierwszy wolny backend z configa
(`backends.default.<platforma>`) wygrywa — ustaw wybór ręcznie:

```json
{ "backends": { "default": { "pce": "mednafen" } } }
```

**Przykład: inny emulator zamiast wbudowanego** — wystarczy JSON o `id`
równym wbudowanemu (`"retroarch"`) z własnym `exe`/`argv` (nadpisanie
wbudowanego).

---

## 7. BIOS — zasady (stanowczo)

- GameHub Zero **nigdy nie pobiera BIOS-ów automatycznie** (są chronione
  prawem autorskim).
- Dla NES/SNES/GB/GBC/GBA/Sega/DOS/ScummVM **BIOS nie jest potrzebny**.
- PS1 (PCSX ReARMed) działa bez BIOS (emulacja HLE); opcjonalny
  `scph5501.bin` poprawia zgodność — wrzuć ręcznie do
  `~/Games/BIOS/`, launcher go zweryfikuje sumą kontrolną, jeśli
  ustawisz oczekiwany hash w `bios.json`.
- Własne ścieżki BIOS: pole `paths.bios_extra` w configu (tablica katalogów).

---

## 8. Weryfikacja i rozwiązywanie problemów

```bash
gamehub-zero --check       # 0 = wszystko gotowe, 1 = są braki
```

Przykładowy wyjście:

```
=== GameHub Zero — emulator diagnostics ===
[retroarch] OK    /usr/bin/retroarch 1.19.1
          covers: nes,snes,gb,gbc,gba,sms,gg,md,ps1
          nes      core OK (nestopia_libretro.so)
          snes     MISSING core /home/u/Games/Config/retroarch/cores/snes9x_libretro.so
[dosbox  ] MISSING → install: sudo apt install dosbox
          covers: dos
...
Ready: 8/12 platforms, missing: 4
```

| Objaw | Przyczyna / naprawa |
|---|---|
| „Brak emulatora: apt install X" | `sudo apt install X` — komunikat mówi dokładnie co |
| „BRAK rdzenia …so" | patrz §2 — skopiuj plik rdzenia do `~/Games/Config/retroarch/cores/` |
| Gra nie startuje, ekran wraca do listy | log gry: `~/.local/share/gamehub-zero/logs/launch-*.log` — widać linię poleceń i błąd emulatora |
| Gra się nie pojawia na liście | złe rozszerzenie/katalog — patrz tabela §1; nowy plik wykrywany automatycznie (inotify), ręcznie: „Skanuj teraz" w Ustawieniach |
| „architektura inna niż ARM64" | gra typu `linux` skompilowana pod x86 — przekompiluj dla aarch64 |
| ScummVM: „unknown gameid" | zarejestruj grę w ScummVM ręcznie (§4) |
| DOSBox: „not found" w `--check` | `sudo apt install dosbox` (obsługiwany też `dosbox-staging`) |
| Zapisy nie te, co trzeba | katalogi: `~/Games/Saves/<platforma>/<gra>/`, stany: `~/Games/States/<platforma>/<gra>/` |

Wszystkie zdarzenia launchera (skany, starty gier, błędy) trafiają do
`~/.local/share/gamehub-zero/logs/gamehub-zero.log`.

## Skąd brać pakiety (analiza repozytoriów M5 / CardputerZero)

| Źródło | Co jest | Przydatność dla nas |
|---|---|---|
| `m5stack/CardputerZeroRepository` | oficjalny apt M5 (`deb https://m5stack.github.io/CardputerZeroRepository stable main`), na razie szkielet (1 pakiet przykładowy) | **przyszła dystrybucja**: zgłoszenie `.deb` przez PR `incoming/` lub `czdev upload` z AppBuilder (ETAP8) |
| `CardputerZero/packages` | rejestr AppStore (deby na GitHub Release); m.in. `fuse-emulator-cardputer`, `0freedoom` | ciekawe gry/apki, ale **brak retroarch/dosbox/scummvm** — nasze backendy stąd nie przyjdą |
| `m5stack/M5Cardputer-UserDemo` (★372) + `M5Cardputer` (★422) | oficjalne biblioteki/dokumentacja sprzętowa Cardputera | referencja API (keyboard matrix, LCD, SD) — nie koliduje z naszą ściewną evdev |
| Debian13 (trixie) przez zwykłe `apt` | `retroarch`, `dosbox`, `scummvm` | **główna droga instalacji** — dopóki powyższe repo M5 nie urośnie |

Wniosek: oficjalne kanały M5 istnieją, ale dziś nie dostarczają
emulatorów — trzymamy `scripts/install_emulators.sh` + `apt` z Debiany
i zgłoszenie naszego `.deb` do repo M5 przygotowujemy w ETAP 8.


---

## 9. Lokalizacja i config emulatora z poziomu launchera (12/2026)

Zakładka **Emulatory** → Enter na emulatorze otwiera ekran ze szczegółami
i menu akcji:

- **Open location (file browser)** — przeglądarka plików startuje w
  katalogu znalezionej binarki emulatora (albo `~/Games/Config/<id>`,
  gdy emulatora nie ma) — można przeklikać pliki emulatora i jego configi;
- **Edit config (text editor)** — wbudowany prosty edytor tekstu (F2=zapisz,
  Esc=wyjdź, Enter=nowa linia) otwiera właściwy plik: RetroArch →
  `append.cfg`, ScummVM → `~/.config/scummvm/scummvm.ini` (jeśli istnieje),
  pozostałe → `~/Games/Config/<id>/<id>.conf` (tworzony z nagłówkiem);
- **Refresh detection** — ponowne wykrywanie (też klawisz F5).

Własna ścieżka binarki (gdy detekcja zawiedzie, np. instalacja lokalna):
w `config.json` ustaw `"backends": { "exe": { "scummvm": "/moja/sciezka/scummvm" } }`.
`--check` przy brakującym emulatorze wypisuje, gdzie szukano
(PATH, `/usr/games`, `/snap/bin`, flatpak, `~/.local/bin`).

**Pliki per gra** (życzenie: przejrzyście i edytowalnie): każda gra ma
własny folder — `<gra>/saves/`, `<gra>/states/`, `<gra>/config/`.
Dla RetroArch launcher zapisuje config uruchomienia do
`<gra>/config/retroarch.cfg` i **używa go, gdy istnieje** — możesz go
edytować jak zwykły tekst i twoje ustawienia wygrywają z generowanymi.

## 10. Keybinds: 24 akcje + wyszukiwarka

Ekran *Keybinds (per game)* mapuje **24 akcje** RetroPada — 12 podstawowych
(A/B/X/Y/L/R/Start/Select/kierunki) + L2/R2/L3/R3 + 8 kierunków gałek
analogowych (L-up … R-right) — każdą na dowolny klawisz. `/` otwiera
wyszukiwarkę: wpisz fragment nazwy akcji albo klawisza (np. `l`, `f1`,
`left`) — lista filtruje się na żywo.

## 11. Pomiar wydajności: `--bench`

`gamehub-zero --bench` mierzy na docelowym urządzeniu: czas init, skanu
`~/Games` (×3), 100 renderów UI, CPU/RSS launchera (okno 1 s) oraz CPU/RAM
systemu. OS nie wystawia czujników zasilania — realny pobór prądu zmierzysz
miernikiem USB; sam launcher rysuje tylko na zdarzeniach (tick 1 Hz),
a podczas gry UI nie jest renderowane, więc koszt CPU launchera w spoczynku
jest pomijalny (zmierzone w symulatorze: ~0%, RSS ~3 MB).


## 12. Rdzenie dołączone do pakietu aplikacji (12/2026)

Główny pakiet `gamehub-zero_<ver>_arm64.deb` zawiera **7 najpopularniejszych
rdzeni libretro** w `/usr/share/gamehub-zero/cores/` — launcher przeszukuje
ten katalog automatycznie (`gz_core_find`), więc po `apt install ./gamehub-zero_*.deb`
i doinstalowaniu samego RetroArch (`sudo apt install retroarch`) działają od razu:

| Rdzeń | Platformy | Licencja |
|---|---|---|
| `nestopia_libretro.so` | NES | GPL-2+ |
| `snes9x_libretro.so` | SNES | Snes9x License (niekomercyjne) |
| `snes9x2010_libretro.so` | SNES (szybszy wariant na A53) | Snes9x License (niekomercyjne) |
| `gambatte_libretro.so` | GB, GBC | GPL-2+ |
| `mgba_libretro.so` | GBA | MPL-2.0 |
| `genesis_plus_gx_libretro.so` | SMS, GG, MD | licencja niekomercyjna |
| `pcsx_rearmed_libretro.so` | PS1 (NEON/aarch64, bez BIOS — HLE) | GPL-2+ |

Kolejność wyszukiwania rdzenia: `GAMEHUB_CORE_DIR` (env) →
`~/Games/Config/retroarch/cores/` (twoje — **ma pierwszeństwo**) →
`/usr/lib/*/libretro` (pakiety Debiany) → `/usr/share/gamehub-zero/cores`
(nasze, z .deb). Weryfikacja: `gamehub-zero --check` — przy dostępnym
RetroArch wypisuje `core OK (<nazwa>.so)` per platforma.

**Skąd się biorą w pakiecie:** `scripts/build_cores.sh` buduje je ze źródeł
github.com/libretro (i mgba-emu/mgba 0.9.3 — nowsze mGBA nie ma już
Makefile.libretro): natywnie na urządzeniu (`apt install build-essential cmake`)
albo krzyżowo `CROSS=1` przez zig (`pip install ziglang`, cel
`aarch64-linux-gnu.2.31`, `-mcpu=cortex_a53` — bez rozszerzeń
krypto, inaczej SIGILL na RP3A0). Rdzenie linkowane z `-Wl,-s`
i zależne wyłącznie od libc/libm/libpthread/libdl. Potem
`CORES_DIR=cores ./scripts/make_deb.sh` wkleja je do głównego .deb.
Zasoby nie są commitowane do repo (`cores/` w .gitignore) — buduje je
wydanie/CI (albo ty, jednym poleceniem). Źródła rdzeni i ich pełne
licencje: repozytoria w tabeli wyżej (wymóg GPL/MPL spełniony linkiem).
