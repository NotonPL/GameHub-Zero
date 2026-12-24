# GameHub Zero — Architektura

Status: wraz z ETAP 2 (działający MVP launchera).
Język implementacji: **C99** (patrz `docs/audit.md`, sekcja 4 — uzasadnienie),
docelowa platforma: Linux aarch64 (Gh0st OS / APPLaunch), budowanie też na x86_64
na potrzeby testów i symulatora.

## 1. Zasady nadrzędne

1. **Frontend, nie monolityczny emulator.** GameHub Zero wykrywa gry i uruchamia
   zewnętrzne emulatory (RetroArch, DOSBox, ScummVM…) jako **osobne procesy**.
   Dodanie platformy = dodanie deskryptora backendu, bez przebudowy launchera.
2. **Jeden proces launchera, jedna pętla `poll()`** (styl Gh0st: brak wątków,
   brak demonów). Wszystko: render, wejście, hot-plug, monitoring dziecka.
3. **Zero twardych zależności zewnętrznych** w jądrze launchera: fbdev, evdev,
   netlink uevent, SQLite (amalgamation wbudowany w repo), font 8×8 (wbudowany).
   SDL2/X11 — tylko jako opcjonalny backend wykrywany w runtime (przyszłość/TV).
4. **Nigdy nie modyfikować plików gier, zapisów ani BIOS bez zgody użytkownika.**
5. **Brak sieci wymagany.** Metadane/okładki — opcjonalne, wyłącznie na żądanie.

## 2. Diagram komponentów

```
                        ┌────────────────────────────────────────────┐
                        │              gamehub-zero (proces)         │
                        │                                            │
   stdin/evdev ───────▶ │  Input Manager ──┐                         │
   (klawiatura, pady)   │                  ▼                         │
                        │             UI Engine ──── Render (RGB565) │
   /sys/class/drm ────▶ │  Display Manager      │          │         │
   netlink uevent       │      │                ▼          ▼         │
                        │      │           Ekrany: Home/Library/…    │
                        │      ▼                          │         │
                        │  Framebuffer /dev/fb_lcd ◀──────┘         │
                        │  (oraz status na panelu podczas gry)       │
                        │                                            │
   ~/Games/** ─────────▶ │  Game Scanner ──▶ Library (SQLite)        │
                        │        │                │                  │
                        │        ▼                ▼                  │
                        │  Backend Registry ◀── Config (JSON)        │
                        │        │                                   │
                        │        ▼  fork/exec + waitpid (poll)       │
                        │  ┌─────────────┐ ┌──────────┐ ┌─────────┐  │
                        └──│ RetroArch   │ │ DOSBox   │ │ ScummVM │ …┘
                           │ (NES,SNES…) │ │ (DOS)    │ │ (ADVENT)│
                           └─────────────┘ └──────────┘ └─────────┘
                             procesy zewnętrzne, zamykane po wyjściu z gry
```

## 3. Struktura katalogów

### 3.1 Repozytorium

