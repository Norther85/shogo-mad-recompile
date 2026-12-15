# shogosrv-linux — the Shogo dedicated server, native on Linux

The same lifted ShogoSrv.exe 2.2 as `build/shogosrv.exe`, hosted on pcrecomp's
`runtime/win32hle` (Win32 answered in C on POSIX) instead of `native32`.
No Wine, no emulator, no display, no SDL, no i386 libraries: a plain x86-64
binary. The guest's 4 GB lives in one mapping at `0x100000000000`
(`RECOMP_MEM_BASE`, "based" memory).

Status (2026-12-15, WSL2 Ubuntu 26.04, gcc 15.2):
boots, loads server.dll + OBJECT.LTO + SRES.DLL out of the REZ files, runs the
level rotation from `ShogoSrv.cfg` (`Loaded world: Worlds\Multi\MCA_Spires`,
`Server is running.`), listens on UDP 27888, answers GameSpy queries on UDP
28037 from another host. ~2.5 % of one core idle, 37 MB RSS.
**Not yet verified: a client joining and playing.**

## Build

On Windows, lift the server module set first (see `../CMakeLists.txt`):

```
py -3 tools/rebase.py && py -3 tools/catalog.py ShogoSrv.exe
py -3 run_lift.py ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL --dispatch-suffix _server
```

Then on Linux (only gcc and bash; ~70 s on 6 cores):

```
linux/build.sh [OUT]          # OUT defaults to ~/shogo-linux -> OUT/shogosrv-linux
linux/stage.sh GAME_DIR work/rebased [OUT]
cd OUT && ./shogosrv-linux
```

`stage.sh` makes `OUT/game` a directory of symlinks into your Shogo 2.2
install (so the server's own writes stay on the Linux side), copies this
folder's `ShogoSrv.cfg` in, and copies the six rebased modules to
`OUT/rebased`. `dev.sh` does build + stage + run against this checkout from
WSL.

## Docker

From the folder holding `pcrecomp/` and `shogo-recomp/` (the repository root), after
the server modules are lifted:

```
docker compose -f shogo-recomp/linux/docker-compose.yml up -d --build
docker logs -f shogosrv
```

The image holds only the compiled server; your Shogo folder (`SHOGO_GAME`,
default `shogo-recomp/game`, the link Setup.cmd makes) and `work/rebased` (`SHOGO_REBASED`) are mounted
read-only at `/game` and `/rebased`, and a folder with your own
`ShogoSrv.cfg` can go at `/config`. UDP 27888 (game) and 28037 (GameSpy) are
published. Keep the image to yourself: it is made from the game's code.

ShogoSrv answers a GameSpy query from its game socket (27888), not the
query socket it was asked on; Docker's port publishing drops such replies.
The host sends a reply from the socket that heard the asker
(`[net] answer to ... sent from the socket it asked`);
`SHOGO_QUERY_ORIGINAL_PORT=1` turns that off. `HLE_NETTRACE=1` logs every
datagram with its local port.

## Configure

`ShogoSrv.cfg` is ShogoSrv's own settings file (what the Server Wizard saves).
The server runs with `-go`, which skips the wizard **only if** the saved
settings are usable — most importantly `"ServiceName" "Internet TCP/IP"`
must match the service list exactly. Keys:

| Key | Meaning |
|---|---|
| `ServerName` | shown in server browsers |
| `ServiceName` | must be `Internet TCP/IP` |
| `Port` | UDP port (0 = 27888) |
| `GameType` / `EndType` / `EndFrags` / `EndTime` | deathmatch, end condition |
| `MaxPlayers` | up to 16 |
| `NumLevels`, `Level0..N` | rotation, e.g. `Worlds\Multi\MCA_Spires` |
| `NumRezFiles`, `RezFile0..N` | extra custom rez files |
| `UseGameSpy` | 1: answer GameSpy `\status\` queries on port+149 (28037) |
| `ServerReg` | web registration (WININET is answered as offline here) |
| `DashGoInfo` | 1: don't show the "use -go" tip |
| `TractorBeam`, `DoubleJump`, `RammingDamage`, `RunSpeed`, `MissileSpeed`, `RespawnScale`, `HealScale`, `WorldTimeSpeed` | game options (see ShogoSrv.txt) |

Multiplayer worlds in the 2.2 data: `MCA_Spires, MCA_Avernus, MCA_Entrance,
MCA_Maritropa1..3, OF_Sec1, OF_Ikari, OF_Comm2, OF_Research, OF_Lost_Cat,
OF_NizCorpses` (SHOGO.REZ) and `MCA_Zero, MCA_12Floz, MCA_Shinara,
MCA_MadSkills, OF_Night, OF_Quaker, OF_Thermal, OF_Midnight, OF_MadSkillz,
OF_Underground` (SHOGOP2.REZ).

The console's output (the list box and edit control of ShogoSrv's window) is
mirrored to stdout as `[edit] …` / `[list] …` lines.

## Options

```
shogosrv-linux [--game DIR] [--rebased DIR] [--root DIR] [--reg FILE] [--dry-run] [-v] [--trace]
               [-- ShogoSrv arguments, e.g. -config other.cfg -emptyexit]
```

`--trace` logs every import call (win32hle); `HLE_FILETRACE=1` logs file
opens; `trace_tail.sh MARKER SECS` shows the calls after a log line.

## What the host adds over win32hle

* the six modules at the bases `tools/rebase.py` gave them, DllMains in
  import order; a rez DLL's temp copy is matched to its lifted module by PE
  timestamp (as on Windows);
* GetProcAddress into those modules; DirectPlay as "none" (LithTech then uses
  its own winsock TCP/IP driver); WININET as offline; MessageBoxA to the log;
* a headless message pump (win32hle ends `GetMessage` loops without one);
* `hle_shogo_extra.c`: ~75 imports win32hle lacks (MFC housekeeping: window
  properties, scroll bars, mapping modes, BSTR helpers, `accept`) — upstream
  candidates;
* `sdlstub/`: gdidc.c's TrueType calls compiled against an always-absent
  SDL_ttf, so the server links no SDL.

## Known gaps

* Guest C++ exceptions are not dispatched (win32hle: `RaiseException` ends
  the run). None seen in server runs so far.
* 13 imports remain self-naming stubs (printers, drag-and-drop, color picker,
  OLE storage on ILockBytes): a call stops the run naming it.
* No stdin console yet (ShogoSrv's "Say"/console-command box).
* Don't distribute the binary: it contains code lifted from the game.
