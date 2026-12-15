# Shogo: Mobile Armor Division — static recompilation

Shogo: Mobile Armor Division (Monolith, 1998, LithTech 1.0), version 2.2,
**statically recompiled to C**. This covers the Windows game and a dedicated
server that runs natively on Linux and in Docker.

This repository is the working state of
[sp00nznet/shogo-recomp](https://github.com/sp00nznet/shogo-recomp) (at
`fc83c5d`) and its toolkit [sp00nznet/pcrecomp](https://github.com/sp00nznet/pcrecomp)
(at `c15bbe6`), plus the fixes and additions listed below. Both are MIT; their
`LICENSE` and `NOTICE` files are kept in `shogo-recomp/` and `pcrecomp/`.

> **No game files are included, and none are downloaded for you.** You need your
> own copy of Shogo. The recompiled C is generated on your machine from your
> copy, and it stays on your machine: it is gitignored, like the game itself.

| Main menu | In game |
|---|---|
| ![Main menu of the recompiled game](screenshots/1.png) | ![Gameplay in the recompiled game](screenshots/2.png) |

## What works

| | Status |
|---|---|
| Windows game (`shogo.exe`) | Menus, single player (tested into mission 2), death screen, quick save/load, sound and IMA music, widescreen on the GPU |
| Linux dedicated server (`shogosrv-linux`) | Boots, runs the level rotation, answers server-list (GameSpy) queries |
| Server in Docker | Runs; the Windows game **joined and played** on it |
| macOS (Apple Silicon) | Not started (see [docs/PROGRESS.md](docs/PROGRESS.md), Phase 4) |

### Added here (on top of upstream)

- **No sound:** Windows keeps a volume, mute and left/right channel volume for
  each program. `shogo.exe` had been left silent at the channel level, which the
  Volume mixer does not show. The game now repairs a fully silenced session at
  startup.
- **Crash in the menu:** the 1997 IMA music engine (IMUSIC25, IMRT25, MSynth25,
  AM18) races its own threads on multi-core CPUs. Its threads and timer
  callbacks are now kept on one CPU core.
- **Crash after minimizing:** a bug in the original renderer (`d3d.ren`). After a
  restart it forgets to regrow three vertex buffers and draws through NULL.
  Fixed by resetting the size it forgets.
- **Crash on level unload** (after death or a reload): an empty entry in the
  client object table. It is dropped before the cleanup runs; the cause is
  still being looked for.
- **Crash reports:** native faults are left to their own handlers, unhandled
  ones are caught, and reports show the source line and thread.
- **Linux server:** `shogo-recomp/linux/` has the host on pcrecomp's `win32hle`,
  build and stage scripts, and a Docker image with compose file. The server
  answers queries from the port it was asked on, which Docker needs.
- **Tools:** `tools/audio_meter.c` (per-app audio levels) and
  `tools/audio_where.c` (records what actually reaches the output device).

Details, evidence and open items: [docs/PROGRESS.md](docs/PROGRESS.md).

## Layout

```
pcrecomp/        the recompiler toolkit and runtimes (native32 for Windows, win32hle for Linux)
shogo-recomp/    the Shogo project: lifting scripts, the Windows host, linux/ for the server
docs/            PROGRESS.md (what was done, with evidence), RECON.md (binary facts)
```

Keep the two folders side by side: the build looks for `..\pcrecomp`.

---

## 1. The game files you need

You need the **US CD of Shogo** (the disc, or an ISO image of it) and the
**2.2 patch**.

1. **From the CD or ISO.** On Windows 10/11, double-click the `.iso` to mount it
   as a drive. Make one folder, for example `D:\Games\Shogo`, and copy into it:
   - **everything in the disc's `Game\` folder**, and
   - **`Data\SHOGO.REZ`** from the disc, into the same folder (next to
     `Client.exe`, not in a `Data` subfolder).
   - **`Movies\logo.smk` and `Movies\intro.smk`** from the disc, also straight
     into that folder (not in a `Movies` subfolder). They are the Monolith logo
     and the intro video that play at startup. Without them the game silently
     skips both and starts at the main menu. The original game would have found
     them on the CD drive instead; it looks in the game folder first.

   No installer has to run. An already-installed copy of the game works too.
2. **The 2.2 patch.** Download `shogo_2214_full.zip`. It is on archive.org, in
   the `cd-gaming-16` collection under `Patches/shogomad/`. Unzip it **over**
   that folder and overwrite files when asked.
3. **Check it.** The folder must now contain **`Client.exe`** and
   **`SHOGOP3.REZ`**. It should also have `SHOGO.REZ`, `SOUND.REZ`,
   `ShogoP.rez`, `SHOGOP2.REZ`, `SHOGOP4.REZ`, `ShogoSrv.exe`, `server.dll`,
   `d3d.ren`, `soft.ren`, `ima.dll`, `IMUSIC25.DLL`, `MSynth25.dll`, `AM18.dll`
   and `mss32.dll`, plus `Smackw32.dll`, `logo.smk` and `intro.smk` for the
   videos.
4. *Optional:* the community ShogoFix package replaces `AM18.dll` with a fixed
   build. Everything above was tested with that replacement; the original
   `AM18.dll` has not been tested here.

CD music (the red-book audio tracks) is not supported. The game's own IMA
music works.

## 2. Build the Windows game

You need Windows 10/11 and about 3 GB of free space. Setup installs whatever
is missing, but only after asking:
- **Python 3.10+** with `pefile` and `capstone`;
- **Visual Studio 2022** or its free *Build Tools*, with the
  *Desktop development with C++* workload (it includes CMake and Ninja);
- **git** is optional; `pcrecomp` is already here.

**The easy way.** Double-click `shogo-recomp\Setup.cmd`, or run:

```powershell
shogo-recomp\Setup.cmd -GameDir "D:\Games\Shogo"
```

It links your game folder as `shogo-recomp\game`, relocates the game's modules,
builds the function catalog, recompiles everything to C and builds
`shogo-recomp\build\shogo.exe`. That takes about 15 minutes. It also leaves a
**Shogo** shortcut. A rerun skips finished steps; the log is
`shogo-recomp\setup.log`.

**By hand** (the same steps), from `shogo-recomp\`:

```powershell
py -3 -m pip install --user pefile capstone
```

```powershell
cmd /c mklink /J game "D:\Games\Shogo"
```

```powershell
py -3 tools\rebase.py; py -3 tools\catalog.py; py -3 run_lift.py
```

```powershell
.\build.cmd --target shogo
```

More detail and the command line: [shogo-recomp/docs/building.md](shogo-recomp/docs/building.md).

## 3. Play

From `shogo-recomp\`:

```powershell
.\build\shogo.exe --run
```

Or use the **Shogo** shortcut. In game, **F10** opens the window settings and
**F11** toggles fullscreen. Saves go to the game folder's `Save\`.

To keep a log (useful if something breaks):

```powershell
.\build\shogo.exe --run 2>&1 | Tee-Object -FilePath play.txt
```

If the game crashes, the report is at the end of that log and in
`shogo_crash.log`, with the recompiled source line and the thread.

## 4. Dedicated server

The server's module set is recompiled separately. From `shogo-recomp\`, after
section 2:

```powershell
py -3 tools\catalog.py ShogoSrv.exe
```

```powershell
py -3 run_lift.py ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO SRES.DLL --dispatch-suffix _server
```

Then choose where it runs.

**Docker** (Docker Desktop on Windows, or Docker on Linux), from the
repository root:

```powershell
docker compose -f shogo-recomp/linux/docker-compose.yml up -d --build
```

```powershell
docker logs -f shogosrv
```

The image contains only the compiled server. Your game folder and
`shogo-recomp\work\rebased` are mounted into it read-only. To use other
locations, set `SHOGO_GAME` and `SHOGO_REBASED`. The image is built from the
game's code, so keep it private: do not push it to a public registry.

**Linux without Docker** (gcc and bash only): copy the repository, together
with your game folder and `shogo-recomp/work/rebased`, then run:

```
shogo-recomp/linux/build.sh ~/shogo-linux
shogo-recomp/linux/stage.sh /path/to/Shogo shogo-recomp/work/rebased ~/shogo-linux
cd ~/shogo-linux && ./shogosrv-linux
```

**Windows:** `.\build.cmd --target shogosrv` builds `build\shogosrv.exe`.

**Ports:** UDP **27888** (game) and UDP **28037** (server list / GameSpy
queries). Open both in your firewall or router for Internet play. In game, go
to **Multiplayer → TCP/IP** and join the server's IP.

**Settings:** `shogo-recomp/linux/ShogoSrv.cfg` holds the name, player limit,
level rotation, game options and more. The keys are explained in
[shogo-recomp/linux/README.md](shogo-recomp/linux/README.md). For Docker,
mount a folder with your own `ShogoSrv.cfg` at `/config` (see the commented
line in the compose file).

## 5. Switches for debugging

Environment variables for `shogo.exe`:

| Variable | Effect |
|---|---|
| `SHOGO_MUSIC_ANYCORE=1` | Turn off the one-core fix for the music engine |
| `SHOGO_OBJTAB=1` | Check the client object table every frame and report empty entries |
| `SHOGO_OBJTAB_SELFTEST=1` | Test the level-unload guard against the engine's own table code, then exit |
| `NATIVE32_TRACE_DLL=ima.dll` | Log every call the game makes into one native DLL |
| `NATIVE32_LOG_THREADS=1` | Log the threads the game creates |

For the Linux server: `HLE_NETTRACE=1` logs every datagram with its local port,
and `SHOGO_QUERY_ORIGINAL_PORT=1` answers queries from the game port, as the
original does.

Audio checks (build them with `tools\cl32.bat`, see the top of each file):
- `tools\audio_meter.exe 10`: each program's level, volume and mute;
- `tools\audio_where.exe 10 out.wav`: what reaches the output device, plus
  each program's channel volumes.

## Credits and licence

- Recompilation project and toolkit: **sp00nz**
  ([shogo-recomp](https://github.com/sp00nznet/shogo-recomp),
  [pcrecomp](https://github.com/sp00nznet/pcrecomp)), MIT. See
  `shogo-recomp/NOTICE.md`, `pcrecomp/NOTICE` and `pcrecomp/LICENSES/`.
- The additions in this repository are under the same MIT licence.
- Shogo: Mobile Armor Division is © Monolith Productions. This repository
  contains none of its code or data.
