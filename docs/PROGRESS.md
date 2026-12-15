# Shogo Rebuild — Task List

Phased, evidence-gated (nfsu2-recompiled style: only mark done with a log/screenshot/commit).
Workspace: `<workspace>` (disc v1.0 extracted to `disc/`, see RECON.md).

## Phase 0 — Version & baseline
- [x] **T1 Obtain Shogo 2.2 full patch** — DONE 2026-12-04: `shogo_2214_full.zip`
      (user-supplied; originally from CD Gaming 16 magazine disc, archive.org
      `cd-gaming-16`, `Patches/shogomad/`). `patch/Client.exe` verified: 582,144 B,
      PE timestamp `0x36DFF481` (1999-03-05), stamp present, sha256 `91e04691…`.
- [x] T2 Build `game/` install — DONE 2026-12-04: `disc/Game/*` + `disc/Data/SHOGO.REZ`
      (flat) + `patch/*` overlaid (read-only CD attrs chmod'd). 364 files;
      Client.exe 2.2 + `SHOGOP3.REZ` + `SOUND.REZ` + Miles (`mss32.dll`) in place.
      v1.0 disc kept untouched in `disc/`.
- [x] T3 Run shogo-recomp `Setup.cmd` — DONE 2026-12-04: 8 modules lifted (18,220
      dispatch functions), `build/shogo.exe` links, dry run = **8× "0 unresolved"**
      (pass condition met). Three host fixes made (in `upstream/shogo-recomp`):
      1. **DPLAYX shims** (`host.c`): Win11's `dplayx.dll` stub blocks LoadLibrary
         for minutes on first use and lacks ordinals 2/4 — all 3 game imports
         (DirectPlayCreate/EnumerateA/LobbyCreateA, arities 3/2/5 from call-site
         analysis, `tools/dplay_xrefs.py`) now shimmed; DLL never loads.
      2. **Key targeting** (`host.c`): `--key` posts went to
         `UAC_InputIndicatorOverlayWnd` (any-visible-window match); now
         `FindWindowA("LithTech")` first. Fixed — keys reach the menus.
      3. Crash reporter resolves host shim VAs to names.
- [x] T4 Baseline run — DONE 2026-12-04: title → menus → new game → difficulty →
      intros → briefing → **mission 01 Ambush in-game** (mech HUD, energy/armor,
      ammo, squad radio). Evidence: `upstream/shogo-recomp/ambush.png`
      (1920×1080, RTX 5070). Matches upstream's best documented state.
- [x] **T4a Intermittent memory corruption — RESOLVED 2026-12-04.** Root cause:
      the function catalog **missed one function** — `d3d.ren 0x10101000` (tiny
      thiscall setter, `ret 4`, at .text start; only alias starts 0x10101002/03/10
      were found). Calls to it soft-failed (`ICALL: unresolved VA → eax=0`), the
      zero flowed into the renderer's object pointers (`this+0x140` → global
      0x101453DC), producing NULL calls, wild reads of 0xFF2E3850 (deterministic
      — same garbage data re-read) and intermittent heap corruption. Fix:
      `tools/catalog.py` now merges `work/<module>.manual-seeds.json` into the
      disasm32 seeds (durable); `work/d3d.ren.manual-seeds.json` seeds
      0x10101000 + 0x10101020. Re-lift = 18,221 functions (+1), 0 errors.
      Post-fix: **0 unresolved icalls, 0 crashes** in the full scripted run.
      Tools added along the way: `native32_shim_name_by_va()` (pcrecomp) for
      named icall rings, one-shot `[shimtab]` dump, DPLAYX shims, key targeting
      fix, `tools/test_dlls.c` (32-bit DLL-load probe), `tools/dplay_xrefs.py`.
