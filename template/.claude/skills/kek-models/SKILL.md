---
name: kek-models
description: Make or change a 3D model or texture for this kek game in Blender through the Blender MCP server, export it, convert it to KMF/KIF and check it as the engine draws it. Use for any prop, character, pickup, weapon or decoration that goes into assets/ — not for level geometry, which is brushes in src/level.c. Holds the engine's hard limits (triangle budgets, palette, one texture, a byte an axis, orientation) and the tested export pipeline; the game's own look comes from ART_DIRECTION.md.
---

# Models for a kek game

kek draws a 320×200 frame in 256 palette colours on a Pentium-class budget,
flat shaded, one shade per face. Blender's viewport shows none of that: smooth,
full colour, right-handed. A model is only done when it looks right in
`game_model_view`, the engine's own picture of it.

## 1. Read the art direction first

`ART_DIRECTION.md` at the root of the game repository is the game's look: its
palette ranges, triangle budgets per kind of asset, texture sizes, proportions,
mood. It overrides the defaults below wherever it is stricter. If it is missing
or still the template's stub, ask the user for the decisions it lists instead of
inventing a style, and write the answers into it.

## 2. Hard limits (the engine's, not taste)

| | Limit | Why |
| --- | --- | --- |
| Triangles | Defaults: pickup 6–40, prop 8–80, character or enemy 80–250, view weapon 30–120. A whole frame is a few hundred *visible* triangles | A Pentium 100 draws a 300-triangle room at ~20 fps; small triangles cost their rows, not their pixels |
| Colour | Palette indices only. Untextured faces take the index from a material named `pal_<N>` | Every colour in kek is an index into the 256-entry palette |
| Texture | At most one per model, sides powers of two, 16–64 px (1024 max), painted in palette colours, no alpha | One texture handle per model; power-of-two sides take the fast span loop; nothing on a model is transparent |
| Shading | Flat, one shade per triangle, from one directional light plus ambient | Normals and smoothing are ignored; vertex colours do not exist |
| Precision | A byte an axis inside the model's box: the step is the box size / 255 | Detail under two steps collapses; a 2 m model steps by 8 mm |
| Counts | 65,535 vertices, faces and UVs | 16-bit indices in KMF |

Level-sized geometry (rooms, floors, walls) is not a model: it is brushes in
`src/level.c`, with two bytes an axis and collision built in.

## 3. Space and orientation

- 1 unit is 1 metre. The player is 1.6 tall, eyes at 1.45, steps 0.35.
- In Blender: Z up, the model's front facing **−Y** (Blender's Front view looks
  at it), its own left on +X. Origin at the bottom centre, the feet: the engine
  places a model by that origin.
- After conversion with `--right-handed`, the front faces kek's **+Z**, which is
  where a character walks at yaw 0, and nothing is mirrored.
- Apply rotation and scale before exporting. One object per model: join the
  parts.

## 4. Workflow

**Blender through MCP.** Look before touching: `get_objects_summary`. Build each
asset in its own collection; never delete or change objects you did not make
without asking. The MCP runs any Python you send, with no real sandbox.

1. **Block out** with primitives at real size. Count triangles as you go:

   ```python
   import bpy
   o = bpy.data.objects["crate"]
   d = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
   tris = sum(len(p.vertices) - 2 for p in d.polygons)
   ```

   No subdivision, no bevels past one segment, no modifiers left unapplied
   that add geometry. Spend triangles on the silhouette; the texture carries
   the rest.

2. **Colour** untextured parts with materials named `pal_<N>`: `pal_12`, not
   "red". The converter writes index N exactly. Material colours (`Kd`, the
   Principled Base Color) are only matched approximately, so do not rely on
   them; set the base colour to the palette colour only so the viewport is
   readable.

3. **Texture**, if the model needs one: an image of power-of-two sides, every
   pixel a palette colour, on an Image Texture node with interpolation
   `Closest`, into the Principled Base Color. A palette index's exact RGB, from
   kek's scripts on the host (Blender's own Python cannot import them):

   ```sh
   cd <kek>/scripts && python3 -c "from kek_palette import load_palette; P = load_palette('path/to/palette.kpf'); print(P[77])"
   # or for the engine's default palette:
   cd <kek>/scripts && python3 -c "from kek_palette import DEFAULT_PALETTE_888 as P; print(P[77])"
   ```

   Pixels not in the palette are refused unless `--nearest` is passed, which
   then maps them to the nearest index; exact is better. What Blender shows on
   a face is what kek shows: UV orientation needs no correcting.

4. **Save the source** as `art/<name>.blend` in the game repository. The
   `.kmf`/`.kif` are build output of it.

