# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[SemVer](https://semver.org/).

## [Unreleased]

### Added
- The remaster ([docs/remaster.md](docs/remaster.md)): the 3D on the GPU through
  pcrecomp's `gpu3d/d3d6` (pcrecomp #235, Direct3D 11). In Ambush on a Radeon
  RX 6700, offscreen: 26-28 frames a second with the engine at 1920x1080, 30-34
  at 640x480, 16-17 at 3840x2160; `--classic` (Direct3D's RGB device) 5-6 at
  640x480.
- Any resolution: the engine draws at `--res WxH`, by default the window's
  first size (16:9 at 85% of the work area).
- Widescreen: `hook_fov` (the engine's SetCameraFOV) widens the view by the
  screen's shape; `--classic-fov`. Not yet the exact 4:3 framing.
- The window through pcrecomp's presenter (`present_attach`): F10 settings,
  F11 and Alt+Enter fullscreen, its place in `shogo.ini`; the Xbox pad as
  Shogo's default keys (`--no-pad`).
- `--headless` (a desktop of its own, the picture offscreen, synthetic keys),
  `--fps`, `--census`/`--census-frame` (what the renderer asks of Direct3D,
  `src/runtime/census.c`), `--profile`, `--fov-ab`, `--d3d6-log`, `--msaa`.

### Changed
- No relaunch under Windows' `16BITCOLOR` layer (`--no-16bit` is gone): d3d6
  makes the surfaces 16-bit itself.
- `--key` holds a key for a second (the software renderer draws few frames).
- The Setup shortcut runs `shogo.exe --run`; the host passes the engine its
  own `+windowed 1 +RGBRast 1 +screenwidth/+screenheight` (and
  `+soundenable 0` under `PCRECOMP_MUTE`).

## [0.1.0] - 2026-11-20

- Builds against pcrecomp main; the `pcrecomp-lithtech` branch is merged.
  `CMakeLists.txt` uses main's `cmake/pcrecomp_gen.cmake` again.

### Fixed
- The build configures against `pcrecomp-lithtech` again: the generated C was
  added through pcrecomp-hostfixes' `cmake/pcrecomp_gen.cmake`, which that
  branch lacks; without it `CMakeLists.txt` adds the files itself, at `/Od`.

### Changed
- The generated C is compiled at `/Od` (`-DPCRECOMP_GEN_OPT=ON` for `/O2`):
  minutes instead of about 25 more.
- README in the redalert2-recomp order.

### Added
- `NOTICE.md` (replaces `NOTICE`), `CONTRIBUTING.md`, `CONTRIBUTORS.md`,
  `docs/building.md`, `docs/testing.md`, and a `setup.sh` that says there is
  no Linux or macOS build yet.
- `Setup.cmd` (`tools/setup.ps1`): one-click setup from your installed, 2.2-patched
  copy. Checks Python, `pefile`/`capstone`, pcrecomp (`pcrecomp-lithtech`) and
  Visual Studio, links the game as `game\`, rebases, catalogs, lifts, builds and
  leaves a `Shogo` shortcut.
- `launcher/launcher.json` and a hand-run `installer` workflow for
  recomp-launcher.
- `CHANGELOG.md`, `ROADMAP.md`; README rewritten in the pcrecomp house style.
- Into the first mission: menus, new game, difficulty, the briefing and the
  Ambush level, driven by `--key` (`docs/bringup.md` sections 6 and 7).
- The `--shot` back-buffer capture.
- First boot of Shogo 2.2 on pcrecomp `native32`: 8 modules, 14,567 functions,
  0 lift errors, the main menu drawn by the lifted `d3d.ren`.
