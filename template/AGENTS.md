# Working on this game

A game on **kek**: a software renderer in C99 that draws a 320×200 frame of
palette indices, aimed at a Pentium and able to run on a 486DX. This file is
what an agent (or a person) needs to change the game without first reading the
engine. The engine's own headers are the reference; their comments are
written to be read.

## The loop

Build, run the game headless with scripted keys, look at the PNG, repeat:

```sh
cmake -B build -DKEK_DIR=/path/to/kek      # once; or -DCMAKE_PREFIX_PATH=<installed kek>
cmake --build build
./build/Debug/game_headless --frames 60 --hold w:0-59 --shot 0:start.png --shot end.png --scale 2
```

Run it from anywhere: assets resolve against `./assets/` by default, so from
outside `build/Debug` pass `--assets build/Debug/assets` (or `assets`).

- `--assets DIR` resolves assets (default `./assets/`).
- `--storage DIR` binds a writable storage provider (`e->storage`, default `NULL`).
- `--frames N` runs N updates and renders at a fixed `--dt` (default 1000/30 ms).
- `--hold KEY:A-B` holds a key through frames A..B; `KEY:A` taps it on frame A;
  `KEY` holds it all run. Keys: letters, digits, `space enter escape tab
  backspace up down left right lshift rshift lctrl rctrl lalt ralt f1..f12`.
- `--mouse DX,DY:A-B` feeds that relative motion every update A..B (`:N` for one
  update, no range for all of them): right and down are positive, and the view
  turns only while the game holds the mouse captured, as it does outside the
  menu. `--cursor X,Y:N` puts the absolute cursor at that frame pixel from
  update N (repeatable; without `:N` from the start). `--click left:A-B` holds a
  button (`left`, `right`, `middle`; `BUTTON:A` taps it, like `--hold`) and
  `--wheel S:N` sends S wheel steps on update N. For example the menu with the
  cursor over a row: `--hold escape:2 --cursor 150,60:4`; a turn:
  `--mouse 40,0:0-20`.
- `--shot N:PATH` writes frame N; `--shot PATH` the last frame. `--scale 2` or
  `3` makes text readable.
- Each shot prints a CRC-32 of the frame. Same arguments, same CRC: use it to
  check a refactor changed nothing, without opening images.

After any change that affects what is drawn, take a shot and look at it.
`ctest --test-dir build` runs the smoke test (30 frames walking forward).

`./build/Debug/game_sdl` is the same game in a window, for a human. The HUD's
top right is the frame rate, which on a target machine is the number that
matters; the window and the headless runner pace it at 30. Escape opens the
pause/settings menu (`src/settings.c`: `Resume`, `Lighting`, `Fog`, `Sky`,
`Translucency`, `Sound`, `SFX Volume`, `Music Volume`, `Audio Rate`, `Audio Mode`,
`Mouse Speed`, `Invert Mouse`, `Quit`), 13 rows, which previews changes live
and persists `[video]`, `[audio]` and `[input]` to `kek.cfg` via
`e->storage`. The mouse looks around (click the window in a browser to
capture it), the left button strikes like F, and in the menu it is a cursor:
hover a row, click to activate, wheel to change. F1-F4 switch parts of the frame off to see what
each costs: F1-F3 drive `KEK_GraphicsSettings` live (lighting, fog, sky), F4
hides the things (grunts, pickups, pyramids); any reduced/off setting is listed
under the frame rate. Tab is the portals, as below.

