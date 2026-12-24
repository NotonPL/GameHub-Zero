# GameHub Zero — Macierz zgodności platform (żywa checklista)

Status: **2026-12-20**. Kolumna „Test" ma wartości:
`repo` (dowód w repozytoriach społeczności),
`URZĄDZENIE` (wymaga pomiaru na Cardputer Zero — wynik uzupełnij po ETAP 4/7),
`SYM` (przetestowane w symulatorze launchera — logika backendu).

Legenda kolumn: RAM/CPU — szacunki z `docs/audit.md` §6.

| Platforma | Backend | ARM64 | Gh0stOS | RAM | CPU | Panel | HDMI | Pady | Test |
|---|---|---|---|---|---|---|---|---|---|
| NES | RetroArch (nestopia/fceumm) | ✅ | ✅ | 30–60 MB | niski | 🟡 | 🟡 | ✅ | repo (Retro-Zero) + SYM (argv) |
| SNES | RetroArch (snes9x) | ✅ | ✅ | 50–80 MB | niski/śr. | 🟡 | 🟡 | ✅ | repo + SYM |
| GB/GBC | RetroArch (gambatte) | ✅ | ✅ | 30–50 MB | niski | 🟡 | 🟡 | ✅ | repo + SYM |
| GBA | RetroArch (mgba) | ✅ | ✅ | 50–80 MB | średni | 🟡 | 🟡 | ✅ | repo + SYM |
| SMS/GG/MD | RetroArch (genesis_plus_gx) | ✅ | ✅ | 40–70 MB | niski/śr. | 🟡 | 🟡 | ✅ | repo + SYM |
| PS1 | RetroArch (pcsx_rearmed) | ✅ | 🟡 | 120–200 MB | wysoki | 🟡 | 🟡 | ✅ | repo; **FPS → URZĄDZENIE** |
| DOS | DOSBox / dosbox-staging | ✅ | 🟡 | 80–150 MB | średni/wysoki | 🟡 | 🟡 | ✅ | SYM (folder, zip, pojedynczy exe); URZĄDZENIE (MK, Arena) |
| ScummVM | ScummVM | ✅ | 🟡 | 60–120 MB | niski/śr. | 🟡 | 🟡 | ✅ | SYM (.scummvm target); URZĄDZENIE |
| Linux ARM64 | exec ELF | ✅ | ✅ | zależnie | — | 🟡 | 🟡 | 🟡 | SYM (także katalog gry = ELF/<nazwa>) |
| Windows (GOG itp.) | — | 🔴 | 🟡 | — | — | — | — | — | **widoczność + jawny komunikat** (bez Wine/Box64); limit #3 |
| PSP | PPSSPP | ✅ | 🔴 | >250 MB | za wysoki | — | — | — | **nie wdrażamy** (A53@1GHz) |
| NDS | — | 🟡 | 🔴 | — | za wysoki | — | — | — | **poza zakresem** |

## Warunki uruchomienia na urządzeniu (uzupełnić po ETAP 4)

- [ ] `retroarch -L <core> --appendconfig …` startuje na panelu (`/dev/fb_lcd`)
- [ ] ten sam start na TV (X11 `DISPLAY` / KMS) — jak Gh0st udostępnia okno
- [ ] hot-plug HDMI podczas gry: polityka `ask` → wznowienie na panelu
- [ ] odczyt klawiatury z `LV_LINUX_KEYBOARD_DEVICE` w sandboxie launchera
- [ ] RAM/CPU w grze: `make` → ekran System Info + `~/Games` logi
- [ ] DOSBox: Mortal Kombat II odpala się z `~/Games/DOS/MortalKombat/`
- [ ] DOSBox: The Elder Scrolls: Arena odpala się (autoexec/mount)
- [ ] ScummVM: cel z pliku `.scummvm` odpowiada zarejestrowanemu targetowi

## Znane ograniczenia (jawne)

1. **Obrazy na dwóch ekranach naraz** — nie zakładane; HDMI = gra na TV,
   panel = status sterowania (lub odwrotnie wg `display.mode`).
2. **PS1/PSP** — bez pomiarów nie obiecujemy płynności; PSP wyłączone.
3. **x86 GOG/Steam** — wyłącznie komunikat o niekompatybilności;
   Box64 to eksperyment przyszłości, nie fundament.
4. **BIOS** — launcher tylko raportuje braki (`~/Games/BIOS/`), nigdy nie pobiera.
