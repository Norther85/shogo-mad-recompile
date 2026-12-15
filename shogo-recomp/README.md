# Shogo: Mobile Armor Division — Static Recompilation

Static recompilation of **Shogo: Mobile Armor Division** (Monolith, 1998), the
first LithTech game, from its shipping Windows binaries (the 2.2 patch) to
native C. LithTech is split across modules, and every one that runs
Monolith's code (`Client.exe`, the `d3d.ren` and `soft.ren` renderers,
`server.dll`, and the game DLLs inside `SHOGOP3.REZ`) is lifted to C and
linked into one 32-bit host that calls the real DirectDraw, Direct3D,
DirectInput and Miles. No emulator, no wrapper DLLs. The 3D is drawn on the GPU (Direct3D 11) at any
size, where the original could only find Direct3D's software rasteriser.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain, on
its `main` branch.

![Ambush at 1920x1080 on the GPU, recompiled code throughout](docs/screenshots/remaster-ambush.png)

## Getting Started

You need **your own copy of Shogo**, patched to 2.2: the US CD's `Game\`
folder and `Data\SHOGO.REZ` copied into one folder, with the 2.2 patch
(`shogo_2214_full.zip`, see [docs/bringup.md](docs/bringup.md)) unzipped over
it. That folder holds `Client.exe` and `SHOGOP3.REZ`. Nothing from the game
is in this repository or downloaded for you, and no generated source: the
lifted C is made on your machine into the gitignored `src/recomp/gen/`.

### The setup script (Windows)

1. Download this repository (the green **Code** button, then **Download ZIP**)
   and unzip it somewhere with 3 GB free.
2. Double-click **`Setup.cmd`** (`-GameDir D:\Games\Shogo` skips the
   question, `-Yes` answers yes to every install).
3. Play with the **`Shogo`** shortcut in that folder.

The script asks before installing anything (Python, `pefile` and `capstone`,
Visual Studio 2022's C++ tools), clones pcrecomp
beside this folder if it isn't there, links your game as `game\`, and
relocates, catalogs, lifts and builds every module, in about 15 minutes. A
rerun skips finished steps; if it stops, it says why, and the details are in
`setup.log`. Building by hand and the command line are in
**[docs/building.md](docs/building.md)**.

There is no Linux or macOS build yet: `setup.sh` says so and exits.

## Status

**v0.1.0-dev, early.** A new game plays into the first mission, Ambush, in the
recompiled code.

| Stage | State |
|---|---|
| Version recompiled | Shogo 2.2 (`Client.exe` stamp `0x36DFF481`, March 1999) |
| Lift | 8 modules, 14,567 functions, 0 errors |
| Host (`build/shogo.exe`, 32-bit, `native32`) | every import bound (dry run: 0 unresolved in all 8 modules) |
| Renderer | `d3d.ren` on the GPU through pcrecomp's `gpu3d/d3d6` (Direct3D 11): 26-28 frames a second in Ambush at 1920x1080 on an RX 6700; `--classic` is Direct3D's RGB software device (5-6 at 640x480) |
| Title, main menu, new game, difficulty | work, driven by `--key` |
| First mission (`01_Ambush`) | loads: the briefing, then in the mech with the HUD, squadmates and radio chatter |
| Playing it (moving, firing) | not tried yet; the pad and keys reach it, a play-through is not done |
| Sound | Miles; runs so far are muted (`+soundenable 0`) |
| Setup.cmd | tested from a fresh clone (2026-11-12): it cloned pcrecomp-lithtech, lifted, built and made the shortcut in 5 minutes; the dry run binds all 8 modules |
| Conformance harness, headless mode | not yet; the dry run is the only automatic check ([docs/testing.md](docs/testing.md)) |

[bringup.md](docs/bringup.md) is the log of each wall and its fix, and
[ROADMAP.md](ROADMAP.md) what comes next.

## What the remaster adds

| | |
|---|---|
| **The 3D on the GPU** | `d3d.ren`'s Direct3D 6 is answered by pcrecomp's `gpu3d/d3d6` on Direct3D 11. In the first mission, on a Radeon RX 6700: 26-28 frames a second at 1920x1080, where Direct3D's RGB software device managed 5-6 at 640x480 |
| **Any resolution** | the engine draws its 3D, HUD and text at the size you pick (`--res WxH`; by default the window's first size); 2560x1080 and 3840x2160 run too |
| **Widescreen** | the engine's field of view widened with the screen's shape (`--classic-fov` for the original); the framing is not the 4:3 one yet ([remaster.md](docs/remaster.md#widescreen)) |
| **The window** | pcrecomp's presenter: resizable, F11 or Alt+Enter for borderless fullscreen, F10 for settings, its size and place remembered in `shogo.ini` |
| **The pad** | an Xbox pad plays with Shogo's default controls (`--no-pad` to turn it off) |
| **No reduced-colour relaunch** | the 16-bit surfaces the renderer needs are made 16-bit directly, on a 32-bit desktop |
| **`--classic`** | the original renderer (the RGB device, 640x480), shown in the same window |

How it works, what the renderer calls, and how it was measured:
**[docs/remaster.md](docs/remaster.md)**.

## Screenshots

Real output of `build\shogo.exe --run ... --shot`, recompiled code throughout.
The same moment of Ambush with the original software renderer (`--classic`,
640x480) and on the GPU with the engine at 640x480:

| | |
|---|---|
| ![--classic](docs/screenshots/remaster-classic.png) | ![GPU](docs/screenshots/remaster-gpu-640.png) |
| ![2560x1080](docs/screenshots/remaster-ultrawide.png) | ![In a window, F10](docs/screenshots/remaster-window.png) |

Before the remaster:

| | |
|---|---|
| ![New game](docs/screenshots/game-menu.png) | ![Difficulty](docs/screenshots/difficulty.png) |
| ![The briefing](docs/screenshots/briefing.png) | ![Ambush](docs/screenshots/ambush.png) |
| ![Ambush, radio chatter](docs/screenshots/ambush-radio.png) | |

## Documentation

- [docs/building.md](docs/building.md): the setup script, step by step, the command line, build options
- [docs/testing.md](docs/testing.md): the dry run and the scripted path into Ambush
- [docs/remaster.md](docs/remaster.md): the GPU renderer, the census of `d3d.ren`, widescreen, the window, the frame rates
- [docs/bringup.md](docs/bringup.md): every wall so far and its fix
- [ROADMAP.md](ROADMAP.md), [CHANGELOG.md](CHANGELOG.md), [CONTRIBUTING.md](CONTRIBUTING.md)

## Contributors

See **[CONTRIBUTORS.md](CONTRIBUTORS.md)** for who did what.

## License

MIT for this repository's own code ([LICENSE](LICENSE)). Shogo and LithTech
are © Monolith Productions; none of their files, and nothing generated from
them, is in this repository ([NOTICE.md](NOTICE.md)).
