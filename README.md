<p align="center">
  <img src="docs/banner.png" alt="GameHub Zero" width="830">
</p>

<p align="center">
  <a href="../../actions/workflows/ci.yml"><img src="https://github.com/NotonPL/GameHub-Zero/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-green.svg" alt="License: MIT"></a>
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/NotonPL/GameHub-Zero" alt="Release"></a>
  <img src="https://img.shields.io/badge/tests-775%20OK-brightgreen.svg" alt="Tests: 775 OK">
  <img src="https://img.shields.io/badge/platforms-arm64%20%2B%20amd64-blue.svg" alt="Platforms: arm64 and amd64">
</p>

<p align="center">
  <b>English</b> · <a href="README.pl.md">Polski</a>
</p>

**GameHub Zero** is a retro game launcher for the **M5Stack Cardputer Zero**
(Gh0st OS). It scans your `~/Games` folder, recognizes what you have — DOS
games, cartridges, ScummVM adventures, native Linux builds — and launches
each one through the right emulator. It drives the small 320×170 panel and an
HDMI display with hot-plug, supports up to four USB/Bluetooth gamepads, and
speaks six languages. The launcher is a single dependency-free C binary;
emulators run as separate processes.

## Download

**[⬇ gamehub-zero_arm64.deb](https://github.com/NotonPL/GameHub-Zero/releases/latest)**
— one file: the launcher **plus 7 bundled libretro cores** (NES, SNES, GB/GBC,
GBA, Master System/Game Gear/Mega Drive, PS1), so cartridge platforms work
out of the box. Checksums are in `SHA256SUMS` attached to every release.

## Install

The quick way — type this **on the Cardputer itself**:

```sh
wget https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb \
  && sudo apt install ./gamehub-zero_arm64.deb
```

<details>
<summary>With sha256 verification (optional)</summary>

```sh
wget https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb \
     https://github.com/NotonPL/GameHub-Zero/releases/latest/download/SHA256SUMS
sha256sum -c --ignore-missing SHA256SUMS && sudo apt install ./gamehub-zero_arm64.deb
```

</details>

No `wget`? Use `curl -fLO <url>`. Prefer a browser? Download the `.deb` from
the [latest release](../../releases/latest) and copy it to the device. Then:

```sh
sudo apt install retroarch dosbox scummvm   # emulators from Debian
gamehub-zero --check                        # shows what is ready, what is missing
```

Upgrading from 0.1.x where the cores came as a separate `gamehub-zero-cores`
package? 0.2.1 replaces it automatically — no manual removal needed.

Put your games into `~/Games/` (folders are created on first run — the layout
is below), start **GameHub Zero** from the APPLaunch menu and play.

## Updating

No more copying files by hand — when a new version is published here:

```sh
sudo gamehub-zero --update         # downloads the latest release, verifies sha256, installs via dpkg
sudo gamehub-zero --update-check   # just check whether something new is available
```

Releases contain both **arm64** (Cardputer Zero) and **amd64** (Debian/x86-64)
packages; the updater selects the architecture automatically. Network requests
have hard time limits and report a timeout instead of hanging indefinitely.

Installed a version older than 0.2.3 and the shell says `gamehub-zero: command
not found`? The binary used to live only in `/usr/share/APPLaunch/bin/` —
call it by its full path once (it will install the `gamehub-zero` command):

```sh
sudo /usr/share/APPLaunch/bin/gamehub-zero --update
```

Or reinstall in one line (works from any version):

```sh
curl -fsSL https://github.com/NotonPL/GameHub-Zero/releases/latest/download/gamehub-zero_arm64.deb -o /tmp/gz.deb && sudo dpkg -i /tmp/gz.deb
```

This is the only network feature in the app and it never runs on its own.

## Uninstalling

```sh
sudo gamehub-zero --uninstall          # remove the app (dpkg -r); config and library stay
sudo gamehub-zero --uninstall-purge    # clean removal: app + its config, library db and logs
```

Both commands ask for confirmation (add `--yes` to skip it). **Your games,
saves, states and BIOS files are never touched** — clean removal deletes only
the launcher's own files (`~/.local/share/gamehub-zero/`,
`~/Games/Config/config.json`, `keybinds.json`, `keymap.json`, `dosbox/`,
`retroarch/append.cfg`). To preview the plan without removing anything, run
with the `GAMEHUB_UNINSTALL_DRYRUN=1` environment variable.