- [ ] **T4b Windowed-mode intermittent corruption (open).** Post-T4a, headless
      scripted runs are stable (120 s+); **windowed runs crash intermittently**
      (min 5 s, max 80 s+): heap corruption `0xC0000374` in Client.exe
      sub_0045DB10 (audio thread critsec/Sleep loop) or `execute of 0x00000000`
      in d3d.ren sub_10116A50 (window loop). Function-pointer fields in the
      guest arena (VirtualQuery: `0x60000000`, ~100 MB MEM_PRIVATE — the guest
      heap) get called as code (call targets = arena addresses, `0x60044xxx`
      cluster). Ruled out: FOV remapper (guard added; `--classic-fov` also
      crashes — first survival was luck), sound (muted windowed also crashes),
      GPU layer (`--classic` also crashed pre-fix; retest needed post-fix).
      Suspected class: native32 guest-thread/callback race (machine lock /
      bridge re-entry — cf. nfsu2 patches 0005/0008/0011). Next: retest
      `--classic` post-fix matrix, thread-stress bisect (disable audio thread
      entirely), inspect sub_0045DB10's globals 0x47B13C/0x47B140/0x47B15C fill
      path, consider native32 machine-lock instrumentation.
      Workaround meanwhile: game IS playable windowed with occasional crashes.
      Narrowed 2026-12-04: the audio globals are only *called* in lifted code
      (`call [0x47B13C/40/5C]` ×10 in Client) — never written there; they are
      filled by the native sound module's SoundDLLSetup table contract. A NULL
      entry via RECOMP_ICALL soft-fails (eax=0, no crash), so `execute of 0` is
      NOT a lifted table call: it is **native code jumping to a NULL guest
      callback** (Miles pump `_AIL_sample_buffer_ready` → stream callback →
      bridge) = a callback-registration race at sound init. Next: log the
      native32 bridge/GetProcAddress callback registrations, verify bridge
      thunk coverage, consider a NULL-guard in the bridge dispatch.
      **Class A FIXED 2026-12-04 (NULL callbacks):** mss32's timer/mixer
      threads call per-object callbacks (`call [esi+disp]`) on samples the
      game allocates but never `_AIL_init_sample`'s (census: 8+ allocates,
      1 init) — the fields stay NULL and Miles calls them anyway. Crashes
      returned to `mss32+0xECFC/E9CE/EDB2` (native stack walk proved it).
      Fix in `host.c` crash path: byte-pattern table of those call sites with
      each site's stdcall pop count (0x118→20, 0x218→48, 0x258→20) soft-returns
      0 (the sites ignore the result) — 284k+ calls/run handled cleanly.
      Also added: native stack walk + `faulting jump returns to` in the crash
      report, a generic `_AIL_*` interposer (`tools/gen_ail_list.py` +
      `ail_funcs.inc`, first-8-calls logging), NULL-callback registration
      stubs. **Class B OPEN (object corruption):** a 4th site
      (`mss32+0xE09A`, COM `call [ecx+0x48]` on `[esi+0xdc]`) executed ASCII
      data ("SUCK") as code — the object's vtable pointer is clobbered with
      text bytes. Different class from A: fields get *garbage*, not NULL.
      Next for B: catch the clobber (data watchpoint via PAGE_NOACCESS on the
      driver object, or per-write tracing), suspect candidates: the guest's
      streaming buffer writes, the FOV remapper writes, or a lifted
      memcpy-size bug.

## Phase 1 — Windows gameplay bring-up
- [ ] T5 Verify actual gameplay (movement, fire, take damage, AI, mission logic) —
      the upstream status says "not tried yet". Record divergences from original.
- [ ] T6 Difftest harness against original exe (Unicorn-based, cf. nfsu2 `difftest_real.py`
      + `NFSU2_NATIVE_RANGE` hybrid bisection) for any behavioral mismatch.
- [ ] T7 CD-check analysis & documented resolution (dev switch, file-presence check,
      or cdaudio gating). Prefer minimal, documented override like nfsu2's `foobar`.
- [ ] T8 Widescreen/resolution/FOV regression pass (upstream already ships these).

## Phase 2 — Audio (upstream runs muted)
- [ ] T9 Sound bring-up: `SoftSnd.dll` → DirectSound path; confirm SFX play.
- [ ] T10 Music: `ima.dll` path + `cdaudio.dll` (red-book) → for disc-less/other-OS
      runs, extract CD audio tracks to files and feed via the cdaudio shim.
- [x] **T9a "No audio" — FIXED 2026-12-15.** Root cause was not the game: Windows
      remembers per-exe session volume, and `PCRECOMP_MUTE=1` test runs had left
      `build\shogo.exe` at 0% + muted (audio_meter r1: game peaks 0.6, session 0%).
      native32 `session_mute(2)` now repairs a muted/0% session on normal launches
      (`[native32] audio session was muted ... restored`); r2/r3 meter: vol 100%,
      peaks 0.16-0.62 in menu and mission. Tool: `tools/audio_meter.c`.
      **Correction (same day):** the session meter reads before volume, so that was
      not proof; the user still heard nothing. `tools/audio_where.c` (loopback of the
      device mix): game session peaks 0.3-0.7 but OUTPUT MIX 0.000 -- Windows had the
      session's channel volumes at 0%/0% (not shown by the Volume Mixer; cause
      unknown). session_mute(2) now also restores a fully-zero channel set. Test:
      zeroed both, relaunch -> `channel volumes were all 0: restored`, mix peaks ~0.6.
