# On-disk formats

Every format here is little-endian, with no alignment padding beyond what is
written out explicitly as `reserved`. The engine reads headers with a single
`read(sizeof(hdr))` straight into a C struct, so the struct layout *is* the
format; the static asserts next to each struct are what keep a compiler from
quietly changing it. The Python writers under [`scripts/`](../scripts) carry the
same layout as a `struct.Struct` format string, and the two have to be edited
together — there is nothing that checks them against each other. KLF is the
exception: its writer is the library's own, in C, over the same structs, and
the round-trip tests in [`test_file_level.c`](../tests/test_file_level.c) hold
it to the loader.

Floats are IEEE-754 binary32. Nothing converts byte order or float
representation on load; a big-endian target needs a conversion pass, not a
wider assert.

Colours are never stored as RGB. Every colour in every format is an index into
the engine's 256-entry palette (`KEK_palette_item`, three bytes of 0..63 VGA DAC
values — see [`kek_palette.h`](../kek/include/kek_palette.h)).

| Format | Extension | Magic | Version | Reader | Writer |
| --- | --- | --- | --- | --- | --- |
| Model | `.kmf` | `KMDL` | 1, 2 | [`kek_file_model.c`](../kek/kek_file_model.c) | [`obj_to_kmf.py`](../scripts/obj_to_kmf.py) (1), [`blender_to_kmf.py`](../scripts/blender_to_kmf.py) (2) |
| Image | `.kif` | `KIMG` | 1 | [`kek_file_image.c`](../kek/kek_file_image.c) | [`bmp_to_kif.py`](../scripts/bmp_to_kif.py) |
| Level | `.klf` | `KLVL` | 1 | [`kek_file_level.c`](../kek/kek_file_level.c) | `kek_file_level_write` in the same file; the template's [`level.c`](../template/src/level.c) is an exporter over it |
| Palette | `.kpf` | `KPAL` | 1 | [`kek_file_palette.c`](../kek/kek_file_palette.c) | [`make_palette.py`](../scripts/make_palette.py) |
| Sound bank | `.ksb` | `KSND` | 1 | [`kek_file_sound.c`](../kek/kek_file_sound.c) | [`wav_to_ksb.py`](../scripts/wav_to_ksb.py) |
| Song | `.kmu` | `KMUS` | 1 | [`kek_file_music.c`](../kek/kek_file_music.c) | [`mod_to_kmu.py`](../scripts/mod_to_kmu.py) |
| Sprites | `.ksf` | `KSPR` | 1 | [`kek_file_sprite.c`](../kek/kek_file_sprite.c) | [`sprite_to_ksf.py`](../scripts/sprite_to_ksf.py) |

The extension and the magic disagree on purpose: the magic is four bytes of a
readable word, the extension is short. A reader checks the magic and ignores the
name it was opened under.

---

## KMF — model

