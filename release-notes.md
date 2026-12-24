prepared
 Zero v0.1.0

**Uniwersalny launcher emulatorów i gier dla M5Stack Cardputer Zero (Gh0st OS / APPLaunch).**

Pierwsze wydanie: kompletny frontend (ETAP 1–5) z gotowym pakietem `.deb`
na architekturę **arm64**.

**Zakres v0.1.0 (fale1–8):** wykrywanie platform/biblioteka/uruchamianie,
audio/monitor wydajności/aktualizacje, **splash + wyszukiwarka + grupy
platform + zakładki + klawisze skrótu + Ekwipunek gry**, **pady USB/BT
(evdev, do4, hotplug, On/Off per pad, mapping A/B/Start/X)**, **języki
EN/PL/ES/FR** (cykl w Settings; zh/ja odroczone do fontu CJK), **wydajność
(cache /proc 1/s, CPU/RSS/szczyt launchera, uczciwa linia „Zasilanie: n/a”)**,
testy **366 OK / 0 FAIL**.

**Licencja: MIT** — otwarta dla wszystkich (używaj, modyfikuj, dystrybuuj;
tekst w `LICENSE` w repozytorium).

## Pobranie

**Launcher (do wyboru):**

**[⬇ gamehub-zero_0.1.0_arm64.deb — ARM64, ~0.66 MB](https://github.com/NotonPL/GameHub-Zero/raw/v0.1.0/releases/gamehub-zero_0.1.0_arm64.deb)** ·
[plik w tagu v0.1.0](https://github.com/NotonPL/GameHub-Zero/tree/v0.1.0/releases) ·
[wydanie z assetami](https://github.com/NotonPL/GameHub-Zero/releases/tag/v0.1.0)

```sh
sha256sum gamehub-zero_0.1.0_arm64.deb
# ee33bcc6457b41e8fdeafa78c3e42bb5ab984b7e16392006291c3d0694544286
```

**Rdzenie libretro (osobny pakiet):**

**[⬇ gamehub-zero-cores_0.1.0_arm64.deb — ARM64, ~3.4 MB](https://github.com/NotonPL/GameHub-Zero/releases/download/v0.1.0/gamehub-zero-cores_0.1.0_arm64.deb)**

## Instalacja na Cardputer Zero

```sh
sudo apt install ./gamehub-zero_0.1.0_arm64.deb
```

Aplikacja pojawi się w APPLaunch jako **GameHub Zero**
(wpis `X-Gh0st-Screen=any`, bez uprawnień specjalnych — klawiatura
sandboxa jest domyślna; bez roota, zgodnie ze skillami `gh0st-app`).

Wymagane emulatory (osobno, launcher pokaże komunikat gdy ich brak):

```sh
sudo apt install retroarch dosbox scummvm
```

Następnie wrzuć gry do `~/Games/` (struktura katalogów w README) i uruchom
launcher — sam zeskanuje bibliotekę.

## Keybindy per gra, ekran i HDMI

- **wszystko BEZ klawisza Fn** — w grach kierunki na legendach
  **F/X/Z/C** (bez Fn!), A = **Spacja**, B = **Shift** (X/Z zajęte przez
  kierunki). Żaden przycisk nie wymaga Fn — trzymanie Fn nie psuje
  pozostałych klawiszy.
- **Keybindy per gra**: Szczegóły gry → „Keybindy (na grę)" — dowolny
  klawisz → dowolny przycisk RetroPad (A/B/X/Y/L/R/Start/Select/kierunki).
  Zapis w `Config/keybinds.json`, aplikowane do `append.cfg` jako
  `input_player1_*` (nadpisanie wygrywa nad globalnym). Del = powrót do
  domyślnego.
- **ekran w Ustawieniach**: „Wyświetlacz" przeniesiony z menu głównego;
  nowe wiersze **Rozdzielczość** (auto + lista trybów z sysfs) i
  **Wyjście** (Panel/HDMI).
- **HDMI z obrazem**: przy hot-plug drugi framebuffer (wirtualny ekran
  TV) jest **dynamicznie wykrywany z sysfs** (bez hardcoded fb0/fb1 —
  kontrakt) i podmieniany, gdy jest większy od panelu; **pełny ekran
  z ramką** — UI skalowane nearest + ramka (640×360 przy ≥960 px).
- **Q=Exit usunięte** — bind i pasek statusu (wyjście: Esc na Home).

## Poprawki: gry DOS, gry z GOG, duplikaty [missing]

- **gry DOS odpalają się**: katalog gry (np. `Games/DOS/MortalKombat/`)
  był montowany jako **rodzic**, a DOSBox dostawał **nazwę katalogu**
  jako komendę → „Illegal command” i natychmiastowe wyjście. Teraz
  launcher (`exe/com/bat`) jest znajdowany **wewnątrz katalogu**
  (nazwa katalogu > .bat > .exe > .com, pomijając `setup/unins/…`),
  `mount c` wskazuje katalog gry, a ścieżki w autoexec używają `\`.
  Pliki `.zip` gier DOS są **rozpakowywane** (`unzip`) do
  `Config/dosbox/unpacked/<gra>/` i uruchamiane stamtąd; brak `unzip`
  albo brak launchera = komunikat na ekranie DOSBox zamiast
  milczącego zamknięcia.
- **gry z GOG widoczne**: instalatory `setup_*.exe` i katalogi z plikami
  Windows (PE) trafiają do biblioteki jako platforma **Windows**
  (osobna kategoria na ekranie głównym). Start gry Windows = jawny
  komunikat „brak backendu” (bez Wine/Box64 — uczciwie, bez zgadywania).
  Katalogi gier **Linux** (ELF o nazwie katalogu albo `<nazwa>.sh`)
  też są wykrywane; binarka x86-64 = komunikat o nieobsługiwanej
  architekturze zamiast cichego błędu.
- **koniec duplikatów `[missing]`**: po przenieniu gry (ta sama nazwa
  i platforma, nowa ścieżka) stary wpis **podąża za plikiem**
  (ulubione i notatki zachowane), a zbędne kopie [missing] są scalane —
  All Games nie pokazuje tej gry dwa razy. Wykrywanie **śmieci**:
  `cover.png` i inne pliki danych w katalogach platform **nie** trafiają
  już do biblioteki (klasyfikacja pliku = rozszerzenie + zawartość,
  nie sama ścieżka).
- **testy: 273 OK / 0 FAIL** (fixtures PE/MZ/ELF, katalog DOS, zip,
  scalanie przeniesień, odrzucanie śmieci).

## HDMI: gra na TV, czarne wyjście, stabilny obraz

- **gra na TV**: gdy rysujemy na HDMI, RetroArch startuje sterownikiem
  **DRM** na connectorze TV (`video_monitor_index`). W Ustawieniach →
  Wyświetlacz nowy wiersz **Gra na TV**: `Monitor 1` (domyślnie) /
  `Monitor 2` / `wyłącz` — jeśli po starcie gra zostanie na panelu,
  wystarczy przełączyć index (bez reinstalacji). Gdy HDMI nie ma albo
  ustawienie = `wyłącz` → czyste środowisko i zachowanie jak dotychczas;
  nieznany sterownik = bezpieczny fallback RetroArch (bez awarii gry).
- **TV czarna po wyjściu**: przy zamykaniu launchera framebuffer TV jest
  zalewany czernią — po Esc ekran gaśnie zamiast pokazywać ostatni kadr
  („launcher tylko gdy jest włączony”).
- **koniec migotania**: na czas działania konsola przechodzi w
  `KD_GRAPHICS` (fbcon nie rysuje kursora/odświeża ekranu), a hot-plug
  HDMI ma debounce 1.5 s — skaczące złącze/EDID nie przełąca fb w kółko.

## Poprawki: dźwięk i strzałki bez Fn

- **dźwięk przestaje trzaskać**: `append.cfg` pisał `audio_buffer_size`,
  którego RetroArch **ignoruje** — zostawało domyślne64 ms i na tym
  sprzęcie był underrun. Teraz piszemy poprawne `audio_latency`
  (1024→256 ms,2048→512 ms; widać w Ustawieniach jako „~256 ms") +
  `audio_sync=true` + `video_threaded=true` (odciąża wątek AV);
- **UI nie odświeża się co s podczas gry** (render+flip = skok CPU
  dokładający się do zacinania dźwięku);
- **szybszy start gier**: RetroArch bez skanu gamepadów
  (`input_autodetect_enable=false`), bez zapisu configa i historii
  przy wyjściu;
- **skan biblioteki nie rusza już podczas gry** (readdir+sqlite = skok
  CPU w trakcie sesji, też potrafił rozjechać audio);
- **strzałki bez Fn**: wg kontraktu Gh0stOS driver daje strzałki dopiero
  przy **Fn+F/X/Z/C** — teraz same F/X/Z/C też nawigują (UI nie ma pól
  tekstowych, gry czytają evdev wprost — nic się nie psuje). Zapisany
  `keymap.json` nie wymarze nowych ustawień (nieznane akcje pomijane).

## Szybsze wejście, czystsze menu, rdzenie RetroArch

- **koniec opóźnienia nawigacji** — każdy naciśnięty klawisz odrysowuje
  ekran natychmiast (wcześniej menu czekało na tick co1 s);
- **menu główne bez Adventure Games, Recently Played i System Info**
  (11 pozycji; skróty F1/F2/F3 po aktualizacji indeksów);
- **F10 → pełne Ustawienia** (wcześniej tylko System Info); System Info
  przeniesione jako ostatni punkt listy Ustawień — Esc wraca do Settings;
- **rdzenie RetroArch**: launcher szuka `<rdzeń>.so` we wszystkich
  katalogach naraz (config/apt/`gamehub-zero-cores`) — pusty katalog
  configa nie blokuje już wykrycia systemowych pakietów libretro;
- **nowy pakiet `gamehub-zero-cores_0.1.0_arm64.deb`** — CI pobiera
 6 najpopularniejszych rdzeni (nestopia, snes9x, gambatte, mgba,
  genesis_plus_gx, pcsx_rearmed) z oficjalnego buildbot.libretro.com,
  dokleja do release i wrzuca jako asset; lokalnie: `scripts/fetch_cores.sh`
  + `scripts/make_cores_deb.sh`;
- `install_emulators.sh` krok3 instaluje najpopularniejsze pakiety
  libretro **dynamicznie** (szukanie po kluczach — bez zgadywania nazw).

## Poprawka: klawiatura na urządzeniu

Po audycie reguły4 wcisnąłem zbyt twardą walidację (odmowa, gdy
urządzenie nie zgłasza `KEY_A`) — na Cardputer Zero to wyłączyło
wejście. Teraz:

- ścieżki kontraktu (env → `cardputer-zero-internal` → `by-path`)
  otwieramy **bez odmowy**;
- awaryjny skan `event*` (jak w starej wersji) tylko gdy żadna ze
  ścieżek kontraktu nie istnieje — logowane jako WARN;
- diagnostyka: **ostatni klawisz pokazuje się w tytule przez5 s**
  (np. `GameHub Zero · K42`), na Kontrolerach pełna linia, a
  `GAMEHUB_LOG=debug` zapisuje surowe `code=`/`val=` do logu;
- log startu mówi dokładnie, której ścieżki próbowano i czego brak.

**Jeśli nadal nie działa:** wyślij `tail -30
~/.local/share/gamehub-zero/logs/gamehub-YYYYMMDD.log` oraz wynik
`grep -E "N:|H:" /proc/bus/input/devices`.

## Zgodność ze skillami Gh0st (`gh0st-app`)

Audyt oficjalnym narzędziem `skills/gh0st-app/tools/gh0st-app-check`
z repozytorium Gh0stOS: **źródło i `.deb` — 0 błędów**. W tym wydaniu:

- klawiatura wybierana dokładnie wg reguły4: `$LV_LINUX_KEYBOARD_DEVICE`
  → `/dev/input/cardputer-zero-internal` →
  `/dev/input/by-path/platform-3f804000.i2c-event` (bez skanowania
  `eventN`);
- brak `X-Gh0st-Permissions` (reguła11 — klawiatura sandboxa jest
  domyślna; `keyboard` wróci przy ETAP 5 przy padach);
- `Section: APPLaunch`, `Homepage` w `DEBIAN/control` (wzorzec z
  `reference/packaging.md`);
- logi liczone: codzienne `gamehub-*.log` przycinane po14 dniach,
  `launch-*.log` zostaje5 najnowszych (reguła17).

## Co robi

- **angielski jako główny język UI** (domyślnie), polski w
  *Settings → Language*; poprawna odmiana „1 game/2 games", „1 gra/5 gier",
  krótkie nazwy platform i przycinanie ścieżek bez ucinania;
- **poprawki z testu na urządzeniu (qemu)**: skaner `Linux/` przyjmuje
  tylko pliki ELF aarch64 (koniec „31 gier" z plików danych), gry
  startują w swoim katalogu (`cwd` — fix dla gry ccleste), alias skryptu
  `fav` = F2 (przełączanie ulubionych w symulatorze);
- **`gamehub-zero --check`** — diagnostyka: które emulatory i rdzenie
  libretro są zainstalowane, czego brakuje i jak to dodać (kod wyjścia
  0 = komplet, 1 = braki);
- **`scripts/install_emulators.sh`** + **`docs/emulators.md`** — pełna
  instrukcja dodawania emulatorów dla każdej platformy (RetroArch/DOSBox/
  ScummVM, rdzenie, własny backend z JSON);
- **auto-wykrywanie nowych gier (inotify)** — plik wrzucony do `~/Games/`
  pojawia się w bibliotece w ~1 s, bez restartu i bez ręcznego skanu;
- skanuje `~/Games/` i rozpoznaje platformy (NES, SNES, GB, GBC, GBA, SMS, GG,
  MD, DOS — EXE/COM/BAT/ZIP, ScummVM, ELF Linux);
- biblioteka w SQLite: ulubione, ostatnio grane, ręczna zmiana platformy/backendu;
- uruchamia emulatory jako **osobne procesy** (RetroArch z generowanym
  `--appendconfig`, DOSBox z generowanym `.conf`, ScummVM z pliku `.scummvm`);
- panel 320×170 (fbdev) + wykrywanie HDMI (DRM sysfs + uevent, hot-plug);
- klawiatura evdev + mapowanie w `~/Games/Config/keymap.json`;
- zapisy/stany w `~/Games/Saves|States`, logi w `~/.local/share/gamehub-zero/logs/`.

## Znane ograniczenia (jawne)

- **Nie testowano na fizycznym urządzeniu** — checklist w `docs/platforms.md`.
- PSP/NDS poza zakresem (512 MB / Cortex-A53 1 GHz); PS1 wymaga pomiarów.
- Brak emulatorów = komunikat w UI, nigdy awaria launchera.
- Obraz HDMI w trakcie gry: polityka `ask|keep|relaunch` (ETAP 4 na sprzęcie).

## Budowanie od zera

```sh
make test          # testy (223 assertionów)
pip install ziglang
make zig           # statyczna binarka aarch64-linux-musl (bez rozszerzeń krypto!)
BIN=gamehub-zero-aarch64 ./scripts/make_deb.sh
```

Dokumentacja: `docs/audit.md` (audyt Gh0st OS i ekosystemu),
`docs/architecture.md` (moduły i kontrakt backendów), `README.md`.