Installed a version older than 0.2.4 without these commands? Remove the
package directly, or use the emergency script from this repository:

```sh
sudo dpkg -r gamehub-zero                                   # remove the app
curl -fsSL https://raw.githubusercontent.com/NotonPL/GameHub-Zero/main/scripts/uninstall.sh -o /tmp/gz-uninstall.sh
sh /tmp/gz-uninstall.sh --purge                             # clean removal, works from any version
```

## Troubleshooting

**No games detected, or `--update` says GitHub is unreachable?** Run the
built-in diagnostics and paste the report when asking for help:

```sh
gamehub-zero --doctor          # paths, permissions, games found, library, network, clock
sudo gamehub-zero --doctor     # same, but as root (different home directory!)
```

The report checks where the launcher looks for games (`~/Games` by default —
and warns if `games_path` in the config points elsewhere), lists the files it
sees, runs a trial scan, and tests the GitHub connection with a specific hint
(DNS? no network? wrong system clock — TLS certificates need a sane date?).

Common causes of "no games detected":
- the launcher was started with `sudo`/as root while the games live in a
  normal user's `~/Games` (root's home is `/root`) — start it normally, or
  run `sudo gamehub-zero --doctor` to see which paths root sees;
- games are placed outside `~/Games/<platform>/`;
- `games_path` in `~/Games/Config/config.json` points to a different folder
  (Settings → reset it, or fix the file).

## Screenshots

| Home | Library | Game details |
|---|---|---|
| ![home](docs/screens/home.png) | ![library](docs/screens/library.png) | ![game](docs/screens/game.png) |

| Emulators | Settings | Keybinds per game |
|---|---|---|
| ![emulators](docs/screens/emulators.png) | ![settings](docs/screens/settings.png) | ![keybinds](docs/screens/keybinds.png) |

The interface is available in English, Polish, Spanish, French, Chinese and
Japanese (CJK glyphs are built in, no system fonts needed):
![zh](docs/screens/home-zh.png)

## Features

- **Game library** — automatic detection of 20+ platforms from file types and
  folder layout; move or rename a game and the entry follows it, no duplicates.
  DOS detection looks four levels deep, so GOG-style releases (TES2
  Daggerfall, Arena) are classified as DOS, not Windows. Entries whose files
  are gone can be removed from the library from the game details screen.
- **Bundled libretro cores** — nestopia, snes9x, snes9x2010 (faster on the
  A53), gambatte, mGBA, Genesis Plus GX and PCSX ReARMed ship inside the
  `.deb`; RetroArch finds them automatically.
- **HDMI support** — hot-plug detection, resolution switching, fullscreen with
  letterbox, or black out the panel while playing on TV.
- **Controllers** — up to four USB/Bluetooth pads with hot-plug; per-pad
  button mapping (A/B/X/Y/L/R/Select/Start → any UI action) saved per device
  name, so it survives replugging into another port.
- **Keybinds per game** — all 24 RetroPad actions (including analog sticks)
  can be bound to any keyboard key, per game, with a live search (`/`).
- **Saves stay tidy** — every game gets its own `saves/`, `states/` and
  `config/` folder; the generated RetroArch config is written per game and a
  hand-edited file wins over the generated one.
- **Editable by design** — built-in file browser and text editor: Enter on an
  emulator opens its location, edits its config (F2 saves); backups browser
  in Settings; everything is plain text on disk.