5. **Export** the model only, from Blender, with these settings (tested):

   ```python
   # Deselect through the view layer: context.selected_objects and
   # select_all skip hidden objects, which the export would still take.
   for x in bpy.context.view_layer.objects:
       x.select_set(False)
   o.select_set(True)
   bpy.context.view_layer.objects.active = o
   bpy.ops.wm.obj_export(
       filepath="/abs/path/art/export/crate.obj",
       export_selected_objects=True,
       forward_axis="NEGATIVE_Z", up_axis="Y",
       export_triangulated_mesh=True,
       export_materials=True, export_uv=True, export_normals=False,
       path_mode="ABSOLUTE",
   )
   ```

6. **Convert**, on the host:

   ```sh
   python3 <kek>/scripts/obj_to_kmf.py art/export/crate.obj assets/crate.kmf --right-handed
   # with a texture: add --convert-texture (writes assets/<image>.kif next to it)
   # with a game palette: add --palette assets/palette.kpf
   ```

   `--right-handed` is not optional for Blender output: without it the model
   draws inside out. `<kek>` is the engine's source tree: `KEK_DIR` in
   `build/CMakeCache.txt`.

7. **Look at it in the engine**, and fix in Blender until it is right:

   ```sh
   cmake --build build
   ./build/Debug/game_model_view assets/crate.kmf --out /tmp/crate.png
   # with a game palette: add --palette assets/palette.kpf
   ```

   It prints triangles, texture size and the box in metres, and writes eight
   views labelled `front +Z`, `right +X` and so on; read the PNG. Check: the
   front is where it should be, nothing is inside out (you would see inner
   faces), the triangle count is in budget, the size is right, small parts
   did not collapse, the silhouette reads at this size. `--views 4`,
   `--pitch 0` or `--pitch 60` and `--scale 2` help. Then in the game:
   `kek_file_model_load(e, "crate.kmf")` and a headless shot.

## 5. Texturing a shaped model

Boxes can take a texture per side. Anything shaped — a head, a hand, a
creature — needs an unwrap, and the painting is done on pictures of the model,
not on the unwrap. Tested on `demo/art/head.blend` (72 triangles, 64×64) and
a whole character, `demo/art/grunt.blend` (248 triangles).

0. **Texture only where there is a drawing.** A face, a logo, buttons and a
   belt need texels; a sleeve, trousers, boots do not: give those faces a
   `pal_<N>` material, per face where one part has both (a forearm and its
   hand). Flat faces cost no atlas and draw faster, and the parts that are
   textured get more of the 64×64. Only the textured parts are unwrapped and
   packed together.

1. **Unwrap.** Mark seams where nobody looks: down the back of the head,
   round the crown, under the chin, the inside of arms and legs. Then
   `bpy.ops.uv.unwrap(method="ANGLE_BASED", margin=0.03)` and
   `bpy.ops.uv.pack_islands(margin=0.04, rotate=False)`; name the layer
   `atlas`. Several parts sharing the atlas: select them all, one edit mode,
   `average_islands_scale`, then pack. A margin under 0.04 of a 64-pixel
   atlas lets the engine catch a neighbouring island's pixel at the edges.
   Give the head more of the atlas than its size says (scale its islands
   ~1.6× before packing): the grunt's head gets about 36×36 texels.

2. **Check the unwrap with a checker.** Make a 64×64 image of 8-pixel cells in
   palette colours with a light mark in each cell's corner, put it on the
   model, export, convert, and look at it in `game_model_view`. Cells that
   stretch, shear or flip show where to move a seam. Fix it before painting:
   paint follows the unwrap.

3. **Paint by projection.** `scripts/blender_turnaround.py` (run it with
   `runpy` through MCP, see its docstring):
   - `make_template(obj, png, ...)` draws the model's front, side and back
     silhouettes on one sheet at a fixed scale, with guide lines;
   - the sheet is painted over the silhouettes: by the author in any pixel
     editor, or from a generated turnaround laid on top and reduced to the
     palette; only palette colours, flat fills, the light comes from the
     engine;
   - `project(obj, sheet, atlas_png, ...)` bakes the sheet into the atlas
     along the unwrap, nearest pixel, colours exact.

   Both sides take the one side view, so asymmetric details (a scar on one
   cheek) go in by touch-up. A view has one colour where two surfaces overlap
   in it — the neck and the shoulders' edge, an arm and the torso, in the
   side view — so paint those places so both can take it, or keep them apart
   by height. Pass the list of textured parts to both functions; the template
   is drawn in the rest pose.

4. **Touch up** the atlas: in Blender's Texture Paint, painting on the model
   itself, or in a pixel editor on the 64×64 image. Keep to the palette.

