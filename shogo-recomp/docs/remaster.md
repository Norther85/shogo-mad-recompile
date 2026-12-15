# The remaster: Shogo's 3D on the GPU

Shogo's renderer, `d3d.ren`, is LithTech 1.0's Direct3D 6 renderer. On today's
Windows DirectDraw has no hardware 3D, so the only device it could find was
Direct3D's RGB software rasteriser: 640x480 and a few frames a second. The
remaster answers its Direct3D with pcrecomp's `runtime/gpu3d` (Direct3D 11)
through `gpu3d/d3d6.c`, a Direct3D 6 for a game on the real DirectDraw, and
draws at any size.

## What the renderer calls (the census)

`--census` counts every call `d3d.ren` makes to Direct3D and to its back
buffer (`src/runtime/census.c`); `--census-frame S` prints three frames of
calls in order. From the title, the menus and the first mission:

| | |
|---|---|
| Interfaces | DirectX 6: `IDirectDraw` then `IDirectDraw4` and `IDirectDrawSurface4`; `IDirect3D3`, `IDirect3DDevice3`, `IDirect3DViewport3`, `IDirect3DTexture2` |
| Devices | it takes the first it finds; on today's Windows that is the RGB device (`+RGBRast 1`), which has one texture stage, so it says "Using 2 pass lightmapping" |
| Drawing | `DrawPrimitive` (triangle fans, about 1.2 million in a run, and a few lists) and `DrawIndexedPrimitive` (triangle lists, the models); no strided or vertex-buffer draws, no execute buffers, no `Begin`/`Vertex` |
| Vertices | `D3DFVF_TLVERTEX` (0x1C4) only: the engine transforms, lights and clips itself; flags `DONOTCLIP` with `DONOTUPDATEEXTENTS` and `DONOTLIGHT` |
| Texture stages | stage 0 only: colour and alpha `MODULATE` (texture, diffuse), linear or point magnification, point mip filter; stage 1 is set to `DISABLE` |
| Render states | z test and write (`LESSEQUAL`), culling none or counter-clockwise, alpha blending (`SRCALPHA`/`INVSRCALPHA` and `ONE`/`ONE` for additive passes), table fog (linear, start and end in world units), dithering, wrap addressing; no colour key, no alpha test |
| Textures | managed, mipmapped, in system memory: 8-bit palettised, 4-4-4-4 and 1-5-5-5; filled by `Lock`, never `Load` or handles |
| Clears | `IDirect3DViewport3::Clear`, colour and depth, or depth alone |
| 2D | 2D surfaces are blitted into the back buffer between scenes (`EndScene`, a keyed `Blt`, `BeginScene`); the present is a `BltFast` of the back buffer to the primary (windowed) |

So the shim needs one stage: with one stage reported, LithTech lightmaps in
two passes with alpha blending, which gpu3d draws. No second texture stage in
gpu3d was needed.

## How it is drawn

