# Changelog

## 0.2.6 — 2026-12-26

### Fixed
- **`sudo gamehub-zero --update` has bounded network waits**: curl/wget are
  killed together with their child processes when a request stalls, instead of
  waiting indefinitely in `waitpid()`. API/metadata requests have a 45-second
  limit and package downloads a 300-second limit; `GAMEHUB_UPDATE_NET_TIMEOUT`
  can override the limit for diagnostics/tests.
- **Release asset selection is architecture-safe**: the updater prefers the
  exact versioned package and supports the stable `gamehub-zero_<arch>.deb`
  fallback without accepting unrelated assets.
- **Releases now contain both arm64 and amd64 packages**, with architecture-
  checked bundled cores and SHA-256 sums for every attached package.

## 0.2.5 — 2026-12-25

### Added
- **`gamehub-zero --doctor`** — full diagnostics in one command: user/HOME
  (with a warning when run as root — root's home is `/root`, a classic cause
  of "no games detected"), every path with read/write permissions, config
  sanity (`games_path` pointing elsewhere is flagged!), the actual content
  of the games directory, library database contents with `[missing]` marks,
  a trial scan listing every detected game, last launcher log lines, and a
  GitHub connectivity test with a specific diagnosis.

### Fixed
- **`--update` network errors now say WHY**: missing curl/wget, DNS failure,
  no connection, timeout, or TLS/SSL error — each with a concrete hint,
  including the classic wrong-device-clock case (TLS certificates require a
  sane system date; the message shows the current date and how to fix it).
  Previously every failure showed a generic "cannot reach GitHub".

## 0.2.4 — 2026-12-24

### Added
- **Uninstall commands**: `sudo gamehub-zero --uninstall` removes the app
  (dpkg -r) keeping config and library; `sudo gamehub-zero --uninstall-purge`
  additionally removes the launcher's own data (config, library database,
  logs). Both ask for confirmation (`--yes` skips it), support
  `GAMEHUB_UNINSTALL_DRYRUN=1` to preview the plan, and are hard-restricted to
  the launcher's own files — games, saves, states and BIOS are never touched.
  Emergency `scripts/uninstall.sh` works from any installed version.

## 0.2.3 — 2026-12-24

### Fixed
- **`gamehub-zero --update` was not found as a command**: the binary was
  installed only into `/usr/share/APPLaunch/bin/` with no `/usr/bin` entry,
  so the shell could not find it. The package now ships a
  `/usr/bin/gamehub-zero` symlink — `sudo gamehub-zero --update` works from
  any terminal. Update messages also mention the full path for installations
  older than 0.2.3.

## 0.2.2 — 2026-12-24

### Fixed
- **Polish (and Latin) diacritics, arrows and punctuation in the menu are
  finally rendered with real glyphs** — the font had them, but the renderer
  transliterated everything to ASCII, so the UI showed `Zazolc gesla` instead
  of `Zażółć gęślą`, and `—`/`…`/`„` appeared as `?`. Arrows `←→↑↓↔`,
  dashes, ellipsis and the Polish low quotation mark got proper 8×8 glyphs.
- **DOS games no longer show up as Windows games**: `.exe` files with a PE
  header placed in `~/Games/DOS/` (installers, tools) are skipped instead of
  being added to the library as Windows games; DOS launcher detection now
  searches four directory levels deep and skips installer files (`setup`,
  `install`, `unins…`, `dosbox`) with a fallback when nothing else exists.
- **DOS games marked as Windows now run**: if an entry's platform is `win`
  but the file is an MZ executable or the folder contains a DOS launcher,
  the game starts through DOSBox with a status note instead of the
  "Wine/Box64 is not available" dialog (fixes e.g. The Elder Scrolls:
  Arena not launching).
- **System Info hardened** against device-specific crashes: `uname` result
  checked, `/proc/cpuinfo` parsing fixed (was able to read past the buffer
  on lines without a space after the colon) and now also recognizes ARM
  `Hardware`/`Processor` lines, NULL guards around paths and perf cache.
- Esc on the home screen no longer quits the launcher instantly — it asks
  for a second Esc (status bar), matching the in-game exit pattern.
- Emulator action cursor resets when entering the emulator info screen.

### Added
- **Remove a game entry from the library** (game details → *Remove from
  library*, double Enter to confirm) — clears `[missing]` leftovers without
  touching any game files. Available in EN/PL/ES/FR/ZH/JA.
- `GZ_SIM_SIZE=640x360` environment variable for the simulator (tests the
  HDMI-scaled UI layout).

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