5. **Look with and without light.** `game_model_view --ambient 1` shows the
   texture as painted; the default shows it lit (pass `--palette
   assets/palette.kpf` if the game uses a custom palette). If the shadowed side
   turns grey or blue, that is the palette, not the texture: shading darkens a
   colour to the nearest darker palette entry, and VGA's default palette has
   no dark skin or warm browns. A game with characters needs its own
   palette with ramps for its materials (see `ART_DIRECTION.md`): author a
   ramp JSON spec and build `assets/palette.kpf` (plus optional `--bmp` strip
   and `--png` swatch sheet) with `scripts/make_palette.py`, then pass
   `--palette assets/palette.kpf` to `obj_to_kmf.py`, `bmp_to_kif.py`,
   `sprite_to_ksf.py`, `make_sky.py`, `blender_to_kmf.py`, and
   `game_model_view`.

## 6. Animating

Characters are rigid parts, PS1 style: separate mesh objects, each parented
to a bone of one armature, nothing weight-painted. The exporter bakes every
frame into the model, so the engine draws a character in one call. Reference:
`demo/art/grunt.blend` (kek's tree), 248 triangles, three clips.

- **Conventions** (what `scripts/blender_to_kmf.py` reads):
  - the model is a collection `kek_<name>`: its meshes are the parts, its
    armature the rig;
  - one **Action per clip**, named as the clip (15 characters at most), its
    frame range the clip's frames; custom properties `kek_fps` (e.g. 10) and
    `kek_loop` (true for walk and idle, false for attack and death);
  - **pose markers** in an Action are events (`step`, `hit`, `fire`), at
    their frame within the clip;
  - the rest pose is frame 0, what a model drawn without a clip shows.
- **Rotating bones**: for bones pointing down (arms, legs) with roll 0, a
  positive rotation about X swings the tip backwards, so a stride or a raised
  arm is negative and a knee bends positive; for bones pointing up, positive
  X tilts forward. Probe a new rig once before keying it.
- **Keep it on the floor**: after keying, check every frame's lowest point
  (the evaluated parts' world z) and move the root bone by the difference;
  the exporter warns past 5 mm. Stepped clips at 8–12 fps read well at
  320×200.
- **Export**, headless on the saved file (clean PATH: a pyenv or uv python3
  first on PATH can hijack Blender's Python):

  ```sh
  PATH=/usr/bin:/bin blender --background art/grunt.blend \
      --python <kek>/scripts/blender_to_kmf.py -- assets/grunt.kmf --collection kek_grunt
  # add --palette assets/palette.kpf if the model's texture uses a custom palette
  ```

  or through MCP: `runpy.run_path("<kek>/scripts/blender_to_kmf.py")["export"](path, collection=..., palette=...)`.
  It does the axes, winding, `pal_<N>` colours and the atlas's KIF itself;
  static models go through it too (a collection without a rig).
- **Check every clip**: `game_model_view assets/grunt.kmf --clip walk` draws
  the clip as a filmstrip, framed once so nothing jumps, events labelled.
- **In the game**: an entity (`kek_entity.h`, as `src/enemy.c` does):
  `kek_entity_init`, `kek_entity_play(e, &ent, "walk")`, `kek_entity_step`
  over the array each update (events come back with whose they are),
  `kek_entity_draw` in render. By hand it is `kek_anim_play`, `kek_anim_step`,
  `kek_3d_draw_model_frame(e, m, kek_anim_frame(m, &s), t)`.

## 7. Held things: tags

A weapon in a hand is its own model drawn on the character's **tag**, a
point with an orientation on every frame, so it swings with the clip without
being part of it. Reference: `tag_hand_r` in `demo/art/grunt.blend` and the
club in `demo/art/club.blend` (kek's tree).

- **On the character**: an empty named `tag_<name>` (`tag_hand_r`,
  `tag_muzzle`) in the `kek_<name>` collection, parented to the bone it
  follows (parent type Bone), at the grip: in the middle of the fist. At
  most 8 a model; the exporter refuses more. Its scale is ignored. Leave
  it unrotated in the rest pose unless the held thing should sit at an
  angle: its axes are the held model's axes.
- **The held model**: its own `.blend` and collection, built **at the
  origin** with the grip there and the empty's axes as its own: on an
  unrotated empty, what it points with goes along Blender's -Y (the
  character's front). Set `kek_floor = False` on its collection, since a
  held thing is centred on its grip, not stood on the floor. Export it like
  any static model. The club is four boxes and 48 triangles in `pal_<N>`
  colours; a weapon seen in the hand of a 320×200 enemy needs little more.
- **Check it held**: `game_model_view assets/grunt.kmf --clip attack
  --attach hand_r=club.kmf` draws the club on the tag through the clip.
  The exporter lists the tags it wrote, the viewer prints where each is.
- **In the game**: `kek_entity_attach(e, &ent, "hand_r", club)`, and
  `kek_entity_draw` draws it; by hand, `kek_anim_tag(m, frame, "hand_r",
  transform, &out)` and draw the held model at `out`.

## 8. Not yet

- **Several textures on one model.** One image per model; the exporter
  refuses a second.