`gpu3d/d3d6.c` (pcrecomp) patches DirectDraw's vtables after the game's
`DirectDrawCreate` (`shim_DirectDrawCreate` in `src/runtime/host.c`):
`IDirect3D3` is its own, wrapping Windows' so the game sees the same devices
and caps and picks the same paths; the device hands the triangles to gpu3d;
textures stay the game's surfaces and are uploaded when it locks them; every
surface made without a pixel format is 16-bit 5-6-5 (no more relaunch under
Windows' `16BITCOLOR`); the 2D blitted between scenes goes in as a layer at
the point it was drawn; and the present goes to gpu3d instead of the primary.

The engine draws at `+screenwidth`/`+screenheight`, which the host sets to
`--res` or the monitor's size, so the 3D, the HUD and the text are drawn at
that size, not scaled up from 640x480. `--classic` keeps the RGB device and
640x480 and only shows the picture through gpu3d.

## Widescreen

The shell sets each camera's field of view as 90 degrees across and
`90 * height / width` degrees down for its rectangle (CSHELL 0x1023891E).
`--fov-ab S FILE` shoots one moment four ways, the camera's two angles set
directly, and shows the engine projects x by the first angle alone (its
tangent, exactly) and y by the second alone. `hook_fov` (the engine's
SetCameraFOV, Client 0x00409C50) widens both by the screen's shape over 4:3:
the vertical angle back to what the 4:3 game had, the horizontal one's tangent
by the same factor (`--classic-fov` turns it off).

It is not yet the 4:3 picture with more at the sides. The engine also widens
its view with the resolution by itself: at 1920x1080 with the game's own
angles a truck in the middle distance is about 1.4 times as wide in pixels as
at 640x480, where 3 (the width) or 2.25 (the height) was expected. With the
hook the proportions are closer to the original (a doorway 1.14 wide for 1
high, against 1.54 at 640x480 and 0.93 without it) but the whole view is
wider than the original's. Matching it needs the projection read out of the
renderer (`d3d.ren`), not measured from pictures: [ROADMAP.md](../ROADMAP.md).

## The window

The engine's window goes to pcrecomp's presenter (`present_attach`) at the
first frame: F10's settings, F11 and Alt+Enter for fullscreen, the window's
place and size in `shogo.ini`, and the Xbox pad. The pad presses the keys of
Shogo's default controls (`pad_tick`): left stick move and strafe, right stick
turn and look, right trigger fire, left trigger run, A jump (and Enter in the
menus), B duck, X vehicle mode, the bumpers the weapons, Start Escape, Back
the frag count. `--no-pad` turns it off.

## How it was measured

On the netlab GPU testbox (AMD Radeon RX 6700, passed through to a VM), over
ssh in session 0, with `--headless` (a desktop of the run's own) so the picture
is drawn offscreen at `--res` and nothing is presented to a display. The same
scripted path each time: the title, the menus, a new game on normal, the
briefing, then the first mission (Ambush) with the mech standing. `--fps`
prints the frame rate every 5 s with what d3d6 did a frame. The generated C is
compiled at `/Od` (the `/O2` build still stalls on the farm). Muted.

| Run | Engine draws | Picture | Frames a second in Ambush |
|---|---|---|---|
| `--classic` (RGB rasteriser) | 640x480 | 640x480 | 5.2-5.7 |
| GPU | 640x480 | 1920x1080 | 30-34 |
| GPU (the default) | 1920x1080, Hor+ | 1920x1080 | 26-28 |
| GPU | 2560x1080 | 2560x1080 | 23-26 |
| GPU | 3840x2160 | 3840x2160 | 16-17 |

The menus run at 200-240 frames a second on the GPU (100-110 with the engine
at 1920x1080). d3d6 spends 3 ms of a frame at 640x480, 8-9 ms at 1920x1080
and 28 ms at 3840x2160 (about 600-700 draws and 3,500-4,500 triangles; most
of the growth is the present's CPU conversion of the 16-bit back buffer); the
rest is the lifted engine and game code at `/Od`. Before the remaster the
README said about 13 frames a second; that was the workstation, with the
bring-up's debugging `printf`s still in the generated C.

In a window in the testbox's desktop session (`present_attach`, real input
through a scheduled task) the game runs at 6-8 frames a second: that VM's
display is not the RX 6700, so every frame is copied across adapters (the
same as MechWarrior 2 measured there). The window, F11 fullscreen, a resize
to 960x540 and the F10 menu all work there. One run in about six at
1920x1080 has stopped in the menus on a heap corruption, detected inside the
present; not found yet.

Shots (`--shot`, gpu3d's picture at its full size, scaled down for the repo;
`--classic` reads the back buffer, 640x480), all at the same moment of
Ambush: `remaster-classic.png` (the RGB device), `remaster-gpu-640.png` (the
GPU, engine at 640x480: the same frame), `remaster-ambush.png` (1920x1080),
`remaster-ultrawide.png` (2560x1080), `remaster-4k-crop.png` (the middle of
3840x2160 at full size), `remaster-menu.png`, `remaster-window.png` (a 960x540
window on the testbox desktop) in `docs/screenshots/`.
