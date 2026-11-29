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

- `--frames N` runs N updates and renders at a fixed `--dt` (default 1000/30 ms).
- `--hold KEY:A-B` holds a key through frames A..B; `KEY:A` taps it on frame A;
  `KEY` holds it all run. Keys: letters, digits, `space enter escape tab
  backspace up down left right lshift rshift lctrl rctrl lalt ralt f1..f12`.
- `--shot N:PATH` writes frame N; `--shot PATH` the last frame. `--scale 2` or
  `3` makes text readable.
- Each shot prints a CRC-32 of the frame. Same arguments, same CRC: use it to
  check a refactor changed nothing, without opening images.

After any change that affects what is drawn, take a shot and look at it.
`ctest --test-dir build` runs the smoke test (30 frames walking forward).

`./build/Debug/game_sdl` is the same game in a window, for a human.

## Layout

| Path | What |
| --- | --- |
| `src/game.h` | Frame size, asset memory budget, `game_init()` |
| `src/game.c` | The starting scene. Replace it; keep the patterns |
| `platform/main_sdl.c` | Window, keyboard, pacing. SDL3 |
| `platform/main_headless.c` | The headless runner above |
| `platform/platform_assets_fs.c` | Assets from files under a root directory |
| `platform/png_write.c` | Indexed PNG writer for the runner |
| `assets/` | Copied next to the executables on every build |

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

**Scenes.** A `KEK_scene` is a struct of callbacks: `enter`, `exit`,
`update(dt)`, `render`, plus optional `key_down`/`key_up`. Embed it as the
first member of your scene struct and cast. `kek_request_scene(e, &other.base)`
switches after the current update: `exit` of the old, `enter` of the new.

**Time.** `update` gets `dt` in **milliseconds**, clamped to 100. Multiply
speeds by `dt / 1000.f`.

**Input.** Poll in `update`: `kek_key_held(e, KEK_SCANCODE_W)`,
`kek_key_pressed` (went down since last update), `kek_key_released`. Each edge
is seen by exactly one update. Scancodes are in `kek_keyboard.h` (USB HID
numbering, same as SDL). There is no mouse or gamepad yet.

**Coordinates.** Y is up. At yaw 0 the camera looks down +Z, and +X is to the
right. A `KEK_camera` has `position`, `rotation` (radians, Euler), `fov` in
degrees, `near_plane`, `far_plane`; start from `KEK_DEFAULT_CAMERA`. For a
yaw/pitch camera, convert with `game_camera_rotation_` in `game.c`: plain
Euler angles roll once you pitch after turning.

**Drawing a frame.** `render` gets a frame cleared to palette index 0 with an
empty depth buffer. The order:

1. Background: `kek_2d_rect(e, (KEK_IVec2){0,0}, (KEK_IVec2){e->w, e->h}, sky)`.
2. `kek_3d_begin_view(e, &camera)` once per view.
3. `kek_3d_draw_model(e, model, (KEK_Transform3D){position, rotation, scale})`
   per object. Rotation is radians; scale is per axis, negative mirrors.
4. HUD last: `kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){x,y}, "text\nmore", color)`,
   `kek_2d_rect`, `kek_2d_line`, `kek_2d_circle`, `kek_2d_blit_texture`.
   2D draws neither test nor write depth, so anything drawn after 3D is on top.

**Colour.** Every colour is a palette index, 0..255. The default palette is
VGA's own: 0..15 the classic 16 colours (0 black, 1 blue, 2 green, 4 red, 7
light grey, 8 dark grey, 9 light blue, 10 light green, 12 light red, 14
yellow, 15 white), 16..31 a grey ramp from black to white, then rings of 24
hues at falling brightness and saturation; 77 is the sky blue the template
uses. kek's `scripts/palette_to_bmp.py` writes it as a 256×1 BMP strip, to
load into an image editor as the palette to paint textures with.
`kek_set_palette` changes the palette; textures and face colours are indices
into whatever palette is current.

**Light and fog.** `kek_3d_set_light(e, direction, ambient)`: one
directional light, fixed in the world, plus ambient 0..1 (1 switches shading
off). Shading is flat, one shade per face, dithered. `kek_3d_set_fog(e, start,
end)` and `kek_3d_set_fog_color(e, index)` fade by view depth.

**Models.** `kek_model_create(e, verts, faces, uvs, flags)` with
`KEK_MODEL_FACE_COLORS` (a palette index per face) and/or `KEK_MODEL_FACE_UVS`
(a texture). Fill positions through `kek_model_quantise(m, positions)`, then
`faces`, `face_colors` or `uvs` + `face_uvs`, then `m->texture`. See
`game_make_floor_` and `game_make_pyramid_`. Things to know:
- Faces are triangles, **clockwise as seen from the side that shows**; the
  other side is culled. A face that vanishes is wound the wrong way.
- Vertices are stored as a byte per axis inside the model's bounding box: a
  model 64 units across has quarter-unit steps. Build big levels from several
  models, not one.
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
`kek_file_image_load(e, "wall.kif")`, paths relative to `assets/`. Converters
are in kek's `scripts/` and need Python 3 with Pillow:

```sh
python3 <kek>/scripts/obj_to_kmf.py model.obj assets/model.kmf --convert-texture
python3 <kek>/scripts/bmp_to_kif.py --nearest texture.bmp assets/texture.kif
```

KIF images are up to 1024×1024. `--nearest` maps colours to the nearest
palette entry instead of refusing ones that are not in it.

## What the engine does not have yet

Write these in the game for now, in plain C over fixed arrays:

- **Entities.** Keep an array of structs with a model handle and a
  `KEK_Transform3D` and draw them in a loop, as the starting scene does.
- **Collision.** Axis-aligned boxes and a sphere or box for the player are
  enough for rooms. Resolve one axis at a time so the player slides along
  walls.
- **Animation.** No vertex animation. Move rigid parts as separate models.
- **Levels.** No level format yet. Build levels in code from boxes, or export
  pieces from Blender to OBJ and convert them.
- **Audio, mouse, gamepad.** None. Audio would go in `platform/` through SDL3.

## Rules

- C99 in `src/`, `-Wall -Wextra -Wpedantic` clean. `-DKEK_WERROR=ON` makes
  warnings errors.
- Function-local helpers are `static` and end in `_` (`game_make_floor_`);
  names starting with `_` are reserved by the standard.
- Mind the target: a few hundred visible triangles a frame, no per-pixel work
  in game code, no `double` in hot loops.