- [~] **T10a Music-engine crash at title -> menu (IMA) — MITIGATED 2026-12-15.**
      r2/r7: `IMRT25.DLL+0x1821` (COM Release via freed vtable) + an IMUSIC25 thread
      executing 0xC via `MSynth25+0x20CE`, 21-29 s, no guest call into ima.dll at the
      time (NATIVE32_TRACE_DLL=ima.dll). None of IMUSIC/IMRT/MSYNTH has SEH; written
      for one CPU. host.c `music_one_core()` pins IMUSIC25's threads and IMRT25/AM18
      timer callbacks to one core (IAT hooks incl. LoadLibraryA for late DLLs);
      `SHOGO_MUSIC_ANYCORE=1` disables. Before: 2 crashes in ~14 runs; after: m_1..m_8 (45 s, title->menu) 8/8 clean, no music-engine faults.
- [~] **T5a World-unload crash 0x0040FEA4 — GUARDED 2026-12-15.** r3/r5 ~135 s:
      sub_0040FDE0 (client object manager cleanup) pushes a NULL object from the
      object-ID table ([mgr+0xB0]) onto the pool. Only sub_004110A0 inserts there and
      never stores NULL, so an entry is being clobbered (cause open; not the sound
      thread per code reading). host.c hooks the deleting dtor 0x0040FD40 (vtable
      call at 0x0040E3EC) and unlinks empty entries first (logged).
      `SHOGO_OBJTAB_SELFTEST=1` PASS (engine's own create/insert/iterate);
      `SHOGO_OBJTAB=1` watches the table per frame; `SHOGO_OBJTAB_INJECT=1` test.
      Death in mission 1 -> Reload.sav -> this unload: likely the user's
      "died, no game-over" + crash. Death text = CRES 1013 "You were killed!" via
      CSHELL 0x10237D05 (message box, 5 s); in-game message boxes do render.
      (Scripted F6 wrote no Quick.sav, but the user says quick save/load work in play.)
- [x] **T8a Crash after minimizing — FIXED 2026-12-15.** User report; fault at
      d3d.ren 0x1010BFDC (sub_1010AEA0) writing a vertex through NULL. Original
      renderer bug: buffer teardown sub_1010C6C0 frees the arrays at 0x10145338
      (+0x10145308/48) and init sub_1010C7C0 zeroes every remembered size except
      0x10145304, so sub_10109F30 never regrows them after a renderer restart.
      host.c hooks both (reached by pointer) and clears 0x10145304. Test: minimize
      at 125 s, restore at 135 s (runs/minimize.ps1): watchdog 160 s, no fault,
      picture back (runs/min_150.bmp). User also confirmed: death screen shows,
      quick save/load work, mission 2 reached.
- [x] **Published 2026-12-15** to github.com/Norther85/shogo-mad-recompile, verified from a
      fresh copy: Setup.cmd -> build/shogo.exe (8 modules, 0 unresolved, 40 s run clean);
      server catalog + lift -> Docker image answers queries. Fixes found on the way:
      CMake's shogosrv target now only when the server is lifted; ShogoSrv's two manual
      catalog seeds kept in tools/seeds/.
- Crash reporter (host.c): native first-chance data faults go to their handlers;
      unhandled ones reach `crash_unhandled`; reports carry file:line + thread/tick.
- [ ] T11 Smacker FMVs (`Smackw32.dll`): play intro/logo; decide reuse-original-DLL
      (Windows x86) vs ffmpeg-based decode (other hosts).

## Phase 3 — Multiplayer revival (the goal)
- [x] **T12 Own dedicated-server binary — DONE 2026-12-04.** `build/shogosrv.exe`
      (77 MB): ShogoSrv.exe lifted (2,800 fns) + server.dll/CSHELL/CRES/OBJECT/
      SRES reused from the client lift = 15,374 fns, 0 errors. Dry run: 6 modules
      mapped, **0 unresolved**. Runs headless (`-go`); DPLAYX shim fires inside
      it (`DirectPlayEnumerateA -> DP_OK`). Pipeline additions:
      `run_lift.py --dispatch-suffix _server` (per-target dispatch —
      ShogoSrv.exe collides with Client.exe at 0x00400000),
      `tools/rebase.py SERVER_MODULES`, `pcrecomp_gen.cmake` `EXCLUDE` +
      suffixed-dispatch filter, `host.c -DSHOGO_SERVER` module table/cmdline.
      The "Shogo Server Wizard" (lifted MFC code!) appears until the registry
      holds its settings — click through once (TCP/IP only, port 27888), then
      `-go` runs it fully headless.
- [x] **T12L Dedicated server native on Linux — BOOTS & HOSTS 2026-12-15.**
      `upstream/shogo-recomp/linux/` (README there): same lifted server C,
      hosted on pcrecomp `runtime/win32hle` (no Wine), x86-64 "based" memory
      (`RECOMP_MEM_BASE=0x100000000000ull`), headless (SDL stubbed), gcc 15 in
      WSL2 Ubuntu 26.04, 70 s build. Evidence: log lines `Loaded world:
      Worlds\Multi\MCA_Spires` / `Server is running.`; `ss` shows UDP 27888
      (game) + 28037 (GameSpy); GameSpy `\status\` from Windows → `hostname
      Shogo Linux Server … mapname MCA_Spires … maxplayers 16`. 2.5 % CPU,
      37 MB RSS. Key facts learned: settings are in `ShogoSrv.cfg` (not the
      registry); `-go` skips the wizard only if `"ServiceName" "Internet
      TCP/IP"` matches; `DashGoInfo` only hides the -go tip; win32hle's
      GetMessage needs a pump hook or it returns WM_QUIT. **Next:** a client
      join test (recomp client or original, direct IP to WSL/LAN), stdin
      console, guest C++ EH in win32hle, upstream `hle_shogo_extra.c`.
- [x] **T12D Linux server in Docker — RUNNING 2026-12-15.** `linux/Dockerfile`
      (build from local lifted C, slim runtime), `docker-compose.yml`, entrypoint
      stages /game + /rebased mounts. Fix needed: ShogoSrv answers GameSpy queries
      from the game socket (27888), which Docker's proxy drops; host now replies
      from the asking socket. Verified: `\status\` from Windows to 127.0.0.1 and
      192.168.0.134:28037 answered from 28037 (MCA_Spires, 0/16). Client join VERIFIED by user:
      server log "New client, id 1", player Sanjuro in the frag list, clean disconnect.
- [ ] T13 Net shims: wsock32 (14 fns) + DPLAYX ordinals (1,2,4) on both client and
      server sides. Target: dedicated server + 2 clients over TCP/IP (LAN first).
- [ ] T14 Locate the CD-check/master-server code in ShogoSrv (WININET imports:
      `InternetOpenUrlA` — likely lobby/update query). Document the wire protocol.
- [ ] T15 Bring-to-life options: (a) direct-IP/LAN only (works immediately),
      (b) reimplement the GameSpy-era master/lobby (small HTTP/UDP responder),
      (c) community bridge (GameRanger-style). Ship (a) first.
- [ ] T16 Multiplayer test matrix: listen-server vs dedicated, 2–8 players,
      join/leave, map change, long-session stability.

## Phase 4 — macOS (Apple Silicon)
- [ ] T17 Guest memory model + Win32 HLE (pcrecomp `win32hle` base; nfsu2 Android
      port as reference). Start with `ShogoSrv.exe` (headless, no graphics!) as the
      first macOS binary — proves the whole HLE with minimal surface.
- [ ] T18 **New renderer module** implementing `RenderDLLSetup/GetSupportedModes/
      FreeModeList` in Vulkan (MoltenVK) or Metal — replace `d3d.ren`/`soft.ren`
      instead of translating D3D6. Use Five-Damned-Dollarz/LithTech-1-Renderer
      interface docs as the spec. (Optional: soft.ren parity "classic mode".)
- [ ] T19 Audio: DirectSound + MCI/CD + IMA shims → CoreAudio (miniaudio is a
      viable portable backend). Smacker via ffmpeg decode.
- [ ] T20 End-to-end macOS: menus → mission 01 → full race/mission playthrough.

## Phase 5 — Polish & release hygiene
- [ ] T21 Port quality-of-lifefrom JDReachDev/Shogo-JDFix ideas (unlocked FPS with
      real-time logic, raw mouse, Hor+ FOV) where the recomp makes them easy.
- [ ] T22 Perf pass (soft.ren is CPU-heavy; d3d path should hit 60+ fps trivially).
- [ ] T23 Release: MIT for tooling/shims, no game code/assets/REZ content in repo;
      user-supplied game data pattern (like nfsu2-recompiled). README + build docs.

## Watchlist (known killer bugs from prior bring-ups)
lazy x86 flags (signed 16-bit tests) · x87 TOP/`fnstsw` · `fnstenv`/`fldenv` ·
per-thread XMM/MXCSR across callbacks · spin-wait starvation under machine lock ·
multimedia-timer pacing (`timeSetEvent` in smackw32/AM18) · SEH dispatch to guest
handlers · 8-bit palette realisation (soft.ren/Shogo.exe) · per-build address tables
(v1.0 vs 2.2!) · DirectPlay semantics (ordinals 1,2,4).
