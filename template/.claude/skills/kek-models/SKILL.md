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
   cd <kek>/scripts && python3 -c "from bmp_to_kif import ENGINE_PALETTE_888 as P; print(P[77])"
   ```

   Pixels not in the palette are refused unless `--nearest` is passed, which
   then maps them to the nearest index; exact is better. What Blender shows on
   a face is what kek shows: UV orientation needs no correcting.

4. **Save the source** as `art/<name>.blend` in the game repository. The
   `.kmf`/`.kif` are build output of it.

5. **Export** the model only, from Blender, with these settings (tested):

   ```python
   bpy.ops.object.select_all(action="DESELECT")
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
   ```

   `--right-handed` is not optional for Blender output: without it the model
   draws inside out. `<kek>` is the engine's source tree: `KEK_DIR` in
   `build/CMakeCache.txt`.

7. **Look at it in the engine**, and fix in Blender until it is right:

   ```sh
   cmake --build build
   ./build/Debug/game_model_view assets/crate.kmf --out /tmp/crate.png
   ```

   It prints triangles, texture size and the box in metres, and writes eight
   views labelled `front +Z`, `right +X` and so on; read the PNG. Check: the
   front is where it should be, nothing is inside out (you would see inner
   faces), the triangle count is in budget, the size is right, small parts
   did not collapse, the silhouette reads at this size. `--views 4`,
   `--pitch 0` or `--pitch 60` and `--scale 2` help. Then in the game:
   `kek_file_model_load(e, "crate.kmf")` and a headless shot.

## 5. Not yet

- **Animation.** KMF stores one pose; there is no animated model format yet.
  Move rigid parts as separate models until there is. An OBJ carries the mesh
  as it is shown at export, so an armature or shape keys are baked into
  whatever pose they are in: export in the rest pose.
- **Several textures on one model.** The converter keeps the first and gives
  the other faces their face colours, with a warning.
