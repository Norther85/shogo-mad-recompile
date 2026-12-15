# Roadmap

## Next
- **Play the first mission**: move and fire in Ambush, past the first
  encounter, and report what breaks.
- **Sound**: runs are muted (`+soundenable 0`); turn Miles on and check it.
- **A conformance harness** (REPO_RULES section 9): a fixed set of milestones
  (dry-run bind counts, boot to the main menu, the scripted path into Ambush),
  each checked by a screenshot or a log line, with a pass count in the README
  and a `QA` line in the netlab recipe. Today there is no harness; the dry run
  (`build\shogo.exe` without `--run`) is the only automatic check.
- **Recording** (section 10): `--headless` exists (a desktop of its own, the
  picture offscreen); `--record out.mp4` does not yet.
- **Finish a farm build**: the first `netlab build shogo-recomp` stalled on the
  generated C at `/O2` under clang-cl; it is now compiled at `/Od`, so build
  it on the farm again and add a `QA` line. (Done at `/Od`, slot `shogo`.)
- **Remaster follow-ups**: the `/O2` build of the generated C (the farm stalls
  on one chunk; the frame is now the lifted code's, not the renderer's); the
  present's CPU conversion of the back buffer (28 ms a frame at 3840x2160);
  a play-through with the pad; one heap corruption seen in the menus at
  1920x1080 (about 1 run in 6); true Hor+ (the engine widens its view with
  the resolution by itself; read the projection out of `d3d.ren`).

## Later
- KISS Psycho Circus (LithTech 1.5) on the same `gpu3d/d3d6`.
- Multiplayer (`ShogoSrv.exe` is not lifted).
- A game-file helper that builds the 2.2 folder from the CD and the patch zip.

## Out of scope
- Shipping any game file, the patch, or the generated C.
