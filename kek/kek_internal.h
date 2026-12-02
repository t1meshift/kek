#ifndef KEK_INTERNAL_H
#define KEK_INTERNAL_H

/*
Engine-internal declarations. Deliberately not under kek/include/ — nothing
outside the engine gets to see this.
*/

#include <stdint.h>
#include <string.h>
#include "kek.h"
#include "kek_brush.h"
#include "kek_level.h"

/*
Unclipped fast paths. Every caller — kek_2d.c and kek_3d.c — has already
clipped against the framebuffer, so these skip the bounds check entirely.
That is the whole point of them, and it is also why they have no business
in the public header: an out-of-range x or y writes wherever it lands.
*/

/* The (size_t) casts are on the row offset, not decoration: y * e->w is an int
   multiplication that only then widens to an index. Harmless at 320x200, but
   kek_flush_buffers next door already spells it out, and the two should agree. */

static inline void kek_blit(KEK_engine* e, uint16_t x, uint16_t y, uint8_t pixel) {
    e->fb[(size_t)y * e->w + x] = pixel;
}

static inline void kek_line(KEK_engine* e, uint16_t y, uint16_t x0, uint16_t x1, uint8_t pixel) {
    memset(e->fb + (size_t)y * e->w + x0, pixel, (size_t)(x1 - x0) + 1);
}

static inline int kek_fullbright_(const KEK_engine* e) {
    return e->light.fullbright || e->graphics.lighting == KEK_LIGHT_OFF;
}

static inline int kek_fog_enabled_(const KEK_engine* e) {
    return e->graphics.fog != KEK_FOG_SETTING_OFF && e->light.fog_end > e->light.fog_start;
}

static inline KEK_FogMode kek_fog_effective_mode_(const KEK_engine* e) {
    return (e->light.fog_mode == KEK_FOG_DISSOLVE
            && e->graphics.fog == KEK_FOG_SETTING_FULL
            && e->graphics.sky)
               ? KEK_FOG_DISSOLVE
               : KEK_FOG_COLOR;
}

/*
The profiler's hooks (kek_profile.h). Under KEK_PROFILE they count and time;
without it every one expands to nothing, not even an argument, so the hot
loops compile to what they were before the profiler: their layout has been
measured to matter (BACKLOG.md, Tier 2). A loop that counts the pixels it
writes takes the counters as an extra parameter (KEK_PROFILE_PARAM_) and
keeps its count in a local until it returns, so that it does not store
through a pointer every pixel.
*/
#ifdef KEK_PROFILE
#define KEK_PROFILE_BEGIN_(e, stage) kek_profile_begin((e), (stage))
#define KEK_PROFILE_END_(e, stage) kek_profile_end((e), (stage))
#define KEK_PROFILE_NEXT_FRAME_(e) kek_profile_next_frame(e)
#define KEK_PROFILE_COUNT_(e, field, n) ((e)->profile.counters.field += (uint32_t)(n))
#define KEK_PROFILE_SPAN_(counters, loop, n) \
    ((counters)->spans[loop] += 1u, (counters)->pixels_tested[loop] += (uint32_t)(n))
#define KEK_PROFILE_WRITTEN_(counters, loop, n) ((counters)->pixels_written[loop] += (uint32_t)(n))
#define KEK_PROFILE_PARAM_(declaration) , declaration
#define KEK_PROFILE_ARG_(argument) , argument
#define KEK_PROFILE_ONLY_(code) code
#else
#define KEK_PROFILE_BEGIN_(e, stage) ((void)0)
#define KEK_PROFILE_END_(e, stage) ((void)0)
#define KEK_PROFILE_NEXT_FRAME_(e) ((void)0)
#define KEK_PROFILE_COUNT_(e, field, n) ((void)0)
#define KEK_PROFILE_SPAN_(counters, loop, n) ((void)0)
#define KEK_PROFILE_WRITTEN_(counters, loop, n) ((void)0)
#define KEK_PROFILE_PARAM_(declaration)
#define KEK_PROFILE_ARG_(argument)
#define KEK_PROFILE_ONLY_(code)
#endif