- **Six languages** — EN/PL/ES/FR/ZH/JA, switchable in Settings.
- **Honest diagnostics** — `gamehub-zero --check` tells you exactly which
  emulator, core or BIOS is missing and how to install it; `--bench` measures
  scan/render times and launcher CPU/RSS on the device.
- **Native games** — Linux aarch64 binaries and folders work as games too.

## Supported platforms

| Platforms | Runs on | You install |
|---|---|---|
| NES, SNES, GB, GBC, GBA, SMS, GG, Mega Drive, PS1 | RetroArch + bundled cores | `retroarch` |
| N64, Amiga, C64, ZX Spectrum, Atari ST/2600 | Mupen64Plus, FS-UAE, VICE, Fuse, Hatari, Stella (or libretro cores) | `scripts/install_emulators.sh` |
| DOS (files, folders, `.zip`) | DOSBox / DOSBox Staging / DOSBox-X | `dosbox` |
| Adventure games | ScummVM (found in PATH, `/usr/games`, snap, flatpak, `~/.local/bin`) | `scummvm` |
| Linux aarch64 | the game itself | — |
| Windows `.exe` | listed in the library, launches with a clear message (no Wine/Box64 on this class of hardware) | — |

Details, per-platform notes and BIOS policy: [docs/emulators.md](docs/emulators.md).

## Repository structure

```
src/core/        launcher engine: scanner, library, config, backends, input, i18n, self-update
src/ui/          interface: screens, renderer, built-in fonts (incl. CJK subset), splash
src/main.c       entry point: --sim, --check, --bench, --update
tests/           unit and integration assertions (make test)
scripts/         build & release helpers (deb packaging, core builds, CJK font generator, simulator)
docs/            emulator guide, architecture, audit, platform checklist, screenshots
packaging/       .desktop entry and icon for APPLaunch
vendor/          sqlite amalgamation, font8x8 — static in-repo resources, no hard dependencies
DEBIAN/          control file for the .deb package
```

## On-device layout

```
~/Games/
├── Nintendo/{NES,SNES,GameBoy,GameBoyColor,GameBoyAdvance,NintendoDS,N64}/
├── Sega/{MasterSystem,GameGear,MegaDrive}/
├── Sony/{PS1,PSP}/
├── Amiga/  DOS/<GameName>/  ScummVM/  Linux/  Other/
├── BIOS/                    # detected only — the launcher never downloads BIOS files
├── Saves/<platform>/<game>/ # plus per-game saves/, states/, config/ folders
└── Config/                  # config.json, keymap.json, keybinds.json, backups
```

## Building from source

```sh
make            # native build (x86_64, used by the simulator and tests)
make test       # unit tests
./scripts/run_sim.sh          # UI simulator: renders frames without the hardware
make zig        # static aarch64 binary via zig (pip install ziglang)
CROSS=1 ./scripts/build_cores.sh   # build the bundled libretro cores from source
CORES_DIR=cores BIN=gamehub-zero-aarch64 ./scripts/make_deb.sh   # assemble the .deb
```

The build is plain C99 with no external libraries — sqlite and the fonts are
vendored. CI runs the tests; releases build and attach both arm64 and amd64
packages, with architecture-matched libretro cores.

## Documentation

- [docs/emulators.md](docs/emulators.md) — which emulator, which files, BIOS rules, troubleshooting
- [docs/architecture.md](docs/architecture.md) — modules, backend contract, roadmap
- [docs/platforms.md](docs/platforms.md) — per-platform compatibility checklist
- [CHANGELOG.md](CHANGELOG.md) — what changed between releases

## License

[MIT](LICENSE) — use, modify and distribute freely, including commercially.
Bundled third-party resources keep their own licenses: SQLite (public domain),
font8x8 by Daniel Hepper (public domain), a CJK subset of GNU Unifont (OFL 1.1
/ GPL2+ with font exception), and the libretro cores listed in
[docs/emulators.md §12](docs/emulators.md) (GPL-2+, MPL-2.0 and the
non-commercial licenses of Snes9x / Genesis Plus GX — this package is
distributed free of charge).