```
GameHub-Zero/
├── Makefile                  # build, test, sim, deb
├── README.md
├── docs/
│   ├── audit.md              # ETAP 1
│   ├── architecture.md       # ten plik
│   └── platforms.md          # macierz zgodności (aktualizowana po testach)
├── vendor/
│   ├── sqlite-amalgamation-master/   # sqlite3.c/h (domena publiczna)
│   └── font8x8-master/               # font8x8_basic.h (Public Domain)
├── src/
│   ├── main.c                # inicjalizacja, pętla zdarzeń, tryb --sim
│   ├── core/
│   │   ├── gz_util.[ch]      # strbuf, listy, read/write plików, mkdirs, ends_with…
│   │   ├── gz_log.[ch]       # logowanie do ~/.local/share/gamehub-zero/logs/
│   │   ├── gz_json.[ch]      # minimalny parser/serializer JSON
│   │   ├── gz_paths.[ch]     # wykrywanie $HOME, tworzenie drzewa ~/Games
│   │   ├── gz_config.[ch]    # config.json + keymapi
│   │   ├── gz_scanner.[ch]   # skanowanie ~/Games, klasyfikacja platform
│   │   ├── gz_library.[ch]   # SQLite: gry, ulubione, ostatnio grane, przypisania
│   │   ├── gz_backend.[ch]   # rejestr backendów + deskryptory wbudowane + JSON override
│   │   ├── gz_runner.[ch]    # fork/exec, env, waitpid w pętli, sygnały
│   │   ├── gz_display.[ch]   # DRM detect, uevent, przełączanie, mockowalny sysfs
│   │   ├── gz_input.[ch]     # evdev + mapowanie klawiszy + wejście symulowane
│   │   ├── gz_saves.[ch]     # ~/Games/Saves, States, kopie zapasowe
│   │   ├── gz_perf.[ch]      # /proc/meminfo, /proc/stat — RAM/CPU do UI
│   │   └── gz_bios.[ch]      # wykrywanie/walidacja BIOS (sumy jeśli znane)
│   ├── ui/
│   │   ├── gz_font.[ch]      # font8x8 + skalowanie 1×/2×
│   │   ├── gz_render.[ch]    # bufor RGB565, rect/char/text, dump BMP (sim/test)
│   │   └── gz_ui.c           # pasek statusu, listy, menu, stos ekranów
│   └── backends/
│       └── descriptors.c     # wbudowane deskryptory RetroArch/DOSBox/ScummVM/Linux
├── tests/                    # `make test` — testy jednostkowe (assert framework)
│   ├── test_json.c  test_scanner.c  test_library.c  test_backend.c
│   ├── test_display.c  test_input.c  test_render.c …
│   └── fixtures/
├── scripts/
│   ├── sim2png.py            # BMP z trybu --sim → PNG (Python, stdlib)
│   ├── make_deb.sh           # pakiet .deb dla APPLaunch/Gh0st
│   └── run_sim.sh
└── .github/workflows/ci.yml  # testy x86_64 + cross-build aarch64
```

### 3.2 Na urządzeniu (drzewo gier — zgodne z prompt)

```
~/Games/
├── Nintendo/{NES,SNES,GameBoy,GameBoyColor,GameBoyAdvance,NintendoDS}/
├── Sega/{MasterSystem,GameGear,MegaDrive}/
├── Sony/{PS1,PSP}/
├── DOS/<NazwaGry>/            # EXE/COM/BAT/ZIP w podkatalogu gry
├── ScummVM/
├── Linux/
├── Other/
├── BIOS/                      # tylko wykrywanie, nigdy pobieranie
├── Saves/<platforma>/<gra>/
├── States/<platforma>/<gra>/
├── Screenshots/
└── Config/
    ├── config.json
    ├── keymap.json            # domyślne + nadpisania
    ├── backends/*.json        # deskryptory użytkownika (override)
    └── profiles/*.json        # profile kontrolerów per platforma/gra
```

Katalogi tworzone automatycznie przy pierwszym uruchomieniu (`gz_paths_init`).
Nazwa użytkownika/`$HOME` wykrywane, nigdy nie zakładane.

## 4. Kontrakt backendu (serce rozszerzalności)

```c
typedef struct gz_backend {
    const char *id;             /* "retroarch", "dosbox", "scummvm", "linux" */
    const char *name;           /* "RetroArch" */
    const char **platforms;     /* {"nes","snes","gb",…} NULL-terminated */
    const char **exts;          /* {".nes",".fds",…} */
    const char *exe;            /* główna binarka ("retroarch") */
    const char *exe_alt[4];     /* warianty: "retroarch", "/usr/bin/retroarch"… */
    /* budowanie argv z miejsca: */
    int (*build_argv)(const gz_backend *b, const gz_game *g,
                      const gz_config *cfg, gz_strlist *argv);
    /* opcjonalne sprawdzenia: */
    const char **required_bios; /* {"scph5501.bin",…} NULL-terminated */
    const char *notes;          /* informacja dla UI */
    int  available;             /* wynik detekcji (uzupełnia gz_backend_probe) */
    char resolved_path[PATH_MAX];
} gz_backend;
```

