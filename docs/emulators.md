# Emulatory — jak dodać i uruchomić gry z różnych platform

GameHub Zero **nie jest emulatorem** — to launcher: wykrywa grę, dobiera
odpowiedni backend (emulator), generuje konfigurację i uruchamia go jako
osobny proces. Dzięki temu jeden launcher obsługuje dowolną liczbę
emulatorów, a Ty możesz dodawać kolejne bez ruszania kodu.

**Najszybsza ścieżka na urządzeniu:**

```bash
scripts/install_emulators.sh     # instalacja przez apt (RetroArch, DOSBox, ScummVM)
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
| Sony PS1 | `Sony/PS1/` | `.bin/.cue/.chd/.pbp…` | RetroArch (PCSX ReARmed) | `retroarch` + rdzeń | **nie wymagany** (HLE); opcjonalnie `scph5501.bin` |
| DOS | `DOS/` | `.exe .com .bat` albo `.zip` (z .exe/.com/.bat w środku) — plik lub katalog gry | DOSBox / DOSBox-Staging | `dosbox` | nie |
| Przygodowe | `ScummVM/` | katalog z danymi gry + plik `<nazwa>.scummvm` | ScummVM | `scummvm` | nie |
| Gry natywne | `Linux/` | ELF aarch64, wykonywalny | — (binarka sama) | — | — |

Rozszerzenia spoza katalogów specjalistycznych trafiają do `Other/`
(np. `.nes` w `Other/` nadal zostanie rozpoznany — katalog jest ważny
tylko przy rozstrzyganiu konfliktów, np. `.gb` vs `.gbc`).

**Platformy celowo obsłużone jako „brak backendu" (z ostrym komunikatem
zamiast awarii):** NDS, PSP, PCE, NGP, WS, A26, A7800, Lynx — patrz
`docs/platforms.md` (ograniczenia hardware'u: 512 MB / Cortex-A53 1 GHz).

---

## 2. RetroArch + rdzenie libretro (9 platform naraz)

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
4. `/usr/share/gamehub-zero/cores/` — pakiet **gamehub-zero-cores**
5. zmienna środowiskowa `GAMEHUB_CORE_DIR` (nadpisuje wszystko)

**Metoda A — pakiet gamehub-zero-cores (najłatwiejsza):** CI pobiera
6 najpopularniejszych rdzeni z oficjalnego buildbot.libretro.com
(nestopia, snes9x, gambatte, mgba, genesis_plus_gx, pcsx_rearmed) i
dokleja `gamehub-zero-cores_0.1.0_arm64.deb` do release:

```bash
sudo apt install ./gamehub-zero-cores_0.1.0_arm64.deb
```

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
i odpala grę; zapisy trafiają do `~/Games/Saves/dos/<nazwa gry>/`.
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