### Header, 20 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KMDL"`, not NUL-terminated |
| 4 | 2 | `version` | 1, or 2 with animation (see [Version 2](#version-2-frames-clips-events-and-tags)). Anything else is refused |
| 6 | 2 | `flags` | see below |
| 8 | 2 | `vertices_count` | 1..65535, must be non-zero |
| 10 | 2 | `faces_count` | 1..65535, must be non-zero |
| 12 | 2 | `normals_count` | 0 when the file stores none |
| 14 | 2 | `uv_count` | 0 when the model is untextured |
| 16 | 2 | `reserved` | written as 0 |
| 18 | 1 | `texture_name_size` | bytes of the name that follows, *including* its NUL. 0 when there is none |
| 19 | 1 | — | padding, written as 0 |

`flags`:

| Bit | Name | Meaning |
| --- | --- | --- |
| 0 | `HAS_FACE_COLORS` | a palette index per face is appended at the end |
| 1 | `HAS_TEXTURE` | the model has UVs and names a `.kif` to load |

### Body, in this order

1. **Texture name** — `texture_name_size` bytes, the last of which must be
   `\0`. Absent when the size is 0. It is a path resolved by the same
   `KEK_AssetProvider` the model came from, not a path relative to the model.
2. **Vertices** — `vertices_count` × 12 bytes, each `float x, y, z`.
3. **Normals** — `normals_count` × 12 bytes, same shape, unit length. The
   engine shades flat and reads past them; see below.
4. **UVs** — `uv_count` × 8 bytes, each `float u, v`.
5. **Faces** — `faces_count` × 18 bytes. A face is three vertices, each of
   which is three `uint16` indices in the order `vertex`, `normal`, `uv`.
   `0xFFFF` means "no index" for `normal` and `uv`; there is no such thing as a
   face vertex without a position.
6. **Face colours** — `faces_count` × 1 byte, only when `HAS_FACE_COLORS` is
   set. One palette index per face.

Faces are triangles. The exporter triangulates; the format has no other
primitive.

### What the loader refuses

Beyond the magic and the version: a zero vertex or face count; a file that,
staged and then built into a model, needs more than the engine's arena has
free — there are no per-model limits beyond that and the `uint16_t` counts; a
texture name whose last
byte is not `\0` — its length needs no check, since a one-byte field cannot
describe a name the 256-byte buffer will not hold; a file that ends early at
any point; a face vertex index at or past `vertices_count`; a normal index that is
neither `0xFFFF` nor below `normals_count`; a UV index that is neither `0xFFFF`
nor below `uv_count`, when `HAS_TEXTURE` is set; `HAS_TEXTURE` with no texture
name; and a texture name that fails to load as a KIF.

Note the consequence of the normal rule: with `normals_count == 0`, every face
vertex has to say `0xFFFF`, because no index is below zero.

### What the loader does, not what the file says

- **Normals are not kept.** Their indices are checked as above, and the
  normals themselves are read past without being staged: a `KEK_model` has no
  normals, because flat shading derives a face's normal from its vertices at
  draw time. They stay in the format for smooth shading, should it come, and
  cost the file 12 bytes each, not the engine.
- **Vertices are quantised to a byte an axis.** The loader takes the box
  around them and keeps each vertex as the nearest of 256 steps across it,
  with the box's corner and step size as the model's `offset` and `scale`, as
  Quake's MDL stored them. A vertex comes back within half a step, 0.2% of
  the model's size along that axis; the file keeps full floats.
- **UVs stay indexed.** All `uv_count` of them are kept as the file has them,
  and each face keeps its three indices into them, so `uvs` is sized by
  `uv_count` and `face_uvs` by `faces_count`. Without `HAS_TEXTURE` neither
  is kept.
- **A corner without a UV stays without one.** Its index is `0xFFFF`, which is
  `KEK_MODEL_UV_NONE`, and a face with such a corner is drawn in its colour
  rather than quietly sampling the corner of the texture.
- **The texture is loaded by name, and shared.** It goes through
  `kek_file_image_load`, which returns the live texture already loaded from
  the same path, byte for byte, if there is one: every KMF naming one KIF,
  and a `.klf`'s `TEXS`, draw with one texture, read once. No model owns it:
  `kek_model_destroy` leaves it, and it lives until a release to an arena
  mark taken before it was loaded (`kek_file_image.h`). A clone shares the
  handle.

### Version 2: frames, clips, events and tags

Version 2 is version 1 with animation ([animation.md](animation.md)). The
header's `version` is 2, and right after the 20-byte header comes:

**Animation header, 8 bytes**

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 2 | `frames_count` | at least 1 |
| 2 | 2 | `clips_count` | |
| 4 | 2 | `events_count` | |
| 6 | 2 | `tags_count` | at most 8; 0 in files written before tags, which load as before |

Then the version 1 body unchanged — its vertices are frame 0 — and after the
face colours:

7. **Frames 1 onward** — `frames_count - 1` times `vertices_count` × 12 bytes,
   the same vertices in the next pose. Faces, UVs and colours are shared.
8. **Clips** — `clips_count` × 32 bytes:

   | Offset | Size | Field | Notes |
   | --- | --- | --- | --- |
   | 0 | 16 | `name` | NUL-terminated, NUL-padded |
   | 16 | 2 | `first_frame` | |
   | 18 | 2 | `frames_count` | at least 1; `first_frame + frames_count` ≤ the model's frames |
   | 20 | 4 | `fps` | float, above 0, at most 1000 |
   | 24 | 1 | `flags` | bit 0: loops |
   | 25 | 1 | — | 0 |
   | 26 | 2 | `first_event` | |
   | 28 | 2 | `events_count` | `first_event + events_count` ≤ the model's events |
   | 30 | 2 | — | 0 |

9. **Events** — `events_count` × 20 bytes: `name` (16, NUL-terminated,
   NUL-padded), `frame` (`uint16`, within the clip whose range holds it,
   below that clip's `frames_count`), 2 bytes of 0.
10. **Tags** — `tags_count` × 16 bytes: `name`, NUL-terminated, NUL-padded,
    not empty, no two the same.
11. **Tag frames** — `frames_count` × `tags_count` × 48 bytes, frame by
    frame, the tags in order within each: where the tag is on that frame,
    in kek's space.

    | Offset | Size | Field | Notes |
    | --- | --- | --- | --- |
    | 0 | 12 | `position` | 3 floats |
    | 12 | 36 | `rotation` | 9 floats, row-major (`KEK_Mat3`): a point p in the tag's own space is at `position + rotation · p` |

    The rotation is a matrix rather than angles because the engine only
    ever uses it multiplied into an instance's matrix; why, and what it
    costs, is in `kek_model.h` at `KEK_model_tag_frame`.

The loader refuses, beyond what version 1 refuses: a `frames_count` of 0,
a name with no NUL in its 16 bytes, a clip or event range past its table,
an fps that is not a number in (0, 1000], an event on a frame its clip does
not have, more than 8 tags, an empty or repeated tag name, a tag position
or rotation entry that is not finite, a rotation whose rows are not of
length 1 and at right angles within 1/100 or whose determinant is not
positive (a scale, a shear or a mirror), and a file that ends early. Each frame is quantised into its own
box, as frame 0 is (`KEK_model.frames`).

---

## KIF — image

### Header, 16 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KIMG"`, not NUL-terminated |
| 4 | 2 | `version` | 1 |
| 6 | 2 | `width` | non-zero |
| 8 | 2 | `height` | non-zero |
| 10 | 1 | `encoding` | 0 = raw, 1 = RLE |
| 11 | 5 | `reserved` | written as 0 |

The loader bounds the image only by whether `width * height` bytes fit in the
engine's arena. The writer caps each dimension at 1024.

### Body

**Encoding 0, raw.** `width * height` bytes, one palette index per pixel, row
by row from the top. The loader also checks the file is at least
`16 + width * height` bytes before reading.

**Encoding 1, RLE.** Pairs of bytes, `(count, value)`, read until
`width * height` pixels have been produced. `count` is 1..255 — a zero count is
refused, since it would encode nothing and could loop forever — and a run that
would carry the total past `width * height` is refused rather than truncated.
Runs are not bounded by row: a run may cross from the end of one row into the
next.

Nothing writes encoding 1 today. `bmp_to_kif.py` always emits raw; the decoder
is there because the format is meant for a machine where texture memory is
the expensive thing.

### What the loader does, not what the file says

- **A KIF is loaded once a path.** The texture keeps the path it was loaded
  from, in its own arena block; a load of a path a live texture came from,
  byte for byte, returns that texture without reading anything. KMF, KLF
  and a game's own calls all load through it, so they share.
- **A texture loaded by name lives by arena marks.** `kek_texture_destroy`
  refuses it, since whoever else loaded the path holds the same handle; a
  release to a mark taken before the load takes it. Found by a load after
  a mark, it was loaded before that mark, so the release leaves it.

---

## KSF — sprite set

Pictures for [`kek_sprite.h`](../kek/include/kek_sprite.h): named sprites
whose frames are rectangles of one atlas, with clips over them, as a model's
clips are over its frames. The atlas is a KIF of its own, named by path, so
that it is read once however many sprite sets and models name it.

### Header, 16 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KSPR"`, not NUL-terminated |
| 4 | 2 | `version` | 1. Anything else is refused |
| 6 | 2 | `sprites_count` | 1..16 |
| 8 | 2 | `atlas_width` | what the frames are laid out for: a power of two, 4..1024 |
| 10 | 2 | `atlas_height` | likewise |
| 12 | 1 | `transparent` | the palette index that is not drawn: a property of how the sheet is used, not of the picture, so it is not the KIF's |
| 13 | 1 | `atlas_name_size` | bytes of the atlas's path that follow, *including* its NUL; at least 2 |
| 14 | 2 | — | written as 0 |

Then the **atlas path**, `atlas_name_size` bytes, the last of them `\0`, resolved
by the same `KEK_AssetProvider` as the file, and then for each of the
`sprites_count` sprites, in this order: its header, its frames, its clips,
its events.

### Sprite header, 32 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 16 | `name` | NUL-terminated, NUL-padded, not empty, no two the same in the file |
| 16 | 4 | `pixels_per_metre` | float: how large a pixel of the art is in the world. Finite, above 0, at most 4096 |
| 20 | 1 | `flags` | bit 0: FACING, else UPRIGHT (below) |
| 21 | 1 | — | 0 |
| 22 | 2 | `frames_count` | at least 1 |
| 24 | 2 | `clips_count` | |
| 26 | 2 | `events_count` | |
| 28 | 4 | — | 0 |

**UPRIGHT** sprites stand on the world's vertical: trees, barrels, enemies,
pickups. **FACING** sprites are always square to the screen: sparks, smoke,
flashes. A game may override either per sprite instance.

### Frames, `frames_count` × 16 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 2 | `x` | of the rectangle in the atlas, in pixels from the left |
| 2 | 2 | `y` | from the top |
| 4 | 2 | `w` | at least 4 |
| 6 | 2 | `h` | at least 4 |
| 8 | 2 | `pivot_x` | `int16`: the point the sprite is placed by, in the rectangle's pixels as the atlas has them, 0 to `w`, the far edge included |
| 10 | 2 | `pivot_y` | 0 to `h`: the feet of a thing that stands, the middle of an effect |
| 12 | 1 | `flags` | bit 0: MIRROR, drawn turned right to left. The pivot is not turned in the file: it is where it is in the unmirrored rectangle, and the draw turns it with the rest |
| 13 | 3 | — | 0 |

`x`, `y`, `w` and `h` are all **multiples of 4**, and the rectangle lies
inside the atlas. The grid is for later: an atlas of half the size, for a
machine short of memory, divides every rectangle by two, and the grid keeps
them whole through two halvings. A converter pads each frame to it with the
transparent index.

Two frames may name the same pixels: that is how Doom drew the right side of
a monster from the left, a mirror frame pointing at the rectangle of the one
it mirrors.

### Clips, `clips_count` × 32 bytes

The same fields as a KMF clip, with the byte KMF writes as 0 at 25 saying how
many views the clip has.

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 16 | `name` | NUL-terminated, NUL-padded |
| 16 | 2 | `first_frame` | within the sprite's frames |
| 18 | 2 | `frames_count` | **steps**, at least 1: what the playhead counts |
| 20 | 4 | `fps` | float, above 0, at most 1000 |
| 24 | 1 | `flags` | bit 0: loops |
| 25 | 1 | `directions` | 1, or 8 |
| 26 | 2 | `first_event` | within the sprite's events |
| 28 | 2 | `events_count` | `first_event + events_count` ≤ the sprite's events |
| 30 | 2 | — | 0 |

A clip of 1 direction has a frame a step. A clip of 8 is Doom's: each step
has 8 frames, one for each side the camera can see the thing from, and the
frame for step `s` and direction `d` is `first_frame + s * 8 + d`, so the clip
covers `first_frame` to `first_frame + frames_count * directions - 1`. The
directions are numbered from the front round to the thing's left: 0 front, 1
front-left, 2 left, 3 back-left, 4 back, 5 back-right, 6 right, 7 front-right;
5, 6 and 7 are usually the mirrors of 3, 2 and 1. A sprite without clips shows
its frame 0.

### Events, `events_count` × 20 bytes

As a KMF's: `name` (16, NUL-terminated, NUL-padded), `frame` (`uint16`: a
**step** of the clip whose range holds this event), 2 bytes of 0.

### What the loader refuses

Beyond a file that ends early at any point: a wrong magic or a version other
than 1; no sprites or more than 16; an atlas whose width or height is not a
power of two from 4 to 1024; an atlas path that is too short or whose last
byte is not `\0`; a sprite whose name is empty, has no NUL or is the name of
an earlier one, whose size is not a finite number above 0 and at most 4096,
or that has no frames; more than 256 frames, 64 clips or 64 events in all
(`KEK_SPRITE_FRAMES_MAX` and its neighbours: a loaded set is a value with
fixed tables); a frame that is empty, is not on the 4-pixel grid, lies
outside the atlas, or has a pivot outside its own rectangle; a clip with no
steps, with a name without a NUL, with `directions` other than 1 or 8, whose
steps times directions run past the sprite's frames, whose fps is not a
number in (0, 1000], or whose events run past the sprite's; an event with a
name without a NUL or on a step its clip does not have; an atlas that does
not load as a KIF; and an atlas that loads but is not the size the header
says. `kek_file_sprite_load` says which, as a `KEK_FileSpriteError`.

### What the loader does, not what the file says

- **The atlas is loaded by name, and shared.** It goes through
  `kek_file_image_load`: a model or a level naming the same KIF, or another
  sprite set, holds the same texture, read once, and no sprite set destroys
  it. It lives until a release to an arena mark taken before it was loaded,
  as every texture loaded by name does.
- **The set is a value the game owns**, copied out of the file into fixed
  tables (16 sprites, 256 frames, 64 clips, 64 events across the whole set),
  not an arena object. What lives by marks is the atlas: after a release a set
  keeps its frames but its atlas handle is stale and it draws nothing.
- **A refused file leaves nothing behind**: the set is cleared and the arena
  is as it was, an atlas read and then found to be the wrong size included.
- Clip and event indices stay relative to their sprite, as the file has them;
  a sprite's clips are played as `KEK_AnimTable` over its own run of the
  set's tables (`kek_sprite_table`), the same player as a model's.

---

## KLF — level

What [`kek_level_build`](../kek/include/kek_level.h) is given — rooms of brush
groups and volumes, portals, the spawn — with textures and models named by
path instead of by handle, plus the level's instances: the things placed in
it, which the game makes sense of by class name. The structs are in
[`kek_file_level.h`](../kek/include/kek_file_level.h).

The file is a header, a directory and sections. A section is an array of
fixed-size records under a four-byte tag, and the directory says where each
starts, how many records it has and how large each is. That is what lets the
format grow without a version bump:

- **A section the loader does not know is skipped**, wherever it is. Baked
  light came that way: five sections an older loader skips, loading the
  level unlit ([below](#baked-light)).
- **A record larger than the loader's is read for what it knows**, and the
  rest stepped over: a later version appends fields to the end of a record.
- **A record smaller than the loader's is refused.** Version 1 is the first,
  so a smaller record is a broken file; a later loader reading a version 1
  file supplies defaults for the fields it appended.
- **A reserved byte, written as 0 and not read, can become a field** whose 0
  means what files without it meant. A room's flags came that way.

The version changes only for what an older reader would get wrong.

### Header, 12 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KLVL"` |
| 4 | 2 | `version` | 1. Anything else is refused |
| 6 | 2 | `sections_count` | directory entries, at most 64 |
| 8 | 4 | `reserved` | written as 0, not checked |

### Directory, 16 bytes an entry, right after the header

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `tag` | not NUL-terminated |
| 4 | 4 | `offset` | from the start of the file |
| 8 | 4 | `count` | records |
| 12 | 4 | `record_size` | bytes a record |

Every entry, known or not, has to lie inside the file. The writer writes the
first eight sections below in this order, empty ones too, each straight
after the last, then `LITE` when there are lights and the other four of
baked light when there is a bake; the loader takes them in any order and
needs only `SPWN`. A section that is missing has no records.

| Tag | Record | Bytes | Limit | |
| --- | --- | --- | --- | --- |
| `STRS` | a byte | 1 | 16384 | the string table; `record_size` must be exactly 1 |
| `TEXS` | path | 4 | 64 | KIF textures |
| `MODS` | path | 4 | 64 | KMF models |
| `ROOM` | room | 148 | 128 (`KEK_LEVEL_ROOMS_MAX`) | |
| `BRSH` | brush | 28 | 1024 (`KEK_LEVEL_SOLIDS_MAX`) | every brush is a solid |
| `PORT` | portal | 32 | 256 (`KEK_LEVEL_PORTALS_MAX`) | |
| `SPWN` | spawn | 16 | exactly 1 | |
| `INST` | instance | 64 | the capacity the caller gives | |
| `LITE` | light | 24 | 256 (`KEK_LEVEL_LIGHTS_MAX`) | what the bake was given; checked, not kept |
| `BAKE` | bake | 12 | exactly 1 | present: the level is lit |
| `CUTS` | a byte | 1 | 1024, one a brush | `record_size` must be exactly 1 |
| `SHAD` | a byte | 1 | 1048576 (`KEK_FILE_LEVEL_SHADES_MAX`) | one a vertex; `record_size` exactly 1 |
| `RLIT` | room light | 20 | 128, one a room | |

`0xFFFF` in an index field means none.

### Records

**Path**, in `TEXS` and `MODS`: a `uint32` offset into `STRS`, to a string
that is not empty and whose NUL is inside the table. Paths are resolved by
the provider the level came from, as a KMF names its texture.

**Box**, 24 bytes, inside the records below: `float min[3]`, `float max[3]`.

**Room**, 148 bytes:

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 96 | `volume` | 4 boxes; the first `volume_count` are the room's air |
| 96 | 48 | `groups` | 4 groups, one model each (below) |
| 144 | 1 | `volume_count` | 1..4 |
| 145 | 1 | `flags` | bit 0: open to the sky (`KEK_FILE_LEVEL_ROOM_SKY`); other bits 0, not read |
| 146 | 2 | — | 0 |

`flags` was a reserved byte, written as 0 and never read, when the format
came out. It holds the room's flags without a version bump or a section:
every file from before says 0, a closed room, which is what those levels
were, and a loader from before skips the byte and draws every room closed.
An open room is one without a ceiling, whose fog dissolves into the sky
([`kek_level.h`](../kek/include/kek_level.h), fog and the sky).

A **group**, 12 bytes:

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `brushes_first` | into `BRSH` |
| 4 | 2 | `brushes_count` | 0: no group; at most 1820 (`KEK_BRUSH_MODEL_MAX`) |
| 6 | 2 | `texture` | into `TEXS`, or `0xFFFF`: each brush its colour |
| 8 | 4 | `repeat` | float, world units a repeat of the texture; above 0 with a texture |

**Brush**, 28 bytes: a box (finite, `min` not above `max`), `color` (a
palette index, at 24), `sides` (at 25: `KEK_BRUSH_*` bits, 0 for all six, at
most 63), 2 bytes of 0. The writer lists every room's groups' brushes in
room and group order.

**Portal**, 32 bytes: `rect` (a box flat on one axis), `rooms` (2 × `uint16`
at 24, either order), `closed` (at 28, 0 or 1), 3 bytes of 0.

**Spawn**, 16 bytes: `position` (3 floats, where the player's feet start),
`yaw` (float, at 12).

**Instance**, 64 bytes:

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 16 | `class_name` | NUL-terminated, NUL-padded, not empty: what the thing is, to the game |
| 16 | 12 | `position` | 3 floats |
| 28 | 12 | `rotation` | 3 floats, radians, as `KEK_Transform3D` |
| 40 | 12 | `scale` | 3 floats |
| 52 | 2 | `model` | into `MODS`, or `0xFFFF` |
| 54 | 2 | `room` | into `ROOM`, or `0xFFFF` |
| 56 | 8 | `params` | 2 × `int32`, the game's to interpret |

### Baked light

What [`kek_level_bake_light`](../kek/include/kek_level.h) made of the
level's point lights: which brush sides it cut on the light grid, a
brightness per vertex of the cut models, and a light per room for the
models standing in it. `kek_level.h` has the light model; the file holds
the result, so the loader never traces a ray. All of `BAKE`, `CUTS`,
`SHAD` and `RLIT` or none of them: without `BAKE` the level loads unlit,
as a file written before light did, and `CUTS`, `SHAD` or `RLIT` without
it is refused. `LITE` may come alone, lights never baked.

The cut is stored, not only the bytes, because whether a side is lit
evenly enough to stay whole is a float decision that x87 and SSE builds
need not agree on; the loader reads the cuts and builds exactly the
vertices the baker shaded.

**Light**, 24 bytes: `position` (3 floats, finite), `brightness` (float at
12, at least 0), `radius` (float at 16, above 0), 4 bytes of 0.

**Bake**, 12 bytes: `grid` (float, above 0: the step of the world-aligned
grid the sides were cut on), `ambient` (float at 4, 0..1, what the bake was
given), 4 bytes of 0.

**Cuts**: a byte a brush, as many as `BRSH` has and in its order, the
sides cut on the grid in `KEK_BRUSH_*` bits, at most 63.

**Shades**: a byte a vertex, 255 the colour as it is and 0 the darkest row
of the shading table, for every room's groups' models in room and group
order (the order of `BRSH`), each model's vertices in the order
`kek_brush_model_lit` makes them: brush by brush, its built sides in the
order of the `KEK_BRUSH_*` bits, each side's own vertices (a cut side's
lattice row by row along its first edge, then cell by cell the points of
its edges and the middles its fans add; a whole side its polygon, then its
middles). The count has to be exactly what the cuts make of the geometry.

**Room light**, 20 bytes: `direction` (3 floats, finite: where the light
travels, zero for none), `ambient` (float at 12, 0..1) and `brightness`
(float at 16, 0..1), as `kek_3d_set_light` and
`kek_3d_set_light_brightness` take them.

### What the loader refuses

Beyond the magic, the version and more than 64 sections: a directory or any
section that runs past the end of the file; a section it knows given twice or
with records smaller than its own; a `STRS` whose records are not one byte; a
`SPWN` without exactly one record, or none; a count past its limit; a path
that is not a string of the table; a texture that does not load as a KIF or a
model that does not load as a KMF; a room whose volume count is not 1..4 or
whose group's brushes run past `BRSH` or past 1820, or names a texture past
`TEXS`; a brush not finite, with `min` above `max` or `sides` above 63; a
portal `closed` above 1; a spawn not finite; an instance whose class is empty
or unterminated, whose model or room is past its table and not `0xFFFF`, or
whose transform is not finite; baked light that does not fit (half a bake,
`BAKE` given twice, `CUTS` not one a brush or `RLIT` not one a room, a
light, grid, ambient, cut or room light out of range, `SHAD` not exactly
the vertices the cuts make — counted before anything is loaded); and
whatever `kek_level_build` refuses (a box
not finite or inside out, a repeat not above 0 with a texture, a portal off
its rooms' volumes, the arena). Every refusal leaves the arena, the model
table and the texture table as they were, and says what and where
(`KEK_FileLevelError`, `KEK_Level.error_index`).

### What the loader does, not what the file says

- **Each model of `MODS` is loaded once**, however many instances use it,
  and each texture of `TEXS` once, however many groups do. A texture is
  loaded by name (KIF, above), so one that a model of the level, or
  anything before the level's mark, already loaded from the same path is
  shared rather than read again.
- **Everything is checked before anything is loaded**, so a bad file costs no
  texture or model loads.
- **Records are staged one at a time**, off the arena's high end, into what
  `kek_level_build` takes, and given back before the load returns; instances
  go straight into the caller's array, with the model a handle.

---

## KPF — palette

A 256-entry VGA DAC palette (`KEK_palette_item`, 6-bit 0..63 per channel) and
an optional precomputed shading table (`KEK_FilePalette_Header` in
[`kek_file_palette.h`](../kek/include/kek_file_palette.h)).

### Header, 12 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KPAL"`, not NUL-terminated |
| 4 | 2 | `version` | 1. Anything else is refused |
| 6 | 2 | `shading_levels` | 0 = no shading table stored; 1..64 = `shading_levels × 256` bytes follow |
| 8 | 4 | `reserved` | written as 0 |

### Body, in this order

1. **Palette** — `256 × 3 = 768` bytes (`KEK_palette_item[256]`: `r`, `g`, `b`
   per entry). Every channel must be `0..63` (VGA DAC 6-bit range).
2. **Shading table** — `shading_levels × 256` bytes, only when
   `shading_levels > 0`. Row `0` is the base colours (`0..255`), and each
   subsequent row maps each palette index to its darker shade index.

### What the loader refuses

Beyond a missing file, null arguments, a wrong magic or a version other than 1:
`shading_levels > 64`; a file whose size does not match `12 + 768 +
shading_levels * 256` (truncated or trailing bytes); and any palette entry with
a channel above `63`.

### What the loader does, not what the file says

- **Atomic on failure.** `kek_file_palette_read` stages the 768-byte palette
  (and any matching shading rows) in local buffers before writing the caller's
  outputs, so a refused file leaves `out_palette`, `out_shading`, `e->palette`
  and `e->shading_palette` untouched.
- **Precomputed shading when it matches, fallback otherwise.**
  `kek_file_palette_load` checks whether `shading_levels` equals
  `KEK_PALETTE_SHADING_LEVELS`: if it does, it installs the palette and passes
  the stored table directly to `kek_set_shading_palette` without recomputing;
  if `shading_levels` is 0 or a different count, it skips/validates the stored
  rows and calls `kek_set_palette`, which computes the shading table on the
  engine.

---

## KSB — sound bank

A bank of named sound effects for [`kek_audio.h`](../kek/include/kek_audio.h),
stored with their encoded sample payloads in one contiguous block
([`kek_file_sound.h`](../kek/include/kek_file_sound.h)).

### Header, 16 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KSND"`, not NUL-terminated |
| 4 | 2 | `version` | 1. Anything else is refused |
| 6 | 2 | `sounds_count` | 1..64 (`KEK_SOUND_BANK_MAX`) |
| 8 | 4 | `data_size` | bytes of audio payload following the entry table; must be non-zero |
| 12 | 4 | `reserved` | written as 0; anything else is refused |

### Entry table, `sounds_count` × 32 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 16 | `name` | NUL-terminated, NUL-padded, not empty, unique in the bank |
| 16 | 4 | `data_offset` | byte offset into the payload (`data_offset + byte_size <= data_size`) |
| 20 | 4 | `byte_size` | exact encoded payload size in bytes (below) |
| 24 | 4 | `sample_count` | at least 1 |
| 28 | 2 | `sample_rate` | 4000..48000 Hz |
| 30 | 1 | `codec` | `0` = PCM8, `1` = PCM16, `2` = IMA-ADPCM |
| 31 | 1 | `flags` | bit 0: loops (`KEK_SOUND_FLAG_LOOP`); all other bits must be 0 |

### Payload, `data_size` bytes

Concatenated mono sample streams, each starting at `data_offset` from the start
of the payload:

- **Codec 0 (`PCM8`)**: `sample_count` bytes, unsigned 8-bit (`128` = silence).
  `byte_size` must equal `sample_count`.
- **Codec 1 (`PCM16`)**: `sample_count` little-endian signed 16-bit samples.
  `byte_size` must equal `sample_count × 2`.
- **Codec 2 (`IMA_ADPCM`)**: 4-byte block header (`int16` `initial_predictor`
  little-endian, `uint8` `initial_step_index` in `0..88`, `uint8` `reserved`
  = `0`), followed by packed 4-bit IMA-ADPCM nibbles (low nibble first, then
  high nibble). Sample `0` is `initial_predictor`; sample `k >= 1` decodes
  nibble `k - 1` using the standard 89-entry IMA step table and 16-entry index
  table. `byte_size` must equal `4 + (sample_count / 2)`.

### What the loader refuses

Beyond a missing file, null arguments, a wrong magic, a version other than 1,
`sounds_count` outside `1..64`, `data_size == 0`, or non-zero `reserved`: an
entry whose `name` is empty, lacks a NUL in its 16 bytes, or repeats an earlier
name; `sample_count == 0`; `sample_rate` outside `4000..48000`; `codec > 2`;
unknown `flags` bits; `byte_size` not matching the codec formula; `data_offset`
or `data_offset + byte_size` past `data_size`; an insufficient arena; a file
that ends before `16 + sounds_count × 32 + data_size` bytes; and any
`IMA_ADPCM` entry whose payload header has `initial_step_index > 88` or
`reserved != 0`.

### What the loader does, not what the file says

- **Validated before allocating.** Header and all entries are checked before
  `kek_arena_alloc` takes `data_size` bytes; if the payload read or ADPCM
  header check fails afterwards, the block is freed and `*bank` is cleared so
  a failed load leaks zero arena bytes.
- **Arena-bound lifetime.** Every `KEK_Sound` in `*bank` carries the bank's
  `arena_block`; releasing an arena mark taken before `kek_file_sound_load`
  automatically stops any active voice playing from that bank.

---

## KMU — tracker song

A ProTracker module with its patterns unpacked into fixed cells, for the
player in [`kek_music.h`](../kek/include/kek_music.h)
([`kek_file_music.h`](../kek/include/kek_file_music.h)). Written by
[`mod_to_kmu.py`](../scripts/mod_to_kmu.py) from `.mod` files with 4, 6 or 8
channels (`M.K.`, `M!K!`, `FLT4`, `4CHN`, `6CHN`, `8CHN`); 15-sample
Soundtracker modules and `FLT8` are refused. All integers are little-endian,
unlike the `.mod`'s. The file is, in order: header, sample table, order list,
patterns, sample data.

### Header, 20 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 4 | `magic` | `"KMUS"`, not NUL-terminated |
| 4 | 2 | `version` | 1. Anything else is refused |
| 6 | 1 | `channels` | 4..8 |
| 7 | 1 | `samples_count` | 1..31 |
| 8 | 1 | `orders_count` | 1..128, the song length |
| 9 | 1 | `restart_order` | `< orders_count`; where a looping song starts again (the `.mod`'s restart byte, 0 if it was out of range) |
| 10 | 2 | `patterns_count` | 1..64 |
| 12 | 4 | `data_size` | bytes of sample data after the patterns |
| 16 | 4 | `reserved` | written as 0; anything else is refused |

### Sample table, `samples_count` × 40 bytes

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 22 | `name` | NUL-padded text, not interpreted |
| 22 | 1 | `finetune` | signed, -8..7 |
| 23 | 1 | `volume` | 0..64 |
| 24 | 4 | `data_offset` | into the sample data (`data_offset + length <= data_size`) |
| 28 | 4 | `length` | bytes; 0 for an empty slot |
| 32 | 4 | `loop_start` | 0 when there is no loop |
| 36 | 4 | `loop_length` | 0: plays once; else at least 2 and `loop_start + loop_length <= length` |

A slot a pattern can name but that holds nothing has `length` 0. Slots are
numbered from 1 in the cells; the table has the first `samples_count`.

### Order list, 128 bytes

`orders_count` pattern numbers, each `< patterns_count`, padded with zeros to
128. Positions in it, not pattern numbers, are what `kek_music_play` and
`kek_music_queue` take.

### Patterns, `patterns_count` × 64 rows × `channels` × 4 bytes

Pattern-major, then row, then channel. A cell is four bytes:

| Offset | Field | Notes |
| --- | --- | --- |
| 0 | `note` | 0 none, 1..36: C-1 .. B-3, the index into ProTracker's period table (1 is period 856, 13 is 428, 36 is 113) |
| 1 | `sample` | 0 none, else `1..samples_count` |
| 2 | `effect` | ProTracker's command, 0..15 (`E` keeps its sub-command in `param`) |
| 3 | `param` | the two nibbles; effect 0 with param 0 is no effect |

### Sample data, `data_size` bytes

Signed 8-bit PCM, as in the `.mod`, played at the Amiga's PAL rate for the
note's period (`3546895 / period` Hz). A looping sample is cut where its loop
ends: nothing past it is ever played.

### What the converter does to the module

Patterns the order list does not use are dropped and the rest renumbered in
order of first use, the order list is cut at the song length, a period that
is not in the table becomes the nearest note, a sample of one word or less is
an empty slot, `E0x` (the Amiga filter) and `EFx` (invert loop) become no
command, and a `.mod` that uses more than 64 patterns is refused. Finetune
changes the period by the table of `kek_music.c` (finetune 0 is ProTracker's
row, the others that row scaled by 2^(-finetune/96), not ProTracker's
hand-set values).

### What the player plays

Commands `0` arpeggio, `1` and `2` portamento, `3` tone portamento, `4`
vibrato, `5` and `6` their volume-slide combinations, `7` tremolo, `8` panning
(a stereo output only), `9` sample offset (with memory), `A` volume slide,
`B` position jump, `C` set volume, `D` pattern break, `F` speed (1..31) and
tempo (32..255 BPM), and `E1` `E2` fine portamento, `E4` `E7` vibrato and
tremolo waveform (sine, ramp, square; waveform 3, random in ProTracker, is a
square, and +4 does not restart on a note), `E5` finetune, `E6` pattern loop,
`E9` retrigger, `EA` `EB` fine volume slide, `EC` note cut, `ED` note delay,
`EE` pattern delay. `E3` (glissando) is read and ignored, as are `E0`, `E8`
and `EF`. `F00` stops the song; a `B` past the last order ends it as the
order list running out does. A stereo output pans a 4-channel song L R R L
with the far side at a quarter; mono ignores panning.

### What the loader refuses

A missing file, null arguments, a wrong magic or version, a count outside its
range, a `restart_order` that is not an order, non-zero `reserved`; a sample
with a finetune or volume out of range, an extent past `data_size`, or a loop
that is one byte, runs past the sample or has a start without a length; an
order naming a pattern the file does not have; a cell with a note above 36, a
sample above `samples_count` or an effect above 15; an insufficient arena; and
a file that ends before `20 + samples_count × 40 + 128 + patterns × 64 ×
channels × 4 + data_size` bytes.

### What the loader does, not what the file says

- **One block.** The patterns and the sample data are one arena allocation,
  made after the header, the tables and the lengths are checked; a failure
  after it frees the block and clears `*song`, so a failed load leaks nothing.
- **Arena-bound lifetime.** `KEK_Song.arena_block` is that block; releasing a
  mark taken before the load stops the music if it is playing from it.