/*
The arena, kek_arena.c. Every pointer handed out is on a KEK_MEMORY_ALIGN
boundary, and a zero-size request succeeds with a pointer that must not be
dereferenced. Each returns null, and changes nothing, when the two ends would
cross.
*/

/* size bytes the engine keeps for good: kek_init's tables, laid out before any
   block. No bookkeeping, and no way to give them back. */
void* kek_arena_take(KEK_arena* a, size_t size);

/* An asset's storage, from the low end. *out_block is what kek_arena_free and
   kek_arena_block_after need to know it by. */
void* kek_arena_alloc(KEK_arena* a, size_t size, size_t* out_block);
void kek_arena_free(KEK_arena* a, size_t block);
/* Whether a block was allocated at or after a mark: what a release takes. */
int kek_arena_block_after(size_t block, KEK_ArenaMark mark);

/* A temporary from the high end, gone at the kek_arena_temp_release to the mark
   taken before it. */
size_t kek_arena_temp_mark(const KEK_arena* a);
void* kek_arena_temp(KEK_arena* a, size_t size);
void kek_arena_temp_release(KEK_arena* a, size_t mark);

/* kek_pool.c. The handle tables from the arena, then the default texture and
   cube; 0 if the arena cannot hold them, which kek_memory_size rules out. */
int kek_pool_init(KEK_engine* e, uint16_t models, uint16_t textures);
/* Every slot whose storage a release to mark takes goes stale. */
void kek_pool_release(KEK_engine* e, KEK_ArenaMark mark);
/* A texture known by name: the live one loaded from exactly that path, or
   KEK_TEXTURE_HANDLE_INVALID. */
KEK_TextureHandle kek_pool_texture_find(KEK_engine* e, const char* name);
/* kek_texture_create with the name copied into the texture's own block, so
   it goes when the pixels go and costs the table nothing. */
KEK_TextureHandle kek_pool_texture_create_named(KEK_engine* e, uint16_t width, uint16_t height, const char* name);
/* kek_texture_destroy without the refusal of a named texture: for the loader
   backing out of a load it has not returned, which nobody else can have
   found yet. */
void kek_pool_texture_discard(KEK_engine* e, KEK_TextureHandle handle);

/* kek_mouse.c, for kek.c: the starting state, and the two ends of a frame
   (kek_update clears what the scene's update has seen; kek_set_scene clears
   edges only). */
void kek_mouse_init_state_(KEK_MouseState* m, int w, int h);
void kek_mouse_consume_edges_(KEK_engine* e);
void kek_mouse_consume_motion_(KEK_engine* e);

/* kek_3d.c, for kek_sprite.c: the rasteriser's own dither and conversions, so
   that sprites shade and fog by the tables the span loops do and not by
   copies of them. */
/* The four ordered-dither thresholds, 0..15, for row y of the screen: shade
   and translucency use them at x & 3. */
const uint8_t* kek_3d_dither_row(int y);
/* A shade in levels as the loops carry it, sixteenths of a level, clamped to
   the table; fog 0..1 in 65536ths. */
int kek_3d_shade_to_fixed(float shade);
int32_t kek_3d_fog_to_fixed(float fog);
/* The shading table's rows for a fixed shade at each place of the 4x4
   pattern, rows[y & 3][x & 3], dithered to the next darker row by the same
   pattern as a face's. */
void kek_3d_shade_rows(const KEK_engine* engine, int shade_fixed, const uint8_t* rows[4][4]);
/* What fog (fixed, as above) is compared with to take a pixel of row y, by
   x & 3: the pixel is fogged where it is greater. */
void kek_3d_fog_limits(int y, int32_t limit[4]);
/* What the depth buffer holds for a pixel at 1/z of inv_z in the current
   view: the value the rasteriser tests with `>` and stores, 1..65535. */
uint16_t kek_3d_depth_of(const KEK_engine* engine, float inv_z);

