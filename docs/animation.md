# Animation

Status: **decided, not built.** The choices below were made on 2026-11-29;
the implementation goes in the order of [Plan](#plan). What is still open is
marked as such.

## Decisions

| Question | Decision |
| --- | --- |
| Storage | Vertex frames (Quake's MDL/MD2): faces, UVs and colours once, positions per frame |
| How characters are built | Rigid parts, PS1 style: separate pieces that each move whole. No weight painting, no deforming skin. The format does not care, so a deforming mesh stays possible for a character that needs it |
| Motion | Stepped: the nearest frame, no interpolation. Clips are authored at the rate they are meant to be seen at |
| Attachments | Up to 8 tags per model: a named point with an orientation per frame |
| Events | Clips mark frames with short names; the runtime reports the ones a step passed over |
| File | KMF version 2, one file per model; version 1 keeps loading as one frame |
| Pipeline | One exporter running inside Blender, `scripts/blender_to_kmf.py`, for static and animated models alike. `obj_to_kmf.py` stays for OBJ that does not come from Blender |
| Game | First person. A visible body is for much later and would add a little to every frame |
| Load | Up to about 8 enemies in view at peak, but not a budget to design to: hordes may come, through LOD and sprites (see [Crowds](#crowds-later)) |

## What has to be true

- Characters walk, run, idle, attack, flinch and die; a death holds its last
  frame. Instances of one model play their own clips at their own times.
- On a Pentium 100 a vertex costs ~630 cycles to transform, project and fog
  (the demo's cat: 316 vertices, 2.0 ms; BACKLOG, Tier 2). Animation adds
  nothing per pixel or per triangle, and as little as it can per vertex.
- No allocation, no OS: frames live in the arena with the model and come in
  through `KEK_AssetProvider`.
- Models are made by agents in Blender through MCP: the export is a script,
  its errors are plain text, and the result is checked headless.

## Rigid parts, stored as vertex frames

A character is modelled as separate pieces — head, torso, pelvis, upper and
lower arms and legs — that overlap at the joints the way PS1 characters did.
Each piece is its own mesh object in Blender, parented to a bone or animated
as an object; nothing is weight-painted.

At export the pieces are evaluated at every frame and written as one mesh
with one vertex array per frame. The engine draws a character in one call,
whatever it is made of, and does not know what a part or a bone is. The same
path takes a deforming mesh if one is ever wanted: the exporter samples
whatever Blender shows.

Why not rigid parts at run time (a transform per part, drawn separately): a
dozen draws per character, each with its own set-up and none big enough for
the per-model frustum test (16 vertices), and a skeleton in the engine by
another name. Vertex frames cost memory instead, and memory is the cheaper of
the two here: a 200-vertex character with 40 frames is 24 KB.

## Frames

- A byte an axis, **with a box per frame** (MD2's per-frame scale and
  offset): a crouch and a death fall change the box a lot, and one box for
  all poses would waste most of the 256 steps on every frame. 24 bytes a
  frame.
- Two bytes an axis (`KEK_MODEL_WIDE_VERTS`) remains for a model that needs
  it; nothing animated is level-sized.
- Frames are counted in 16 bits.
- Stepped drawing picks one frame and reads its vertices where the static
  path reads the model's: no extra cost per vertex at all.

## Clips and events

A clip is a **name** (up to 15 characters), its **first frame**, **count**,
**frames per second** and **mode**: loop, or once and hold the last frame.
What follows a once clip — back to idle, into walk — is game logic: the clip
reports that it finished.

An **event** is a frame of a clip and a short name: `step`, `hit`, `fire`.
Advancing an instance returns the events it passed over, so a game reacts to
`hit` on the right frame without frame numbers in its code, and sounds can
hang on the same events once there is audio.

## Tags

Up to **8** per model, each a name (`hand_r`, `hand_l`, `head`, `muzzle`)
with a position and an orientation per frame. The runtime gives a tag's
transform for an instance's current frame combined with the instance's own,
so a held weapon is drawn with one call. Tags are for things that hang and
change: weapons, held items, effects at a muzzle. The parts of a character
are not tags; they are baked into its frames.

## Run-time API, sketched

```c
/* What an instance plays. Lives in the game's entity, not the model. */
typedef struct KEK_AnimState {
    uint16_t clip;
    float time;       /* seconds into the clip */
    uint8_t finished; /* a once clip reached its last frame */
} KEK_AnimState;

typedef struct KEK_AnimEvent {
    uint16_t clip;
    uint16_t frame;
    char name[16];
} KEK_AnimEvent;

int  kek_anim_clip(const KEK_model* m, const char* name);   /* index, or -1 */
void kek_anim_play(KEK_AnimState* s, uint16_t clip);        /* from the start */
/* Advances by dt seconds; writes the events passed over, returns how many. */
int  kek_anim_step(const KEK_model* m, KEK_AnimState* s, float dt,
                   KEK_AnimEvent* events, int max_events);
uint16_t kek_anim_frame(const KEK_model* m, const KEK_AnimState* s);
void kek_3d_draw_model_frame(KEK_engine* e, KEK_model* m, uint16_t frame,
                             KEK_Transform3D transform);
int  kek_anim_tag(const KEK_model* m, uint16_t frame, const char* tag,
                  KEK_Transform3D parent, KEK_Transform3D* out);
```

`kek_3d_draw_model` keeps working and draws frame 0. The entity pass from
Tier 4 — a model, a transform, a `KEK_AnimState`, what hangs on which tag —
comes with this or right after.

## File format

**KMF version 2**: the version 1 header and body (texture name, the first
frame's vertices, faces, UVs, colours), then frames 1 onward (a box and the
vertices each), clips, events and tags, each a counted table of fixed-size
records like the rest of KMF. Specified in [formats.md](formats.md) when
step 2 of the plan lands. Version 1 files load as one frame and no clips.

## The Blender side

`blender --background art/grunt.blend --python <kek>/scripts/blender_to_kmf.py -- assets/grunt.kmf`

It runs on the saved file, without MCP or an open Blender, so it behaves the
same for the author, an agent and CI. It writes KMF directly with Python's
`struct`; textures still go through `bmp_to_kif.py` on the host, where Pillow
is. It does the right-handed conversion and the `pal_<N>` colours itself.

Conventions in the `.blend`, checked by the exporter with messages that say
what to fix:

- the model is a **collection** named `kek_<model>`; every mesh object in it
  is a part and is merged at export;
- one **Action per clip**: the Action's name is the clip's name and its frame
  range is the clip's frames. Custom properties on the Action: `kek_loop`
  (default true), `kek_fps` (default the scene's rate);
- **pose markers** in an Action are the clip's events;
- **empties named `tag_<name>`** in the collection are the tags;
- with no Actions, the model is static: one frame of the scene as it is.

`game_model_view --clip NAME` writes a clip as a filmstrip, its frames in a
row from the front and again from the side, and prints frame counts, the
model's memory and the boxes. The `kek-models` skill grows a section on
animating, with the conventions above.

## Crowds, later

Not built now, but nothing above may rule it out:

- **Shared frames**: frames belong to the model, not the instance, so a horde
  of one model costs memory once. Each instance still transforms its own
  vertices: a software renderer has no instancing that saves that.
- **LOD**: a simpler model at distance, chosen per instance by its depth, 40–60
  triangles instead of 200.
- **Sprites**: the farthest enemies as pictures, Doom's way, a frame per
  angle, rendered from the model itself by the viewer. At 320×200 the
  difference at distance is a few pixels, and a sprite costs a blit.
- **A visible body** for the player, much later, would add a fixed cost to
  every frame.

## Plan

1. **A prototype asset**: an agent builds a low-poly person from rigid parts
   in Blender (~150 triangles), with walk, attack and death clips, a `hit`
   event and a `hand_r` tag, following `kek-models` and the conventions
   above. Its numbers check the frame budget and the conventions on
   something real before any format is fixed.
2. `blender_to_kmf.py` writing KMF version 2 (static models first, then
   frames, clips, events, tags) and the loader reading it, tested on
   hand-written files the way version 1 is.
3. `kek_3d_draw_model_frame`, `KEK_AnimState`, clips and events.
4. `game_model_view --clip`, and the skill's animation section.
5. Tags and attached models; the entity pass; an enemy in the template.

## Still open

- Whether `obj_to_kmf.py` is kept once the Blender exporter covers static
  models: yes for OBJ from elsewhere, decided; whether anything else uses it
  is not known.
- Sprite and LOD details, when crowds come.
