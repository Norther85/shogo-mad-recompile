# Project Prompt — Shogo: Mobile Armor Division static recompilation (Windows + macOS)

Paste this into a fresh session to continue the project. Adjust `[ ]` items as facts change.

---

Static recompilation of **Shogo: Mobile Armor Division** (LithTech 1.0, Monolith 1998)
to portable C, targeting **Windows (x86-32 host)** and **macOS (ARM64, Apple Silicon)**.
I own the game. Workspace: `<workspace>` —
`disc/` = untouched v1.0 US CD extraction, `game/` = working 2.2 install, `tools/` =
analysis scripts, `RECON.md`/`TASKS.md` = current facts and roadmap. Ship no game
code or assets; tooling and shims only (MIT).

## Baseline (verified 2026-12-04, see RECON.md)
- Disc is **v1.0** (Sep 1998 stamps). Target build is **2.2** (Client.exe build
  stamp `0x36DFF481`, Mar 1999) per sp00nznet/shogo-recomp. Per-build address
  catalogs are required if multiple versions are supported (cf. nfsu2 per-build hooks).
- Engine modules (all clean PE32, MSVC 5.10, relocatable, not packed):
  `Client.exe` (netcode: wsock32 + dplayx ord 1,2,4; dinput; smackw32),
  `server.dll` (`CreateServer`/`DeleteServer`, wsock32 + dplayx),
  `d3d.ren` / `soft.ren` (exports: `RenderDLLSetup`, `GetSupportedModes`,
  `FreeModeList`; D3D via DirectDraw COM, software blits via DDRAW),
  sound chain `SoftSnd.dll` (DSOUND) / `AM18.dll` (AudioMan 1.8) / `ima.dll` →
  IMUSIC25+MSYNTH25 / `cdaudio.dll` (MCI red-book) / Smacker `Smackw32.dll`,
  launcher `Shogo.exe` + `Launch.dll`, **dedicated server `ShogoSrv.exe`**.
  Data: `Data/SHOGO.REZ`, `Game/SOUND.REZ` (Monolith RezMgr v1), `Movies/*.smk`.
- CD check exists ("CD must be in drive"); mechanism unknown — locate and resolve
  minimally & documented. Red-book music depends on the disc too.

## Toolchain
- Base: **sp00nznet/shogo-recomp** (pcrecomp `pcrecomp-lithtech` branch) — already
  lifts all 8 modules of 2.2 and reaches mission 01. Prefer contributing to/over
  this base over starting clean. For greenfield module work use pcrecomp
  (sp00nznet/pcrecomp @ 35548b8) + the 11 lift patches from
  codepdbh/nfsu2-recompiled (`patches/pcrecomp/`): simd32, lazy flags, x87 env,
  backedge yields, icall hooks, signed conditions, per-thread XMM/MXCSR.
- REA/Ghidra: recon and mismatch debugging only (exports/imports maps, CD-check
  hunt, master-server protocol, difftest root-cause). `tools/recon_pe.py` for quick PE facts.

## Phases (evidence-gated; full list in TASKS.md)
P0 Version & baseline: obtain 2.2 patch → verify stamp → shogo-recomp Setup.cmd
   → dry run "0 unresolved" → title/menus/mission 01 baseline logs.
P1 Windows gameplay: verify move/fire/AI end-to-end; difftest vs original exe
   (Unicorn; hybrid native-range bisection for mismatches); CD-check resolution.
P2 Audio: DirectSound SFX, IMA + red-book music (extract tracks to files for
   disc-less runs), Smacker FMV (reuse original DLL on Win x86; ffmpeg elsewhere).
P3 **Multiplayer revival**: lift `ShogoSrv.exe`; net shims (wsock32 14 fns,
   dplayx ordinals); dedicated server + clients over TCP/IP LAN; document the
   WININET/master-server protocol in ShogoSrv; ship direct-IP first, then a small
   master-server reimplementation. Test 2–8 players, join/leave, map change.
P4 **macOS ARM64**: guest memory model (32-bit pointers) + Win32 HLE (pcrecomp
   win32hle base, nfsu2 Android port as reference). Prove HLE with headless
   `ShogoSrv` first. Graphics = **new renderer module** implementing the 3-export
   RenderDLLSetup interface in Vulkan/MoltenVK or Metal (spec:
   Five-Damned-Dollarz/LithTech-1-Renderer) — do NOT translate D3D6. Audio via
   CoreAudio/miniaudio; Smacker via ffmpeg. Then full game.
P5 Polish: JD-Fix-class QoL (unlocked FPS with real-time logic, raw mouse, Hor+),
   perf, release hygiene.

## Bug-class watchlist (from nfsu2-recompiled bring-up)
lazy x86 flags (signed 16-bit tests; MSVC miscompile risk) · x87 TOP/`fnstsw` ·
`fnstenv`/`fldenv` · per-thread XMM/MXCSR/flags across guest thread switches and
callbacks · spin-wait starvation under the machine lock (emit backedge yields) ·
multimedia-timer pacing (`timeSetEvent`) · C++ EH/SEH dispatch to guest handlers ·
8-bit palette realisation (soft.ren, launcher) · per-build address tables ·
DirectPlay semantics · CD/marker checks.

## Constraints
Windows and macOS only. Original game data supplied by me at runtime; nothing
copyrighted in the repo (including REZ contents and generated C — gitignore it,
as nfsu2-recompiled does). Prefer evidence over assumption: every milestone
marked done must cite a log, difftest result, or screenshot.