**Lifecycle uruchomienia gry:**

1. `gz_library_get(game)` → `gz_backend_pick(game, cfg)` (ręczny wybór > domyślny z platformy).
2. `gz_backend_probe()` — `PATH` + warianty ścieżek; brak → ekran „Brak emulatora"
   z instrukcją instalacji (żadnego crasha).
3. BIOS check (`gz_bios_check`) — brak → komunikat, nie start.
4. `build_argv()` → `gz_runner_spawn()` (fork/execvp, własna grupa procesów,
   stdout/stderr do logu launchera, env: `LD_LIBRARY_PATH` nie ruszamy,
   `XDG`/`HOME` dziedziczone; dla RetroArch: `--appendconfig` z pliku
   wygenerowanego w `~/Games/Config/` — saves/states/filtry).
5. Pętla launchera **nie stoi**: renderuje panel sterowania (nazwa gry, FPS launchera,
   skróty: F5 szybki zapis / F9 szybki odczyt / Esc wyjście), monitoruje
   hot-plug HDMI i czyta klawisze (np. wymuszone zamknięcie).
6. Dziecko kończy → `waitpid` → zapis statystyk (`play_count`, `last_played`),
   powrót do UI. Wymuszenie wyjścia = `SIGTERM`, po 3 s `SIGKILL`.

**Miejsce na zapisy stanu:** deskryptor może podać `state_dir_arg`
(np. RetroArch `--state_dir`), launcher pilnuje, by ścieżki prowadziły do
`~/Games/States/<platform>/<gra>/` — zgodnie z promptem.

### 4.1 Wbudowane deskryptory (ETAP 2/3)

| id | exe | uruchamianie | Uwagi |
|---|---|---|---|
| `retroarch` | `retroarch` | `retroarch -L <core> --appendconfig <cfg> <rom>` | rdzeń dobierany z mapy platforma→core (konfigurowalne w config.json) |
| `dosbox` | `dosbox` / `dosbox-staging` | `dosbox -conf <cfg> -c "mount c <dir>" -c "c:" -c "<exe>"` | detekcja .exe/.com/.bat, ZIP: parser central directory (własny) |
| `scummvm` | `scummvm` | `scummvm -f <target>` lub plik `.scummvm` | wymaga zainstalowanej bazy gier |
| `linux` | ścieżka z pliku gry | exec binarki (ELF aarch64) | gry natywne ARM64 |

Użytkownik może dodać własny backend: `~/Games/Config/backends/*.json`
(ta sama semantyka; parser JSON launchera).

## 5. Display Manager

**Wejście:** sysfs DRM (mockowalny przez env `GZ_SYSFS_ROOT`, domyślnie `/sys`),
netlink `NETLINK_KOBJECT_UEVENT` (bez libudev).

**Wykrywanie:** dla każdego `card*-*/status` w `/sys/class/drm/` (pomijamy `card0-unknown`,
`writeback`, `DSI*`): `connected` → HDMI/external dostępny. `edid` czytany opcjonalnie
(nazwa trybu — bez parse'owania EDID w MVP: rozdzielczość pobierana przy starcie gry
przez KMS/X11 po stronie emulatora).

**Stany:**

```
PANEL_ONLY ──(hdmi connected)──▶ HDMI_AVAILABLE ──(użytkownik: Tryb HDMI / start gry)──▶ GAME_ON_HDMI
     ▲                                │                                              │
     └────(hdmi disconnected, safe)───┴◀────(hot-plug out podczas gry)───────────────┘
```

