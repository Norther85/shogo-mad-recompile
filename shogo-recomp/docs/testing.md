# Testing

There is no conformance harness yet ([ROADMAP.md](../ROADMAP.md)). Two checks
stand in for it.

## The dry run

`build\shogo.exe` with no `--run` maps all eight modules, binds every import
and stops, without opening a window:

```
[bind] 0x00400000: 209 native, 0 guest, 12 shimmed, 0 unresolved
[bind] 0x10000000: 104 native, 0 guest, 9 shimmed, 0 unresolved
...
[bind] 0x10700000: 66 native, 0 guest, 6 shimmed, 0 unresolved
(dry run: mapped and bound; --run enters 0x00467ED0)
```

Eight `0 unresolved` lines is a pass.

## The scripted path into Ambush

```
build\shogo.exe --run --headless --fps --key 0x20@20 --key 0x0D@27 --key 0x0D@33 ^
    --key 0x0D@39 --key 0x0D@45 --key 0x0D@55 --key 0x20@75 --key 0x20@95 --shot 112 ambush.bmp
```

Space, Enter five times (single player, new game, normal, past the two intro
captions), Space past the briefing (twice: the second skips the flyby).
`ambush.bmp` should show the mech's HUD in the first level, as
`docs/screenshots/remaster-ambush.png` does. `--headless` runs it on a desktop
of its own that nothing shows, with the picture drawn offscreen, so it is safe
over RDP and over ssh on a test VM; its `--key` presses go to native32's
synthetic DirectInput and are posted to the engine's (hidden) window. `--shot`
is gpu3d's picture at its full size (`--classic`: the renderer's back buffer,
640x480). Timings are for the netlab GPU testbox; a slower machine needs
later keys.

`--watchdog S` stops a stuck run and prints where every thread was.