/* kek_brush.c. The sides of brushes as kek_brush_model_lit cuts them, walked
   rather than built, so that the bake (kek_level.c), the level build's count
   of shades and the .klf writer's see exactly the vertices the model will
   have, in its order, from the one piece of code. Every callback may be
   null. Face indices count every vertex the walk has passed to vertex, from
   0. */
typedef struct KEK_BrushSink {
    void* context;
    /* A side begins: the brush's index in its list and the side, 0..5 in the
       order of the KEK_BRUSH_* bits. */
    void (*side)(void* context, uint16_t brush, int side);
    void (*vertex)(void* context, KEK_FVec3 position);
    void (*face)(void* context, uint32_t a, uint32_t b, uint32_t c);
} KEK_BrushSink;

/* Every built side of brushes, cut where brushes->cuts says. 0 where
   kek_brush_model_lit would refuse the geometry (too many corners on a side
   or lines across it, grid not above 0). */
int kek_brush_walk_lit(const KEK_BrushCutList* brushes, const KEK_BrushCutList* others, uint16_t others_count,
                       float grid, const KEK_BrushSink* sink);
/* One side, cut or not whatever the brush's cuts say, with only its own
   brush's corners on its edges: what the bake decides a cut from. */
int kek_brush_walk_lit_side(const KEK_Brush* brush, int side, int cut, float grid, const KEK_BrushSink* sink);

/* kek_level.c. A room as the bake and the shade count need it, so that
   kek_level_build's desc and the .klf writer's, whose groups name textures
   differently, go through the same code. */
typedef struct KEK_LevelBakeRoom {
    KEK_BrushList groups[KEK_LEVEL_ROOM_MODELS];
    const KEK_AABB* volume;
    uint8_t volume_count;
} KEK_LevelBakeRoom;
typedef void (*KEK_LevelBakeRoomFn)(const void* desc, uint16_t room, KEK_LevelBakeRoom* out);
/* The KEK_LevelBakeRoomFn of a KEK_LevelDesc. */
void kek_level_room_of(const void* desc, uint16_t room, KEK_LevelBakeRoom* out);

/* kek_level_bake_light over any desc. */
KEK_LevelError kek_level_bake_rooms(const void* desc, uint16_t rooms_count, KEK_LevelBakeRoomFn room_of,
                                    const KEK_LevelLighting* lighting, KEK_LevelBaked* out, uint16_t* out_index);
/* Checks baked against the geometry: a cut a brush, a light a room, cuts
   and room lights in range, and exactly as many shades as the cut models
   have vertices. KEK_LEVEL_OK, or KEK_LEVEL_TOO_MANY past the limits or
   KEK_LEVEL_BAD_LIGHT, with *out_index the room. lists has room for
   KEK_LEVEL_ROOM_MODELS a room; group_shades, when not null, gets each
   non-empty group's count in that order. */
KEK_LevelError kek_level_check_baked(const void* desc, uint16_t rooms_count, KEK_LevelBakeRoomFn room_of,
                                     const KEK_LevelBaked* baked, KEK_BrushCutList* lists, uint32_t* group_shades,
                                     uint16_t* out_index);

/* kek_audio.c. Stops any active voice on e->audio whose arena_block was
   allocated at or after mark. */
void kek_audio_release_arena_(KEK_engine* e, KEK_ArenaMark mark);

/* kek_music.c, the tracker player inside the mixer. mix adds frames of the
   song, scaled, into accum (frames * out_ch int32 sums, already in the
   mixer's 16-bit scale); skip runs the same frames of the sequencer without
   sound, for a muted mixer. retune re-derives the tick length and the
   channels' steps after the output rate changed. release_arena stops a song
   whose block was allocated at or after mark. */
void kek_music_mix_(KEK_Audio* a, int32_t* accum, uint32_t frames, uint32_t out_ch);
void kek_music_skip_(KEK_Audio* a, uint32_t frames);
void kek_music_retune_(KEK_Audio* a);
void kek_music_release_arena_(KEK_Audio* a, KEK_ArenaMark mark);

#endif // KEK_INTERNAL_H