**Polityka hot-plug (konfigurowalna `display.hdmi_loss_policy`):**
- `keep` — gra dalej na HDMI (jeśli wyjście żyje), na panel wraca tylko UI statusu;
- `relaunch` — po wykryciu odłączenia: bezpieczne zamknięcie emulatora
  (SIGTERM, czekamy na flush zapisu), restart gry na panelu z zachowaniem zapisów;
- `ask` (domyślnie) — panel pokazuje dialog: [Kontynuuj na HDMI] [Wznów na panelu].

Sam launcher **nie restartuje się** przy żadnym zdarzeniu HDMI.

**Ograniczenie jawne (ETAP 4, do testu na sprzęcie):** niezależne obrazy
(dwugłowy „dual-display") nie są zakładane — Gh0st na TV daje okno X11 aplikacji
z `X-Gh0st-Screen=any`. Launcher rysuje UI na panelu; gry na TV obsługuje sam
emulator (X11/SDL/KMS — jego backend). Szczegóły i alternatywy: `docs/audit.md` §5.

## 6. Input Manager

- **Źródła:** evdev (`LV_LINUX_KEYBOARD_DEVICE` lub `/dev/input/event*`, skanowanie),
  symulowane (`--sim`, stdin: `key down` / `key enter` …).
- **Zdarzenie wewnętrzne:** `GZ_KEY_UP/DOWN/LEFT/RIGHT/ENTER/BACK/MENU/F1..F12/…`
  + znak ASCII (dla przyszłego tekstu).
- **Mapowanie:** `~/Games/Config/keymap.json` — `{"key_down": "KEY_DOWN", …}`;
  per-platforma/per-gra profile w `Config/profiles/` (ETAP 5).
- **Skróty domyślne:** ↑↓ nawigacja, Enter uruchom, Esc powrót/wyjście z gry,
  F1 pomoc, F2 ulubione, F5 szybki zapis, F9 szybki odczyt, F10 ustawienia (System Info na końcu listy Ustawień).
- **Pady USB/BT:** etap 5 — odczyt `EV_KEY` gamepadów przez ten sam evdev
  (mapowanie w profilach), bez SDL w jądrze launchera.
- Grabb klawiatury: **nie** (shell Gh0st trzyma klawiaturę dla aplikacji —
  czytamy tylko dostarczony nam węzeł).

## 7. Biblioteka gier (SQLite, wbudowany amalgamation)

```sql
CREATE TABLE games (
  id INTEGER PRIMARY KEY,
  path TEXT UNIQUE NOT NULL,      -- bezwzględna ścieżka do pliku/katalogu gry
  name TEXT NOT NULL,             -- nazwa (z pliku / ręcznie zmieniona)
  platform TEXT NOT NULL,         -- "nes"|"snes"|"dos"|…|"unknown"
  backend TEXT,                   -- ręczny wybór backendu (NULL = domyślny)
  favorite INTEGER DEFAULT 0,
  play_count INTEGER DEFAULT 0,
  last_played INTEGER DEFAULT 0,  -- unix time
  compat TEXT DEFAULT 'unknown',  -- 'ok'|'slow'|'broken'|'unknown'
  notes TEXT DEFAULT ''
);
CREATE TABLE meta ( key TEXT PRIMARY KEY, value TEXT ); -- schema_version, scan_ts…
```

- Skan **dodaje/aktualizuje** wpisy; **nie usuwa gier** automatycznie
  (usunięcie pliku → wpis `missing=1` przy skanie; wpis zostaje jako „grób”
  dla ulubionych/notatek). Wyjątek: **scalanie duplikatu po przeniesieniu** —
  gdy ta sama nazwa+platforma istnieje na nowej ścieżce, stary wpis
  [missing] **podąża za plikiem** (ulubione zachowane), a zbędne kopie
  [missing] tej samej gry są usuwane — All Games nie pokazuje gry
  dwukrotnie z napisem [missing].
- Oryginalne pliki gier: **tylko odczyt** (skan otwiera je do odczytu nagłówków).
- Eksport/import biblioteki: JSON (`meta`+`games`) — przyszłość (profile użytkowników).

## 8. Konfiguracja (`~/Games/Config/config.json`)

```json
{
  "schema": 1,
  "scan_on_start": true,
  "display": { "mode": "auto", "hdmi_loss_policy": "ask", "aspect": "correct", "scale": "integer" },
  "performance": { "fps_limit": 0, "vsync": false, "audio_buffer": 1024, "show_stats": true },
  "backends": { "default": { "nes": "retroarch", "dos": "dosbox" },
                "cores":  { "nes": "nestopia_libretro", "snes": "snes9x_libretro" } },
  "paths": { "bios_extra": [] },
  "ui": { "theme": "dark", "list_mode": "list" }
}
```

Domyślne wartości istnieją w kodzie — brak pliku = działający launcher.

## 9. Zapisy

- `~/Games/Saves/<platform>/<gra>/` — SRAM/`*.srm`, dane DOSBox (np. `SAVEGAMES`),
- `~/Games/States/<platform>/<gra>/` — save states (argumenty backendu),
- przy pierwszym uruchomieniu gry katalogi tworzone, przy **nadpisaniu** przez
  emulator — launcher nie ingeruje; `gz_saves_backup()` kopiuje `*.srm`→`*.srm.bak.<ts>`
  na żądanie użytkownika (UI: „Zrób kopię zapasową zapisów").
- Usuwanie zapisów wyłącznie przez UI z potwierdzeniem.

## 10. Wydajność (Performance Manager)

- Odczyt `/proc/meminfo` (MemAvailable) + `/proc/stat` (CPU%) — co 1 s w UI
  (koszt: jedno read, bez demonów).
- Domyślnie: `fps_limit=0` (bez limitu), `vsync=false` na panelu (fbdev i tak
  blokuje na vsync panela), bufor audio 1024 — **stabilność przed maksymalnym
  obciążeniem**.
- UI nie animuje, gdy nic się nie dzieje (brak repaint bez zmian — key repeat/
  zdarzenia napędzają klatki; w symulacji — zgodnie ze skryptem).

## 11. UI Engine

Dwa layouty (osobne, nie skalowanie jednego):

**A. Panel 320×170 (główny):**
- pasek tytułu 12 px + lista 8×(ok. 14 px) + pasek akcji 12 px (klawisze pod ekranem),
- maksymalnie 1 listwa informacji na ekranie, krótkie nazwy (przycinanie z „…"),
- font 8×8 (skalowanie 1×), motyw ciemny, monochromatyczny + 1 kolor akcentu,
- brak myszy — wyłącznie klawiatura.

**B. Duży ekran (HDMI/symulator):** ta sama logika UI, siatka/lista z większą
liczbą wierszy, renderowane przez ten sam silnik (skalowanie 2×/3× fontu),
przyszłość: pełne okno X11 przez SDL2 (ETAP 4).

**Ekrany:** Home (All Games, Nintendo, Sega, Sony, DOS, Linux, Favorites,
Emulators, Controllers, Display, Settings), biblioteka z filtrami platform
(sekcje Home = filtry), Emulators, Display, Settings (z punktem System Info
na końcu listy). Z Home usunięte na prośbę użytkownika: Adventure Games,
Recently Played, System Info — Reszta: ETAP 5/6 na tej samej ramce.

**Ekran gry (podczas sesji launchera):** nazwa, platforma, emulator, sterowanie
(F5/F9/Esc), statystyki RAM/CPU, status HDMI.

## 12. Bezpieczeństwo i niezawodność

- Tylko odczyt plików gier; brak `system()` — wyłącznie `execvp` z listy argv
  (bez shell injection); ścieżki jako osobne argumenty.
- Brak pobierania BIOS/rdzeni/skryptów w MVP; komunikaty „brak BIOS: scph5501.bin
  → umieść w ~/Games/BIOS/".
- Logi: `~/.local/share/gamehub-zero/logs/gamehub-YYYYMMDD.log` (rotacja po 512 KB,
  5 plików), poziom z configa.
- Crash launchera nie dotyczy zapisów (nie trzymamy stanu tylko w RAM — biblioteka
  w SQLite, config w pliku).
- `panic`-owy scenariusz emulatora: launcher czeka na wyjście, raportuje kod,
  nie uruchamia ponownie automatycznie (brak pętli respawn).

## 13. Testy

| Warstwa | Jak | Gdzie |
|---|---|---|
| JSON, util, skaner, biblioteka, deskryptory, display (mock sysfs), input (syntetyczne `input_event`), render (checksumy bufora) | `make test` (asserty, binarka `gz_tests`, bez urządzeń) | `tests/` |
| UI przepływowy | `./gamehub-zero --sim out/ < script.keys` → BMP klatek → PNG | `scripts/sim2png.py` |
| Na urządzeniu (ETAP 4+) | checklist w `docs/platforms.md` | Cardputer Zero |

Symulator naśladuje konwencję Gh0st (`--sim DIR`, klawisze ze stdin) — ten sam
plik testowy działa na PC i na urządzeniu przez SSH.

## 14. Build i dystrybucja

- `make` — x86_64 (dev/testy), `make TARGET=aarch64` — cross (gcc-aarch64 lub
  `musl-gcc`; w CI GitHub Actions: `apt install gcc-aarch64-linux-gnu` + statyczne
  `sqlite3` — workflow w `.github/workflows/ci.yml`).
- `make deb` — `scripts/make_deb.sh`: binarka + `.desktop`
  (`X-Gh0st-SDK` bez wartości? — wpis bez SDK: launcher rysuje sam; klucze:
  `X-Gh0st-Screen=any`, ikona PNG 64×64) + ikona; uprawnienia
  dodamy przy ETAP 5 (pady) — dziś klawiatura sandboxa jest domyślna.
- Publikacja do Store M5 (opcjonalnie): `czdev` wg `CardputerZero/AppBuilder`.

## 15. Roadmap (mapowanie etapów promptu)

| Etap | Zakres | Status |
|---|---|---|
| 1 Audyt | `docs/audit.md` | ✅ |
| 2 Minimalny launcher | skan, biblioteka, UI, uruchamianie procesów, config, klawiatura | **w tej iteracji** |
| 3 Emulator Manager | RetroArch (5 platform) + DOSBox, detekcje, BIOS | deskryptory + detekcja w MVP; testy na urządzeniu |
| 4 HDMI | hot-plug, przełączanie, polityki | detekcja+uevent w MVP (testowalne z mock sysfs); reszta na sprzęcie |
| 5 Kontrolery | USB/BT pady, konfigurator mapowania | profile w configu; evdev padów w ETAP 5 |
| 6 Pozostałe platformy | ScummVM, PS1 po testach | deskryptory gotowe do rozszerzenia |
| 7 Optymalizacja | pomiary RAM/CPU/FPS | `gz_perf` + `docs/platforms.md` |
| 8 Finalizacja | .deb, instrukcje, dokumentacja | `make deb` + README |

## 16. Rozszerzenia przyszłe (architektura to przewiduje, nie implementuje teraz)

- streaming (Moonlight/Sunshine) jako backend procesowy — kolejny deskryptor,
  bez zmian w jądrze;
- pobieranie metadanych/okładek — osobny, opcjonalny moduł sieciowy;
- detekcja duplikatów — zapytanie SQL po `name`+`size`;
- statystyki czasu gry — kolumna `play_time` już przewidziana w schemacie (migracja);
- plugin API backendów — deskryptory JSON już działają jako „pluginy" na dysku.