To see where a frame goes rather than guess from what switching parts off
gives back, configure kek with its profiler, `-DKEK_PROFILE=ON` (a build
directory of its own: it changes `KEK_engine`). F5 then shows an overlay,
the last 32 frames averaged: stage times in milliseconds (update, render,
present; the level's walk and draw, entities, sprites, sky, the HUD, and "rest", the
render the engine's stages do not cover, which is the props), then what the
engine counted: models, vertices, faces and where they went, triangles by
path, rows, and each pixel loop's spans, pixels looked at and pixels written,
the difference being what depth threw away. F6 splits the draws further:
what each model costs before its faces, the face loop's culling and
clipping, and the triangles' setup, edge walking and spans, at two clock
reads a model, a clipped face, a triangle and a row. Without the
profiler F5 says so. `game_headless --profile -` prints the same over a run.
The engine times its own stages; a game that adds stages of its own brackets
them with `kek_profile_begin`/`_end` (`kek_profile.h`), as `game.c` does the
HUD and the platform layers do present.

For DOS, build with kek's DJGPP toolchain file and the level exporter from a
native build (the cross-built one cannot run here):

```sh
cmake -S . -B build-dos -DCMAKE_TOOLCHAIN_FILE=<kek>/cmake/toolchain-djgpp.cmake \
      -DKEK_DIR=<kek> -DGAME_LEVEL_EXPORTER=$PWD/build/Debug/game_level_export
cmake --build build-dos
```

`game_dos.exe` and its `assets/` go onto the DOS machine together, under 8.3
names (`grunt_atlas.kif` is found as `GRUNT_AT.KIF`, so keep names distinct in
their first eight characters). Configure with `-DKEK_TARGET_FPS=1000` for an
uncapped frame rate on the HUD. With `-DKEK_PROFILE=ON` as well, the DOS build
times by `rdtsc` on a Pentium and `uclock()` on a 486 (`KEKCLOCK=uclock`
forces the second), and at Escape writes `PROFILE.TXT` next to the
executable: the run averaged, what a clock read cost, then a line per 32
frames, so a walk from the spawn to elsewhere shows both.

## Layout

| Path | What |
| --- | --- |
| `src/game.h` | Frame size, asset memory budget, `game_init()` |
| `src/game.c` | The starting scene: walk the level, collect cubes. Replace it; keep the patterns |
| `src/level.c` | The level: rooms of brushes (boxes), drawn and solid at once, joined by portals, and the instances placed in it. Not part of the game: the source of `game_level_export`, which the build runs to write `level.klf` |
| `src/level.h` | What the game and the exporter agree on: room and portal indices, instance class names and what their params mean |
| `src/player.c` | First-person player: walk, run, jump, climb steps, camera |
| `src/enemy.c` | Grunts with clubs through the entity pass: patrol, chase, swing, die; their dust, a sprite |
| `src/settings.c` | `kek.cfg` load/save over `e->storage` (`kek_cfg.h`, `kek_settings.h`) and the Escape pause/settings overlay, with its mouse cursor |
| `platform/main_sdl.c` | Window, keyboard, mouse (relative mode / pointer lock), pacing. SDL3 |
| `platform/main_headless.c` | The headless runner above |
| `platform/dos/` | DOS: VGA mode 13h, the keyboard, the mouse (INT 33h, polled) and a Sound Blaster straight to the hardware, for a 486 or a Pentium, and the profiler's clock. `game_dos` in a DJGPP build, below |
| `platform/platform_assets_fs.c` | Assets from files under a root directory |
| `platform/png_write.c` | Indexed PNG writer for the runner |
| `platform/profile_report.c` | The profiler's frames averaged and printed, for `--profile` and DOS's `PROFILE.TXT` |
| `platform/model_view.c` | `game_model_view`: one `.kmf` as the engine draws it, eight sides or a clip's frames on one PNG, `--attach` for what it holds, `--palette` for a `.kpf` palette |
| `ART_DIRECTION.md` | The game's look: palette roles, budgets, shapes. Fill it in before making models |
| `.claude/skills/kek-models/` | How to make a model in Blender (through its MCP server) and get it into the game |
| `art/` | Sources, kept next to the game: `.blend` files (create it), `make_sprites.py` with `sprites.json` and `sprites/*.png` (producing `assets/sprites.ksf` and `assets/sprite_atlas.kif`), `make_sounds.py` with `sounds.json` (producing `assets/sounds.ksb`), `music.mod` (the song, converted to `assets/music.kmu` by kek's `scripts/mod_to_kmu.py`), and `CREDITS.md` for third-party material such as that song |
| `assets/` | Copied next to the executables on every build, with the `level.klf` the build wrote |

New `.c` files go into `game_core` in `CMakeLists.txt`. Nothing under `src/`
may include SDL or anything platform-specific: both executables link the same
`game_core`.

## How the engine works

**Memory.** The platform hands `kek_init` one static block. The frame, depth
buffer and handle tables are laid out in it; the rest is the *arena*, where
every model and texture lives. Its size is `GAME_ASSET_BUDGET` in `game.h`.
There is no `malloc` in the engine. Keep the game the same way: fixed-size
static arrays for entities, bullets, particles.

**Lifetimes.** `KEK_ArenaMark m = kek_arena_mark(e);` before loading a scene
or level, `kek_arena_release(e, m);` when leaving it: everything created since
is freed and its handles stop resolving. The starting scene does this in
`enter`/`exit`.

**Handles.** Models and textures are `KEK_ModelHandle`/`KEK_TextureHandle`;
0 (`KEK_*_HANDLE_INVALID`) means failed. `kek_model_get(e, h)` returns a
pointer or NULL for a stale or invalid handle. Check it every time; do not
keep the pointer across frames.

**Scenes and quitting.** A `KEK_scene` is a struct of callbacks: `enter`, `exit`,
`update(dt)`, `render`, plus optional `key_down`/`key_up`. Embed it as the
first member of your scene struct and cast. `kek_request_scene(e, &other.base)`
switches after the current update: `exit` of the old, `enter` of the new.
`kek_request_quit(e)` sets `quit_requested`, which the platform loops (`main_sdl.c`,
`main_dos.c`, `main_headless.c`) poll after `kek_update` to exit cleanly.

**Time.** `update` gets `dt` in **milliseconds**, clamped to 100. Multiply
speeds by `dt / 1000.f`. A frame-rate counter wants `kek_frame_ms(e)`
instead, the time the platform measured before the clamp, or it never reads
below 10 fps (the HUD's does).

**Input.** Poll in `update`: `kek_key_held(e, KEK_SCANCODE_W)`,
`kek_key_pressed` (went down since last update), `kek_key_released`. Each edge
is seen by exactly one update. Scancodes are in `kek_keyboard.h` (USB HID
numbering, same as SDL). There is no gamepad yet.

**The mouse** (`kek_mouse.h`) is polled the same way, and a button's edges
follow the keyboard's rules exactly (a tap inside one frame is pressed and
released in the same update; a scene switch carries no press over):

```c
int32_t dx, dy;
kek_mouse_delta(e, &dx, &dy);          /* motion since the last update, raw device units */
kek_mouse_x(e), kek_mouse_y(e);        /* the cursor, in frame pixels (0..w-1, 0..h-1) */
kek_mouse_pressed(e, KEK_MOUSE_LEFT);  /* also _held, _released; _RIGHT, _MIDDLE */
kek_mouse_wheel_delta(e);              /* steps this update, positive away from the user */
kek_mouse_present(e);                  /* 0 on DOS without a mouse driver */
kek_mouse_set_captured(e, 1);          /* ask the platform to hand over motion only */
```

The engine does not scale motion. The game does, with the player's setting:
`KEK_InputSettings` (`kek_settings.h`: `sensitivity` 0.1..10, `invert_y`,
`kek_get_input_settings` / `kek_set_input_settings`, `[input]` in `kek.cfg`),
as `game_player_update` in `player.c` does (`GAME_PLAYER_MOUSE` radians a unit
times `sensitivity`, only while `kek_mouse_captured`; arrow keys still turn).
Motion and the wheel are summed between updates and cleared after the scene's
update, like edges, so each is seen by exactly one update.

**Capture.** The game asks and the platform obeys: while
`kek_mouse_captured(e)` the platform delivers relative motion and leaves the
absolute position alone, and when it is off the position follows the cursor.
`game.c` captures while playing and lets go while the Escape menu is open
(and in `exit`). SDL turns it into relative mouse mode; in the browser that is
pointer lock, which only a click can grant, so on start, after Escape in the
browser or after focus is lost, the next click takes the mouse back (and is
not also a strike). The OS cursor is hidden over the window at all times: a
game draws its own where it wants one, as the menu does (`settings.c`, a small
arrow at `kek_mouse_x/y`). On DOS (`platform/dos/platform_dos_mouse.c`) the
INT 33h driver is polled once a frame; without one `kek_mouse_present` is 0
and the game runs on the keyboard. A platform layer feeds the engine with
`kek_mouse_motion`, `kek_mouse_position` (already in frame pixels: the
layer maps window or letterbox coordinates and the engine clamps),
`kek_mouse_button`, `kek_mouse_wheel` and `kek_mouse_set_present`.

The menu by mouse: hovering a row selects it (when the cursor moves), the left
button activates it like Enter, the wheel changes its value like Left/Right.

**Coordinates.** Y is up. At yaw 0 the camera looks down +Z, and +X is to the
right. A `KEK_camera` has `position`, `rotation` (radians, Euler), `fov` in
degrees, `near_plane`, `far_plane`; start from `KEK_DEFAULT_CAMERA`. For a
yaw/pitch camera, convert with `game_player_rotation_` in `player.c`: plain
Euler angles roll once you pitch after turning. A unit is about a metre: the
player is 1.6 tall.

**Drawing a frame.** `render` gets a frame cleared to palette index 0 with an
empty depth buffer. The order:

1. `kek_3d_begin_view(e, &camera)` once per view.
2. `kek_3d_draw_model(e, model, (KEK_Transform3D){position, rotation, scale})`
   per object. Rotation is radians; scale is per axis, negative mirrors.
3. The sky, `kek_3d_draw_sky(e, &sky)`, after the world: it fills only what
   the world left empty (below). A game without one clears to a colour
   first instead: `kek_2d_rect(e, (KEK_IVec2){0,0}, (KEK_IVec2){e->w, e->h}, color)`
   before step 1.
4. First-person 3D viewmodels (optional): call `kek_clear_depth(e)` after
   world/sprites/sky to clear depth while keeping the colour buffer intact,
   then draw the viewmodel so it does not clip into walls.
5. HUD last: `kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){x,y}, "text\nmore", color)`,
   `kek_2d_rect`, `kek_2d_line`, `kek_2d_circle`, `kek_2d_blit_texture`.
   2D draws neither test nor write depth, so anything drawn after 3D is on top.

**The sky** (`kek_3d.h`) is six textures on a cube round the camera, at
infinity: it turns and pitches with the view, straight up included, and
never moves as the player walks. `KEK_Sky` holds the six handles in the
order `KEK_SKY_POS_X, NEG_X, POS_Y` (up), `NEG_Y` (down), `POS_Z, NEG_Z`;
`game.c` loads `assets/sky_*.kif` into one in `enter`. It is drawn after
the world into the pixels whose depth is still empty, so it costs only the
sky that shows: the open part of the frame in the second room, which has
no ceiling. Where no room open to the sky is seen it would find nothing
and still scan the depth buffer (about what clearing it costs, 3.3 ms on a
Pentium 100), so `game.c` skips it unless `kek_level_sky_seen(&level)`
says an open room was seen this frame (below).
Anything the level leaves open shows sky where it is drawn, a gap between
brushes included; where it is skipped, the gap stays the clear's black.
Things to know:
- **Fog does not reach it**, but it can reach fog: in a room open to the
  sky, fog dissolves far things into it (below), so there is no colour to
  match to its horizon.
- **Faces**: sides a power of two, up to 256 × 256; 128 × 128 here, 96 KB of
  the arena for the six. `kek_3d.h` has which way each face is laid out:
  the four sides upright in the order +Z, +X, -Z, -X turning right, the top
  and bottom as seen pitching up or down from +Z, the cross a cube map is
  painted on. Edges are clamped, not wrapped, so a face's border texels
  must continue its neighbour's picture, as a sky rendered from the cube's
  centre does.
- **Making one**: kek's `scripts/make_sky.py assets` writes the template's
  (a gradient from 77 up, and clouds); pass `--palette assets/palette.kpf` to
  map the sky colours to a custom palette. Render or paint your own the same
  way, and keep the names or change `GAME_SKY_FACES` in `game.c`.
- **Order**: after the world, before the HUD, which it would cover. In a
  bound render target (a mirror) it draws into the target from that view.
- A room open to the sky must be the tallest thing around it, or what
  stands above its walls outside is not drawn (no portal shows it) and the
  sky shows in its place. The second room in `level.c` is, and says so
  with `sky = 1` (below).

**Colour.** Every colour is a palette index, 0..255. The default palette is
VGA's own: 0..15 the classic 16 colours (0 black, 1 blue, 2 green, 4 red, 7
light grey, 8 dark grey, 9 light blue, 10 light green, 12 light red, 14
yellow, 15 white), 16..31 a grey ramp from black to white, then rings of 24
hues at falling brightness and saturation; 77 is the sky blue the template
uses. A game with its own palette builds a `.kpf` (`KPAL`) file with
`scripts/make_palette.py` from a ramp JSON spec (with optional `--bmp` strip
and `--png` swatch/shading sheet) and loads it at startup or per stage via
`kek_file_palette_load(e, "palette.kpf")` (`kek_file_palette.h`), which
installs both the 256 6-bit VGA entries and any precomputed shading table
without recomputing at run time. `scripts/palette_to_bmp.py` writes a 256×1
BMP strip (default palette or `--palette FILE`), to load into an image editor
as the palette to paint textures with. `kek_set_palette` changes the palette
from memory and recomputes shading; `kek_set_display_palette` updates only the
display palette without recomputing `shading_palette` (for per-frame
tints/fades or pairing with a precomputed `kek_set_shading_palette`). Both
increment `kek_palette_version`, which `kek_file_palette_load` also bumps and
which the SDL and DOS platform layers check so palette rebuilds and VGA DAC
uploads only run when it changes. Textures and face colours are indices into
whatever palette is current.

**Light and fog.** `kek_3d_set_light(e, direction, ambient)`: one
directional light, fixed in the world, plus ambient 0..1 (1 switches shading
off). Shading is flat, one shade per face, dithered.
`kek_3d_set_light_brightness(e, b)` dims everything (1 by default): a model in
a dark room. In a level the light is baked (below), and a model takes its
room's with `kek_level_light_room`. `kek_3d_set_fog(e, start, end)` and
`kek_3d_set_fog_color(e, index)` fade by view depth, in one of two modes
(`kek_3d_set_fog_mode`): `KEK_FOG_COLOR`, the default, paints a dithered
share of a far pixel the fog colour, so distance fades into it;
`KEK_FOG_DISSOLVE` skips that share instead, colour and depth, so what is
drawn behind shows through it: the sky, in the open. Near, a thing is
whole; further, more sky shows through it; past the fog's end it is gone,
and costs nothing. Only where the sky is behind: dissolving a wall with a
ceiling over it shows the sky through the wall. In a level the mode is the
room's (below), so `game.c` sets only the distances
(`GAME_FOG_START`/`GAME_FOG_END`) and the indoor colour
(`GAME_INDOOR_FOG_COLOR`, a dark brown).

**Models.** `kek_model_create(e, verts, faces, uvs, flags)` with
`KEK_MODEL_FACE_COLORS` (a palette index per face) and/or `KEK_MODEL_FACE_UVS`
(a texture). Fill positions through `kek_model_quantise(m, positions)`, then
`faces`, `face_colors` or `uvs` + `face_uvs`, then `m->texture`. See
`game_make_pyramid_`. Things to know:
- Faces are triangles, **clockwise as seen from the side that shows**; the
  other side is culled. A face that vanishes is wound the wrong way.
- Vertices are stored as a byte per axis inside the model's bounding box: a
  model 64 units across has quarter-unit steps. Fine for props and
  characters. For anything level-sized, add `KEK_MODEL_WIDE_VERTS`: two bytes
  an axis, a thousandth of a unit across 64. Brush models always are.
- A model wholly outside the view is dropped before its vertices are
  transformed, but only one with 16 vertices or more: a room is, a crate is
  not. A room inside the view but behind a wall is the level's to drop,
  through its portals (below).
- `kek_default_cube_model_handle(e)` is a unit cube with the default texture,
  never destroyed.

**Textures.** `kek_texture_create(e, w, h)` gives a zeroed `w×h` texture whose
`data` you can fill with palette indices. Power-of-two sides take the fast
path. `kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT)` for tiling,
`..._CLAMP` otherwise; it is engine-wide state, so set it around the draw that
needs it. `kek_target_bind(e, tex, KEK_TARGET_CLEAR_COLOR)` renders into a
texture (mirrors, monitors); `kek_target_restore(e)` before `render` returns,
then `kek_3d_begin_view` again for the main view.

**Assets from files.** `kek_file_model_load(e, "thing.kmf")`,
`kek_file_image_load(e, "wall.kif")`, paths relative to `assets/`. A KIF is
loaded once a path: a second load of the same path, by you, by a KMF naming
it or by a level, returns the same texture, so models share their textures.
A texture loaded that way lives by arena marks: `kek_model_destroy` leaves
it and `kek_texture_destroy` refuses it, and the release of the mark it was
loaded after takes it. `kek_texture_destroy` is for textures you made with
`kek_texture_create`. Converters
are in kek's `scripts/` and need Python 3 with Pillow:

```sh
python3 <kek>/scripts/make_palette.py art/palette.json assets/palette.kpf --png art/palette.png
python3 <kek>/scripts/obj_to_kmf.py model.obj assets/model.kmf --right-handed --convert-texture --palette assets/palette.kpf
python3 <kek>/scripts/bmp_to_kif.py --nearest --palette assets/palette.kpf texture.bmp assets/texture.kif
./build/Debug/game_model_view assets/model.kmf --palette assets/palette.kpf --out model.png
```

`--right-handed` is for OBJ from Blender and most tools; without it such a
model draws inside out. Materials named `pal_<N>` give their faces palette
index N exactly. KIF images are up to 1024×1024. `--nearest` maps colours to
the nearest palette entry instead of refusing ones that are not in it.
`--palette` accepts `.kpf`, `.json`, `.png`, or `.bmp` across the converters
(`bmp_to_kif.py`, `obj_to_kmf.py`, `sprite_to_ksf.py`, `make_sky.py`,
`blender_to_kmf.py`, `palette_to_bmp.py`), and `.kpf` on `game_model_view`.
For making models, follow the `kek-models` skill: it has the budgets, the
orientation and the tested Blender export.

**Writing files and settings** (`kek_asset.h`, `kek_cfg.h`, `kek_settings.h`),
for config, saves and anything the game produces. Read-only game assets come from
`e->assets`; writable user files go through `e->storage` (`./` on SDL/DOS, or
`--storage DIR` on `game_headless`, `NULL` when omitted). `kek_asset_open_write(e->storage, "kek.cfg", &stream)`, then
`kek_asset_write`, then `kek_asset_flush` before `kek_asset_close` — flush
is the only call that says whether the file came out whole. Keep names 8.3 if
the game is to run on DOS. `kek_cfg.h` provides a no-alloc INI reader/writer
and pure-ASCII parsers, `kek_settings.h` provides `KEK_GraphicsSettings`
(`kek_set_graphics_settings`, `kek_get_graphics_settings`, and `[video]` INI
helpers) and `KEK_InputSettings` (`[input]`: `sensitivity`, `invert_y`),
and `kek_audio.h` provides `KEK_AudioSettings` (`kek_set_audio_settings`,
`kek_get_audio_settings`, and `[audio]` INI helpers). For tests, `kek_asset_memory.h` writes into buffers the caller owns
(`kek_asset_memory_set_files`) and reads them back.

## Levels and collision

**Brushes** (`kek_brush.h`). A level is solid boxes: a floor is a slab, a
wall is a slab, a step is a box. `KEK_Brush` is a `KEK_AABB` plus a palette
colour and which `sides` to build (0 = all six; a floor needs only
`KEK_BRUSH_POS_Y`). `kek_brush_model(e, brushes, count, texture, repeat)`
makes one model out of a list of them: textured with UVs in world space, one
repeat every `repeat` units, so neighbouring walls line up; draw it under
`KEK_TEXTURE_WARP_REPEAT`. With `KEK_TEXTURE_HANDLE_INVALID` each brush is
its flat colour.

**The level** (`kek_level.h`) is rooms joined by portals, and the engine
draws only what the camera can see through them. It lives in
`assets/level.klf` (`kek_file_level.h`), which the game loads in `enter`:

```c
err = kek_file_level_load(e, "level.klf", &level, instances, 32, &instances_count);
```

That loads the textures and models the file names, builds the rooms as
`kek_level_build` does into a `KEK_Level` the scene owns (about 50 KB: a
member of the scene struct, never a local), and fills `instances`. Take the
arena mark before it, as `game.c` does. A failure is a
`KEK_FileLevelError` and `level.error_index` says where; the HUD shows both.

**Making a level**: edit `src/level.c` and build. It is not compiled into
the game but into `game_level_export`, which the build runs to write
`level.klf` into the assets next to the game (in the browser build too:
the exporter runs under node and the file is embedded in the page). It
fills a `KEK_FileLevelDesc` and calls `kek_file_level_write`, which refuses
an index past its table, a non-finite box and the like with an error and
fails the build. What it cannot check without an engine (a portal off its
rooms' volumes, the arena) shows on the HUD when the game loads the file.
In it:

- **Tables of paths**: `GAME_TEXTURES` (`.kif`) and `GAME_MODELS` (`.kmf`),
  relative to `assets/`. Groups and instances refer to them by index, or
  `KEK_FILE_LEVEL_NONE`. Each is loaded once, however many refer to it.
- A **room** (`KEK_FileLevelRoom`) is up to four brush lists, each one model
  (`models[i]`: brushes, count, texture index or `NO_TEXTURE`, repeat), and
  its **volume**: one to four boxes of the air inside it (`volume`,
  `volume_count`). An L-shaped room is two boxes; a doorway's tunnel is a
  box of the room that owns it. The volumes say which room the camera, an
  enemy or a pickup is in. Last, `sky`: 1 for a room open to the sky (no
  ceiling), 0 for one with a roof. The file keeps it, and it decides two
  things. Fog: an open room's walls, and everything in it, dissolve into
  the sky; a closed room's fade to the fog colour, also when it is seen
  through a doorway from an open one, so the hall far down the corridor
  from the second room is a dark doorway, not sky through its far wall.
  And the sky: `kek_level_sky_seen(&level)`, after `kek_level_draw`, is 1
  when a room seen this frame is open, which is when `game.c` draws it.
  A room wrongly marked open shows the sky through its walls far off; a
  room wrongly marked closed fades to the fog colour against the sky.
- A **portal** (`KEK_LevelPortalDesc`) is a rectangle, flat on one axis
  (`min` equals `max` there), between two rooms: `rect`, `rooms`, `closed`.
  It has to lie on a face of a box of each room's volume, one on each side;
  otherwise the load fails with `KEK_FILE_LEVEL_BAD_PORTAL` and
  `level.error_index` says which portal.
- The **spawn**: where the player's feet start, and the yaw.
- **Instances** (`KEK_FileLevelInstance`): everything placed in the level.
  A class name of up to 15 characters, a model index or none, a transform,
  the room it is in (or `KEK_LEVEL_ROOM_NONE`) and two integers, `params`.
  What an instance *is* is the game's business: the engine loads its model
  and hands the game a `KEK_LevelInstance` (the same, with a model handle);
  `game_main_enter_` in `game.c` goes through them and makes a grunt, a
  pickup or a pyramid of each by `class_name`, and ignores classes it does
  not know. A new kind of thing is a new class name in `level.h`, instances
  of it in `level.c` and a branch in `game.c`. Params are integers, so a
  coordinate in one is in steps of a quarter (`GAME_LEVEL_STEPS_PER_UNIT`):
  a grunt's are the far end of its patrol.
- **What is drawn**: `kek_level_draw(e, &level)` after `kek_3d_begin_view`
  walks from the camera's room through every open portal on screen, and
  draws those rooms only; `level.seen[room]` then says which were. A room
  that cannot be seen through a portal costs nothing. Nothing inside a room
  hides anything: a pillar does not.
- **Closed doors**: `level.portals[GAME_PORTAL_HALL].closed = 1` and the
  rooms behind are not drawn. The door itself is yours, a model drawn there
  and a box in `level.solids` you move.
- **The rule** for whoever edits `level.c`: everything visible from inside a
  room is that room's own or is seen through one of its portals; anything
  else can vanish when its portal leaves the screen. The simplest way: give
  each room walls of its own, back to back with the neighbour's, cut a hole
  through both and put the portal where the walls meet. Where one wall is
  shared, as in `level.c`, the doorway's tunnel (jambs, lintel and floor)
  belongs to the room whose wall it is, its floor is cut out of the floor
  that runs under it, and the portal sits at the tunnel's far end, as large
  as the opening of the room beyond. `kek_level.h` has the details.
- **Seeing what was culled**: Tab outlines where each room behind a portal
  can show and lists the rooms drawn; Tab again draws every room
  (`level.see_all`), to tell a missing room from a visibility bug.
- `kek_level_add_solid(&level, box)` adds a box that blocks, for props.
- **Lights** (`GAME_LIGHTS` in `level.c`) are baked into the level when the
  exporter writes it: `kek_file_level_bake` traces each point light against
  the level's own brushes and stores a brightness per vertex, shadows
  included, which the game draws for nothing however many lights there are.
  A light is a position, a brightness (1 lights a wall it faces up close
  fully) and a radius it fades to nothing over, linearly; keep it in the
  air, a quarter clear of every brush. `GAME_AMBIENT` is what no light
  reaches (0 = the palette's darkest shade, not black). Shadows are soft and
  as fine as the grid: a vertex every `KEK_LEVEL_GRID` (4) units on every
  side the light varies across, none added where it does not, so a pillar's
  shadow shows as a dark patch a few units across, not a sharp edge. A
  level that wants it finer sets `lighting.grid` in the exporter (2 halves
  the patch and nearly doubles the triangles again). The bake picks the cuts
  and the file stores them; the game never decides them again. More light
  means more triangles: the template's level goes from about 420 to about
  900.
- **Models in a room take its light**: the bake works out a direction,
  brightness and ambient for each room from its lights, and
  `kek_entity_draw_level(e, ents, n, &level)` draws each entity in its
  room's, and in its room's fog (grunts in `enemy.c`); for things that are
  not entities, `kek_level_light_room(e, &level, room)` and
  `kek_level_fog_room(e, &level, room)` before the draw and the old
  `e->light` back after (pickups and pyramids in `game.c`; sprites, below, do it themselves in
  `kek_sprite_draw_level`). A level with no bake keeps the light set in
  `enter`.
- Only four shading levels exist with the default palette: gradients are
  dither between them, smooth from a distance, a fine pattern close up.
  Warm materials go grey-blue in the dark rows until the game has a palette
  with ramps of its own.

Things to know when editing `level.c`:
- Brushes that only touch leave no gap; brushes that stop short do, and
  you see the sky through it. Run floors under doorways. Where a corner of
  one brush lies on the edge of another's side (a doorway's floor on the
  long edge of the hall's, a wall's top on the ceiling's), the level build
  cuts that side there (`kek_brush_model_joined`), so the seam does not
  crack; it costs triangles, about half as many again in `level.c`. A side
  takes at most `KEK_BRUSH_SIDE_JOINS` (60) such corners.
- Coordinates are best kept on a grid of 0.25; corners land within a
  thousandth of where they are put, and a point on such a grid lands on
  exactly the same spot in every room's model.
- Watch the counts: `KEK_LEVEL_ROOMS_MAX` (128), `KEK_LEVEL_PORTALS_MAX`
  (256), `KEK_LEVEL_SOLIDS_MAX` (1024), the engine's model table (64 by
  default, `KEK_desc.models`), `GAME_ASSET_BUDGET`, and the instances
  `game.c` has room for (`GAME_INSTANCES_MAX`, 32; more and the load fails
  with `KEK_FILE_LEVEL_TOO_MANY`). When a room does not fit, the HUD says
  so.

**Collision** (`kek_collide.h`), all against an array of `KEK_AABB` the game
owns, so a door is a box the game moves:
- `kek_move_aabb(boxes, n, &body, delta, step_height)` moves a box as far as
  it can: y, then x, then z, stopping just short of what is in the way
  (`KEK_MOVE_SKIN`) and sliding along it. Returns `KEK_MOVE_GROUND`,
  `_CEILING`, `_HIT_X`, `_HIT_Z`, `_STEPPED`. With `step_height` above 0 and
  the body on the ground, it climbs anything up to that high: stairs are
  boxes. Nothing tunnels, however fast.
- `kek_ray_aabbs(boxes, n, origin, dir, max_t, &hit)` finds the nearest box
  along a ray: shots, line of sight, what the crosshair is on. `hit.t`,
  `hit.point`, `hit.normal`, `hit.index`.
- `kek_aabb_overlap(a, b)` for triggers and pickups. Touching is not
  overlapping.
- Boxes do not rotate: a turned prop collides as the box around it (see the
  pyramid in `game.c`).

Collision is a pass over every box, `level.solids` and `level.solids_count`.

**The player** (`player.c`) is a 0.6 × 1.6 × 0.6 box with gravity, a jump
of about 1.0 and a 0.35 step, moved through `level.solids` every update in
steps of at most 1/60 s, so a jump is as high at 10 fps as at 60. Its
numbers are the `GAME_PLAYER_*` defines at the top.

To check movement, script it headless and read the bottom HUD line, which
prints the feet position, `ground`/`air` and the distance the crosshair ray
hit. For example, from the spawn to the top of the stairs:

```sh
./build/Debug/game_headless --frames 200 --hold d:0-20 --hold w:21-80 --hold a:81-101 --hold w:102-199 --shot top.png --scale 2
```

## Animation, entities and what they hold

An animated model (making one is in the `kek-models` skill) has **clips**
(`walk`, `attack`, `death`), **events** on their frames (`step`, `hit`) and
up to 8 **tags**, points like `hand_r` that move with every frame. Frames
are shared by every instance; what an instance is playing is its own
`KEK_AnimState`.

The **entity pass** (`kek_entity.h`) keeps the drawing side of a thing in
the world in one struct: model, `KEK_Transform3D`, the clip it plays, and up
to two models hung on its tags. The array is the game's, fixed size, slots
with `KEK_MODEL_HANDLE_INVALID` skipped:

```c
KEK_Entity ents[4];                                   /* in the scene struct */
kek_entity_init(&ents[0], grunt, transform);
kek_entity_attach(e, &ents[0], "hand_r", club);       /* the club swings with the clip */
kek_entity_play(e, &ents[0], "walk");
/* update: */ n = kek_entity_step(e, ents, 4, dt_seconds, events, 8);
/* render: */ kek_entity_draw(e, ents, 4);
```

In a level, an entity carries the room it stands in, `ent.room`, and the
pass skips those in rooms the camera cannot see. Keep the room up to date
as it moves, with the room it was in as the hint, and draw after the level:

```c
/* update: */ ents[i].room = kek_level_locate(&level, ents[i].transform.position, ents[i].room);
/* render: */ kek_level_draw(e, &level);
              kek_entity_draw_level(e, ents, 4, &level); /* seen rooms, each in its light */
```

`kek_entity_draw_seen(e, ents, 4, level.seen, level.rooms_count)` is the
same without the rooms' light.

An entity in no room (`KEK_ENTITY_NO_ROOM`, what `kek_entity_init` gives)
is always drawn. Things that are not entities can check `level.seen[room]`
themselves, as the pickups in `game.c` do.

Each `KEK_EntityEvent` says which entity's clip passed which event, so
`hit` lands a blow on the right frame without frame numbers in game code.
A clip that does not loop sets `anim.finished` on its last frame and holds
it: what follows (back to walking, staying dead) is the game's to decide.
What an entity *is* to the game — health, state, where it walks — goes in
the game's own struct at the same index; `src/enemy.c` is the example, two
grunts that patrol, chase, swing and die (F strikes), each in its room. For one model without
the entity pass, `kek_anim.h` has the pieces: `kek_anim_step`,
`kek_anim_frame`, `kek_3d_draw_model_frame`, and `kek_anim_tag` for where
to draw a held model.

## Sprites

A sprite (`kek_sprite.h`) is a picture from an atlas drawn at a point in the
world, scaled by its distance, hidden by what is nearer and shaded and fogged
as its room is: dust, sparks, smoke, muzzle flashes, barrels, bushes, torches,
pickups, and Doom-style enemies with eight views. It is one scaled rectangle
of pixels at one depth, so it costs a divide, not two triangles' setup and
a transform: **for anything that is a flat picture, use a sprite, not a
model**. A model is for what has to be seen from every side and turn with the
camera in 3D, or move its parts: the grunt and its club.

**Making them.** Paint frames as PNGs in palette colours (alpha 0 is
nothing), describe them in a JSON, and convert with kek's
`scripts/sprite_to_ksf.py`: sprites, frames (a PNG, a rectangle of a sheet, a
strip of cells, or another frame mirrored), each frame's pivot (`"feet"` for
what stands, `"center"` for an effect), clips (`first`, `steps`, `fps`,
`loop`, `directions` 1 or 8, events), pixels to a metre (`ppm`: the world
size) and `orientation`: `upright` stands on the world's vertical (turning
only about Y), `facing` is always square to the screen. The converter packs
the frames on a 4-pixel grid into one power-of-two atlas, quantises to the
engine's palette (or `--palette FILE`) as `bmp_to_kif.py` does and writes
`assets/x.ksf` and the atlas it names. `art/make_sprites.py` is the template's whole pipeline: it
draws `dust` and `potion` with Pillow and runs the converter; run it again
after changing it, `python3 art/make_sprites.py` (`--kek DIR` or `$KEK_DIR`
names kek's tree). Keep the atlas small: it is in the arena.

**Using them.** A `KEK_SpriteSet` is the file's contents, a value in a scene
struct like the level; the atlas is a KIF loaded by name, so it lives by arena
marks as textures do (a set after the release of its mark draws nothing). A
`KEK_Sprite` is one in the world: the set, which sprite, a position (its
pivot), `yaw` for eight-view ones, `scale`, a clip and `flags`
(`KEK_SPRITE_HIDDEN`, `_FULLBRIGHT` for flashes, `_DITHER_50` and `_DITHER_25`
translucency by a screen-space dither, `_UPRIGHT`/`_FACING` to override the
orientation). The array is the game's, and an empty slot (no set) is skipped:

```c
KEK_SpriteSet effects;  KEK_Sprite puffs[8];             /* in the scene struct */
kek_file_sprite_load(e, "sprites.ksf", &effects);        /* after the arena mark */
kek_sprite_init(&puffs[i], &effects, kek_sprite_set_find(&effects, "dust"), at);
kek_sprite_play(&puffs[i], "puff");  puffs[i].flags = KEK_SPRITE_DITHER_50;
/* update: */ kek_sprite_step(puffs, 8, dt_seconds, events, 8);  /* events like entities' */
              if (puffs[i].anim.finished) puffs[i].set = 0;      /* gone */
/* render, after kek_level_draw, before the sky: */
              kek_sprite_draw_level(e, puffs, 8, &level);
```

`kek_sprite_draw_level` lights each sprite by its room's baked brightness
and fogs it by its room's mode, as `kek_entity_draw_level` does, so a sprite
has to know its room (`sprite.room`, from `kek_level_locate`; none is always
drawn); `kek_sprite_draw_seen` skips unseen rooms only, `kek_sprite_draw`
draws all. `enemy.c`'s dust (a facing, half-dithered puff that plays once on a
grunt's `step` event and frees its slot) and `game.c`'s potions (an upright
sprite on the floor: `kek_aabb_overlap` against the player's body, then its
slot is cleared) are the two patterns.

Limits worth knowing: a sprite is drawn at **one depth**, its pivot's, nudged
a quarter of its width nearer so that its feet stay out of the floor; it does
not intersect walls. An upright sprite under a pitched camera is shortened by
where its top and bottom project to but stays vertical on screen (it does not
lean). A set holds 16 sprites, 256 frames, 64 clips and 64 events. Fully
fogged and behind-the-near-plane sprites are dropped, not cut. A
translucent sprite writes no depth. The light's direction does not matter to
one, only the room's brightness.

## Audio

Audio uses `kek_audio.h` (software push-mixer `KEK_Audio`, voices, 3D listener,
and `KEK_AudioSettings`), `kek_file_sound.h` (`.ksb` sound banks), `kek_music.h`
(the tracker player) and `kek_file_music.h` (`.kmu` songs).

- **Mixer ownership.** The platform layer owns `KEK_Audio` and attaches it
  to the engine via `kek_audio_attach(&e, &audio)` (so `KEK_MEMORY_SIZE` does
  not grow and headless runs need no audio device). Game code calls
  `kek_audio_play_bank*` and `kek_audio_set_listener_camera(e->audio, &cam)`
  safely even when `e->audio` is `NULL`.
- **`[audio]` in `kek.cfg`**: `enabled`, `rate` (11025|22050), `channels`,
  `bits`, `voices`, `sfx_volume`, `music_volume`, and `blaster`, an opaque
  hardware string for DOS in the syntax of the `BLASTER` environment
  variable (`blaster = A220 I5 D1 H5 T6`). kek only carries it
  (`KEK_AudioSettings.blaster`), so a game that rewrites `kek.cfg` keeps it;
  there is no menu item for it.
- **DOS sound** (`platform/dos/platform_dos_sb.c`) is a Sound Blaster
  playing an auto-init DMA ring the main loop tops up once a frame from
  `kek_audio_mix` (and advances with `kek_audio_skip` on underrun resync so
  music tempo holds across slow frames); the IRQ handler only acknowledges
  the card. The card
  decides the format: an SB16 (DSP 4.x) plays 16-bit stereo, an SB Pro or
  SB 2.0 (DSP 2.01 to 3.x) 8-bit mono, whatever `channels` and `bits` say;
  `rate` and `enabled` are honoured. The settings are `blaster` in
  `kek.cfg` if not empty, else the `BLASTER` variable, else `A220 I5 D1
  H5`. No card, an older DSP or any failure means a silent game, not an
  error. Heard in 86Box on an SB16 and an SB Pro 2; not yet on a real
  card.
- **Sound banks (`assets/sounds.ksb`).** Load after an arena mark via
  `kek_file_sound_load(e, "sounds.ksb", &bank)`, and clear the bank after
  `kek_arena_release(e, mark)` (which also stops any active voices pointing
  into the released arena block).
- **Making sounds.** Describe WAV inputs or procedural `sfxr` presets in
  `art/sounds.json` and convert with kek's stdlib-only
  `scripts/wav_to_ksb.py` (or `python3 art/make_sounds.py [--kek DIR]`).
  Supports `pcm8`, `pcm16`, and 4-bit `adpcm` (IMA-ADPCM). The template
  uses `pcm8`: ADPCM is half the size but is decoded as it plays, and on a
  486DX2-66 four ADPCM voices at 22050 Hz stereo take 6.7 ms of a 30 fps
  frame against 4.0 ms for PCM8 ones; 8-bit samples are also what an SB
  Pro plays anyway.
- **Music (`assets/music.kmu`).** A tracker song, played by the mixer itself:
  nothing to step from `update`, and the same on DOS, SDL3 and the browser,
  because its clock is the frames mixed (a tick is `rate * 2.5 / BPM`
  frames), not the game's. It has channels of its own, 4 to 8, that sound
  effects never take, mixed with the voices under `music_volume` (and panned
  L R R L, a quarter across, on a stereo output). Load it after the arena
  mark and play it from an order position; it stops by itself when the mark
  is released, as a voice does:

  ```c
  KEK_Song music;                                          /* in the scene struct */
  if (kek_file_music_load(e, "music.kmu", &music) == KEK_FILEMUSIC_OK)
      kek_music_play(e->audio, &music, 0 /* order */, 1 /* loop */);
  kek_music_pause(e->audio);  kek_music_resume(e->audio);  /* the Escape menu does */
  kek_music_fade(e->audio, 0 /* percent */, 1500 /* ms */, 1 /* then stop */);
  kek_music_queue(e->audio, 8);                            /* switch at the next bar */
  kek_music_order(e->audio); kek_music_row(e->audio);      /* where it is, -1 if stopped */
  ```

  Every call is a no-op on a NULL `e->audio`, as under the headless runner.
  The template plays its one song from the start, looping, and pauses it
  under the Escape menu. `kek_music_queue` is how one song has more than one
  mood: write the parts in one `.mod`, each ending in a `B` that loops it on
  itself, and queue the other part's first order when the game's state
  changes (a grunt starts hunting); the switch comes at the next pattern
  boundary (the row-64 wrap, a `B` or a `D`), with whatever is sounding left
  to ring, so short patterns make a short wait. The menu's `Music Volume` is
  `music_volume` in `kek.cfg`.
- **Making music.** Write a ProTracker `.mod` in any tracker (OpenMPT,
  MilkyTracker, ...) with 4 to 8 channels and convert it with kek's
  stdlib-only `scripts/mod_to_kmu.py song.mod assets/music.kmu`. Most of
  ProTracker's commands play (the list, and what it does not play, is in
  kek's `docs/formats.md`, KMU), and the result sounds as libopenmpt plays
  the `.mod` (checked side by side on six modules). The whole song is in the
  arena: the template's is 103 KB. Its source is `art/music.mod`, a public
  domain module by Drozerix; `art/CREDITS.md` says where it came from, and
  a song you bring in gets a line there too. After changing it, run
  `python3 <kek>/scripts/mod_to_kmu.py art/music.mod assets/music.kmu`.

## What the engine does not have yet

- **A level editor.** A level is written in C (`level.c`) and exported to
  `.klf` by the build.
- **Gamepad and joystick.** Not yet wired.
- **A ceiling as sky.** Quake's sky brushes, a ceiling that shows the sky
  through it, are not there: a room is open to the sky by having no
  ceiling.
- **Dynamic light.** Baked light does not move: a muzzle flash or an
  explosion cannot light the walls yet.

## Rules

- C99 in `src/`, `-Wall -Wextra -Wpedantic` clean. `-DKEK_WERROR=ON` makes
  warnings errors.
- Function-local helpers are `static` and end in `_` (`game_make_floor_`);
  names starting with `_` are reserved by the standard.
- Mind the target: a few hundred visible triangles a frame, no per-pixel work
  in game code, no `double` in hot loops.
