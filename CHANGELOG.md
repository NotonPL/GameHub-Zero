# Changelog

## 0.2.1 — 2026-12-24

### Fixed
- Installing over the old separate `gamehub-zero-cores` package (0.1.0) no
  longer fails with a dpkg file-overwrite conflict — the main package
  declares `Replaces`/`Conflicts` and takes the core files over cleanly,
  both with `apt install ./…` and plain `dpkg -i`.
- README: the optional sha256-verified install command now uses
  `--ignore-missing` — `SHA256SUMS` lists every file attached to the
  release, so checking only the downloaded `.deb` needs that flag.

### Added
- README (EN/PL): one-command installation typed directly on the Cardputer
  (`wget … && sudo apt install ./…`), with an optional sha256-verified
  variant.

### Changed
- Releases now also carry a version-independent `gamehub-zero_arm64.deb`
  asset, so the stable `releases/latest/download/…` links in the README
  never go stale.
- CI no longer builds or attaches the obsolete separate
  `gamehub-zero-cores` package (cores ship inside the main `.deb` since
  0.2.0); `docs/emulators.md` updated accordingly.

## 0.2.0 — 2026-12-24

### Added
- **Self-update**: `sudo gamehub-zero --update` downloads the latest GitHub
  release, verifies its sha256 checksum and installs it through dpkg;
  `--update-check` only reports availability. The only network feature in
  the app, triggered explicitly by the user.
- **Bundled libretro cores**: the arm64 `.deb` now ships with 7 cores in
  `/usr/share/gamehub-zero/cores` — nestopia (NES), snes9x and snes9x2010
  (SNES), gambatte (GB/GBC), mGBA (GBA), Genesis Plus GX (SMS/GG/MD) and
  PCSX ReARMed (PS1). Nine cartridge platforms work right after installing
  RetroArch. `scripts/build_cores.sh` rebuilds them from source, natively
  or cross-compiled (`CROSS=1`).
- **Six languages**: English, Polish, Spanish, French, Chinese and Japanese,
  switchable in Settings; CJK glyphs are embedded (a generated GNU Unifont
  subset, `scripts/make_cjk_font.py`).
- **Controllers**: up to four pads with hot-plug and per-pad button mapping
  (8 buttons → any UI action) stored per device name.
- **Keybinds per game**: all 24 RetroPad actions, including analog stick
  directions, bindable to any key, with a live search (`/`) on the binding
  screen.
- **Emulator screen actions**: Enter on an emulator opens its file location,
  a built-in text editor opens its config (F2 saves), F5 refreshes detection.
- **More emulators**: DOSBox-X, Mupen64Plus (N64 platform, `.n64/.z64/.v64`)
  and FS-UAE (Amiga platform, `.adf/.adz/.dms`).
- **Settings**: sectioned layout, backups browser, controllers shortcut;
  splash screen with game count (`ui.splash_ms`, 0 disables).
- **Per-game files**: every game folder gets `saves/`, `states/` and
  `config/`; a hand-written per-game RetroArch config wins over the
  generated one.
- **Diagnostics**: `--bench` measures scan/render timings and launcher
  CPU/RSS; the in-game session view shows emulator CPU and RSS; `--check`
  reports where each emulator was searched.
- **HDMI**: "Game on TV" modes, black panel output while playing on HDMI.
- Text editor, file browser and backup browser are available from the UI.

### Fixed
- **TES2 Daggerfall detected as Windows**: DOS launcher search now goes three
  levels deep before a folder is classified as Windows — GOG-style DOS
  releases are recognized correctly (covered by a unit test).
- **ScummVM not detected**: the binary is now searched in PATH,
  `/usr/games` (Debian keeps it outside the default PATH), snap, flatpak and
  `~/.local/bin`; a custom path can be set with `backends.exe.scummvm`.
- Bindings survive creating a per-game `config/` folder; clearing a binding
  removes it from both files.
- `H` no longer reaches RetroArch as a reset key; the in-game "press Esc
  twice" hint shows for 2 seconds (`ui.esc_hint_seconds`).
- Makefile now tracks header dependencies (`-MMD -MP`), which previously
  could produce stale objects and subtle memory corruption after struct
  changes.

## 0.1.0

First public release: game detection and library, emulator backends
(RetroArch, DOSBox, ScummVM, native Linux), HDMI hot-plug, gamepad support,
save backup service, `.deb` packaging for APPLaunch / Gh0st OS.
