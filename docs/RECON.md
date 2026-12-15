# Shogo: Mobile Armor Division — Recon Report

**Date:** 2026-12-04 · **Source media:** `archive/SHOGO.iso` (663,007,232 bytes, US CD) ·
**Extracted to:** `disc/` (628.6 MB, 1,870 files) · **Verdict: GREEN LIGHT** (see bottom)

All PE data produced by `tools/recon_pe.py` (pefile). SHA-256 values identify this exact disc edition.

## 1. Version status — the one open item

| Evidence | Finding |
|---|---|
| `disc/Game/Readme.txt` | "Shogo: Mobile Armor Division **Version 1.0** Readme" |
| `disc/Game/ShogoP.rez` | RezMgr archive, one TXT entry: `Shogo\1.0\...PATCH` marker |
| PE timestamps | All engine modules built **13–16 Sep 1998** |
| 2.2 build stamp `0x36DFF481` (Mar 1999) | **Absent** from every module |

This is the **original v1.0 US CD**. The ready-made recompilation base
([sp00nznet/shogo-recomp](https://github.com/sp00nznet/shogo-recomp)) targets
**Shogo 2.2** (patch `shogo_2214_full.zip`, `Client.exe` stamp `0x36DFF481`).
**Task #1 is to obtain and apply the 2.2 full patch.** Archive.org has the game CD
(`shogo-mobile-armor-division`) but no patch item found yet — search hints in TASKS.md.

## 2. Module map (all: PE32 x86 `0x014c`, MSVC linker 5.10, GUI subsystem, **not packed**, entropy ≤ 6.7, no overlay)

### Engine core — recompilation targets
| Module | Size | SHA-256 (first 16) | Key imports | Exports |
|---|---|---|---|---|
| `Game/Client.exe` | 557,568 | `129b5f625ebcc2ce` | WSOCK32 (14), DPLAYX (ord 1,2,4), DINPUT, smackw32, WINMM, ole32 | — |
| `Game/server.dll` | 311,808 | `e1f7aa9b7694f986` | WSOCK32 (14), DPLAYX, ole32, USER32 (dialogs) | `CreateServer`, `DeleteServer` |
| `Game/d3d.ren` | 309,248 | `8032261d71defe63` | DDRAW (DirectDrawCreate/Enumerate) — D3D via COM QueryInterface | `RenderDLLSetup`, `GetSupportedModes`, `FreeModeList` |
| `Game/soft.ren` | 239,616 | `e7871db197938598` | DDRAW (blits) | same 3 as d3d.ren |

### Sound & music chain (plugin model: `*DLLSetup` exports)
| Module | Role | Notes |
|---|---|---|
| `Game/SoftSnd.dll` | `SoundDLLSetup` → DSOUND ord#1 (DirectSoundCreate) | digital SFX output |
| `Game/AM18.dll` | AudioMan 1.8 (VC4.2, 1997), **106 exports** | mixer, ACM codecs, waveIn/Out |
| `Game/ima.dll` | `MusicDLLSetup` → IMUSIC25 + MSYNTH25 | music ("IMA" system per readme) |
| `Game/cdaudio.dll` | `MusicDLLSetup` → MCI (`mciSendCommandA`), aux volume | **red-book CD music** |
| `Game/IMRT1625/IMRT25/IMRT3225.DLL`, `IMUSIC25.DLL`, `MSynth25.dll` | IMA drivers (16/25/32-bit variants) | loaded dynamically |

### Video
| Module | Role |
|---|---|
| `Game/Smackw32.dll` | RAD Smacker (Watcom-built, 1997), 39 exports (`_SmackOpen`…) — decodes `Movies/intro.smk`, `logo.smk` |

### Launcher & multiplayer server
| Module | Role | Notes |
|---|---|---|
| `Game/Shogo.exe` | 787,456 B — MFC launcher/config UI | palette APIs (8-bit era) |
| `Game/Launch.dll` | `GetLithTechCommandLine` | launcher support |
| `Game/ShogoSrv.exe` | 264,192 B — **dedicated multiplayer server** (MFC console GUI) | WININET (web/master-server?), OLE heavy; netcode lives in `server.dll` |

### Data
| File | Size | Format |
|---|---|---|
| `Data/SHOGO.REZ` | 249,426,713 | RezMgr v1 ("Copyright (C) 1995 MONOLITH INC.") |
| `Game/SOUND.REZ` | 141,739,792 | RezMgr v1 |
| `Game/ShogoP.rez` | 217 | RezMgr v1 — `Shogo\1.0` + `PATCH` TXT marker |
| `Movies/*.smk` | — | Smacker video |
| `3DFX/` | — | Glide 2.x/3.x + d3d wrappers for Voodoo 1/2 |
| `GameSpy/` | — | `GSpy203.EXE` (GameSpy 3D client), `GL3D0902.exe` |
| `Redist/DirectX6/` | — | DX6 redistributable |

## 3. Architecture conclusions

1. **Clean recomp candidates.** No packer/DRM on any engine module; classic
   relocatable DLLs (`.reloc` present, base `0x10000000`); small import surface
   (kernel32/user32/gdi32 + wsock32 + dplayx + dinput + ddaw + dsound + winmm).
2. **Renderer is a 3-export plug-in.** `RenderDLLSetup/GetSupportedModes/FreeModeList`
   is a tiny interface — macOS strategy: *replace* `d3d.ren`/`soft.ren` with a modern
   Vulkan/Metal module instead of translating D3D6 (interface already RE'd by
   [Five-Damned-Dollarz/LithTech-1-Renderer](https://github.com/Five-Damned-Dollarz/LithTech-1-Renderer)).
3. **Multiplayer path is well-bounded.** `ShogoSrv.exe` (headless-capable server host)
   + `server.dll` (`CreateServer/DeleteServer`, raw winsock + DirectPlay) + Client.exe
   netcode. GameSpy on the disc = dead master servers → direct-IP/LAN works first,
   lobby reimplementation is the "bring to life" slice.
4. **Two music sources:** IMA/MIDI-style (`ima.dll`) and red-book CD audio
   (`cdaudio.dll`) — the CD check ("The Shogo CD must be in your CD-ROM drive")
   likely also gates music; mechanism to be located during bring-up.
5. **Shogo.exe is optional** — the launcher; shogo-recomp runs Client.exe directly.

## 4. Green light

**GREEN** — the disc is exactly the kind of target static recompilation handles:
unpacked MSVC PE32, modular architecture (lift per module — same pattern as
nfsu2-recompiled's `server.dll` second-module work), small API surface, and an
existing proven base (shogo-recomp reaches mission 01 on 2.2). The single
condition: **obtain the 2.2 patch** (Task 1), or explicitly accept the harder
v1.0 greenfield path with the pcrecomp pipeline.

Risk register: CD check bypass · 8-bit palette paths in launcher/soft.ren ·
DirectPlay + dual network stack semantics · red-book music without a disc ·
version-specific addresses (per-build catalogs, cf. nfsu2 per-build hook tables).
