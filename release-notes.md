# GameHub Zero v0.1.0

**Uniwersalny launcher emulatorów i gier dla M5Stack Cardputer Zero (Gh0st OS / APPLaunch).**

Pierwsze wydanie: kompletny frontend (ETAP 1–2 + detekcja backendów ETAP 3)
z gotowym pakietem `.deb` na architekturę **arm64**.

**Licencja: MIT** — otwarta dla wszystkich (używaj, modyfikuj, dystrybuuj;
tekst w `LICENSE` w repozytorium).

## Pobranie

**[⬇ Pobierz gamehub-zero_0.1.0_arm64.deb (arm64, ~0.5 MB)](https://github.com/NotonPL/GameHub-Zero/raw/v0.1.0/releases/gamehub-zero_0.1.0_arm64.deb)**

Bezpośredni link do pliku (kopia w tagu `v0.1.0` — stabilny adres).
Alternatywnie: katalog [`releases/`](https://github.com/NotonPL/GameHub-Zero/tree/v0.1.0/releases)
→ plik → przycisk *Download raw file*.

```sh
sha256sum gamehub-zero_0.1.0_arm64.deb
# 92b5078bfb6ce911cf7d53d1c17c4dc10ee0d75ea4e789cfd4f296f3c3930da1
```

## Instalacja na Cardputer Zero

```sh
sudo apt install ./gamehub-zero_0.1.0_arm64.deb
```

Aplikacja pojawi się w APPLaunch jako **GameHub Zero**
(wpis `X-Gh0st-Screen=any`, `X-Gh0st-Permissions=keyboard` — bez roota).

Wymagane emulatory (osobno, launcher pokaże komunikat gdy ich brak):

```sh
sudo apt install retroarch dosbox scummvm
```

Następnie wrzuć gry do `~/Games/` (struktura katalogów w README) i uruchom
launcher — sam zeskanuje bibliotekę.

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
make test          # testy (148 assertionów)
pip install ziglang
make zig           # statyczna binarka aarch64-linux-musl (bez rozszerzeń krypto!)
BIN=gamehub-zero-aarch64 ./scripts/make_deb.sh
```

Dokumentacja: `docs/audit.md` (audyt Gh0st OS i ekosystemu),
`docs/architecture.md` (moduły i kontrakt backendów), `README.md`.
