# Building and the command line

`Setup.cmd` does all of this for you. This is what it does, by hand, and the
rest of the details.

## The setup script

`Setup.cmd` (`tools/setup.ps1`) checks for Python 3.10+, the `pefile` and
`capstone` packages, the pcrecomp toolkit and Visual Studio 2022 with the C++
x86 tools, and **asks** before installing any of them (`-Yes` installs without
asking). The toolkit is `..\pcrecomp`, cloned if missing (`PCRECOMP` points
elsewhere); setup refuses a checkout without the DirectInput `HINSTANCE` shim or `gpu3d/d3d6` (pcrecomp #235). It looks for Shogo
in the usual install folders or asks (`-GameDir DIR`), links it as `game\`,
relocates the modules, catalogs, lifts and builds `build\shogo.exe`, and
leaves a `Shogo` shortcut. A rerun skips finished steps; the details are in
`setup.log`.

There is no Linux or macOS build: `native32` is MSVC x86 inline assembly, and
`setup.sh` says so and exits.

## Step by step

Prerequisites: Windows 10/11, **Python 3.10+** (`py -3 --version`), **git**,
**Visual Studio 2022** (or its Build Tools) with *Desktop development with
C++*, and pcrecomp cloned **beside** this repository as `pcrecomp`:

```
some-folder\
  pcrecomp\        <- git clone https://github.com/sp00nznet/pcrecomp
  shogo\           <- this repository
```

1. Python packages:
   ```
   py -3 -m pip install --user pefile capstone
   ```
2. Point `game` at your 2.2 folder:
   ```
   mklink /J game D:\Games\Shogo
   ```
3. Relocate the modules (the game DLLs come out of `SHOGOP3.REZ`):
   ```
   py -3 tools\rebase.py
   ```
   Expected, at the end: `soft.ren     0x10700000-0x1076b000`.
4. The function catalog, all 8 modules in parallel:
   ```
   py -3 tools\catalog.py
   ```
   Each module's log is `work\<module>.catalog.log`; `Client.exe`'s ends
   `[*] Functions: 3335  (thunks=5, leaves=935)`.
5. Recompile to C, then build (MSVC's 64-bit-hosted x86 compiler, CMake and
   Ninja; all three come with the C++ workload):
   ```
   py -3 run_lift.py
   build.cmd
   ```
6. Check it without opening a window:
   ```
   build\shogo.exe
   ```
   Expected: eight `[bind] ... 0 unresolved` lines, then
   `(dry run: mapped and bound; --run enters 0x00467ED0)`.
7. Play: `build\shogo.exe --run`.

The usual trip-ups: `python` opening the Microsoft Store (Windows' alias
placeholder; use `py -3`, or turn the alias off in *Settings > Apps > Advanced
app settings > App execution aliases*); a freshly installed Python not on
`PATH` until you open a new window; and a pcrecomp older than the
DirectInput `HINSTANCE` shim (DirectInput then fails and the engine quits at once).

## The command line

```
build\shogo.exe --run
build\shogo.exe --run --headless --fps --key 0x20@20 --key 0x0D@27 --key 0x0D@33 --key 0x0D@39 ^
    --key 0x0D@45 --key 0x0D@55 --key 0x20@75 --key 0x20@95 --shot 112 ambush.bmp
```

The second line is the scripted path into the first mission: Space, Enter five
times (single player, new game, normal, past the two intro captions), Space
past the briefing.

| Flag | |
|---|---|
| `--run` | enter the game (without it: map, bind and stop) |
| `--game DIR` | the game folder (default `game`) |
| `--rebased DIR` | the relocated modules (default `work\rebased`) |
| `--key VK@S` | press a virtual key S seconds in (DirectInput and `WM_KEYDOWN`) |
| `--shot S FILE.bmp` | save the renderer's back buffer at S seconds (up to 8) |
| `--watchdog S` | stop after S seconds and say where every thread was |
| `--trace-at S` | one second of the native-call trace at S seconds |
| `--native-trace`, `--callbacks` | one line per call into Windows, or back from it |
| `--classic` | the original renderer: Direct3D's RGB software device at 640x480 (shown through gpu3d) |
| `--res WxH` | the size the engine draws at (default: the monitor's; headless 1920x1080; `--classic` 640x480) |
| `--classic-fov` | the game's own field of view (Vert-) instead of Hor+ on a wide screen |
| `--msaa N` | the 3D's samples a pixel (default 4) |
| `--headless` | on a desktop of its own that is never shown; the picture offscreen at `--res`, `--key` presses synthetic |
| `--fps` | the frame rate every 5 s, with what d3d6 did a frame |
| `--census`, `--census-frame S` | count what the renderer asks of Direct3D ([remaster.md](remaster.md)) |
| `--profile S` | where the main thread's time goes, from S seconds for 5 |
| `--fov-ab S FILE` | the same moment with Hor+ and with the game's own field of view |
| `--fullscreen`, `--windowed`, `--vsync 0\|1`, `--no-pad` | the window (F10 settings, F11 fullscreen) |
| `-- ...` | everything after goes to the engine as console variables |

The host passes the engine `+windowed 1 +RGBRast 1 +screenwidth W +screenheight H`
(and `+soundenable 0` when `PCRECOMP_MUTE` is set) ahead of your own engine
arguments, which win. The 3D goes to the GPU through pcrecomp's `gpu3d/d3d6`
([remaster.md](remaster.md)).

## Build options

`PCRECOMP` (Python) and `-DPCRECOMP=` (CMake, through
`set CMAKE_ARGS=...` for `build.cmd`) point at a toolkit checkout other than
`..\pcrecomp`; the lifter and the runtime must come from the same tree.
The generated C is compiled at `/Od` (`-DPCRECOMP_GEN_OPT=ON` for `/O2`, which takes about 25 minutes more). On the farm: `netlab build shogo-recomp`. What the game needed, in the order it
turned up, is [docs/bringup.md](docs/bringup.md).

