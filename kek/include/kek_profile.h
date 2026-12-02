#ifndef KEK_PROFILE_H
#define KEK_PROFILE_H

/*
Where a frame goes: counters in the hot path and time per stage.

Compiled in only when KEK_PROFILE is defined (the CMake option of that name,
which kek::kek carries to whatever links it). Without it the engine's
counting and timing are macros that expand to nothing, so its loops are the
same code as before; the functions below still exist, do nothing, and
kek_profile_frame returns a frame of zeros, so a game calls them without
#ifdefs of its own.

A frame runs from one kek_update to the next: kek_update closes the frame
before it (kek_profile_next_frame) and opens a new one, so update, render and
whatever the platform marks after kek_render (present) land in the same
frame, and kek_profile_frame is the last whole one. A scene's update and
render read it, a frame late, which is what an overlay shows.

Stages are timed from a clock the platform hands in (kek_profile_set_clock);
without one only the counters move. The engine times its own stages; the
game and the platform mark the rest with kek_profile_begin and _end. Stages
nest (LEVEL_DRAW and ENTITIES contain TRANSFORM and RASTER, RENDER contains
nearly everything), and a stage begun again before it ends is counted once,
from the outer begin to the outer end.

Each begin and end reads the clock once. What a read costs is the platform's:
rdtsc is a few dozen cycles; DJGPP's uclock() latches and reads the timer
chip through I/O ports, microseconds on an ISA bus. The engine's own stages
read it a few dozen times a frame (two reads a model for TRANSFORM); the fine
stages, two reads a triangle and two a row, are off until
kek_profile_set_fine turns them on, since thousands of uclock() reads would
be most of what they measure. Under rdtsc they add about a millisecond to a
Pentium 100's frame of five thousand rows.
counters.clock_reads says how many a frame took.
*/

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

typedef enum KEK_ProfileStage {
    KEK_PROFILE_UPDATE,     /* kek_update: the scene's update. Engine */
    KEK_PROFILE_RENDER,     /* kek_render, all of it. Engine */
    KEK_PROFILE_LEVEL_WALK, /* kek_level_see: finding the room, the portals. Engine */
    KEK_PROFILE_LEVEL_DRAW, /* kek_level_draw's rooms, after the walk. Engine */
    KEK_PROFILE_ENTITIES,   /* kek_entity_draw*. Engine */
    KEK_PROFILE_SPRITES,    /* kek_sprite_draw*. Engine */
    KEK_PROFILE_SKY,       /* kek_3d_draw_sky. Engine */
    KEK_PROFILE_TRANSFORM,  /* a model's vertices into view and onto the screen. Engine */
    /* The fine stages, timed only under kek_profile_set_fine. FACES is the
       models' loops over their faces, and LEVEL_DRAW and ENTITIES less
       TRANSFORM and FACES what each model costs before them. Within FACES,
       CLIP is cutting faces by the near plane and the frame's sides, their
       triangles not included, and TRIANGLES the rasteriser; what is left is
       the loop's own culling. TRIANGLES less RASTER is setting triangles up,
       RASTER less SPANS is walking their edges, SPANS is the pixel loops and
       what each row works out before them. */
    KEK_PROFILE_FACES,      /* a model's loop over its faces. Engine */
    KEK_PROFILE_CLIP,       /* cutting faces, without their triangles. Engine */
    KEK_PROFILE_TRIANGLES,  /* a model's triangles from the rasteriser's entry to its return. Engine */
    KEK_PROFILE_RASTER,     /* triangles' rows and pixels. Engine */
    KEK_PROFILE_SPANS,      /* each row's span call. Engine */
    KEK_PROFILE_HUD,        /* the 2D on top. The game marks it */
    KEK_PROFILE_PRESENT,    /* the frame to the screen. The platform marks it */
    KEK_PROFILE_STAGES
} KEK_ProfileStage;

/* The pixel loops, one counter each. A span is one call of the loop: up to
   KEK_3D_SPAN pixels between perspective divides, or a whole row where
   there is no divide. */
typedef enum KEK_ProfileLoop {
    KEK_PROFILE_LOOP_FLAT,            /* untextured, one shade a triangle */
    KEK_PROFILE_LOOP_FLAT_SHADED,     /* untextured, shade stepped */
    KEK_PROFILE_LOOP_FLAT_FOG,        /* untextured, colour fog */
    KEK_PROFILE_LOOP_FLAT_DISSOLVE,   /* untextured, dissolving fog */
    KEK_PROFILE_LOOP_TEXELS,          /* textured, one shade a triangle */
    KEK_PROFILE_LOOP_TEXELS_SHADED,   /* textured, shade stepped, within the table */
    KEK_PROFILE_LOOP_TEXELS_CLAMPED,  /* textured, shade stepped and clamped a pixel */
    KEK_PROFILE_LOOP_TEXELS_FOG,      /* textured, colour fog */
    KEK_PROFILE_LOOP_TEXELS_DISSOLVE, /* textured, dissolving fog */
    KEK_PROFILE_LOOP_SAMPLED,         /* a texture the masks cannot address */
    KEK_PROFILE_LOOP_PIXEL,           /* an affine triangle's one-pixel row */
    KEK_PROFILE_LOOP_SKY,             /* a sky face's texels */
    KEK_PROFILE_LOOP_SKY_FOG,         /* a sky face drawn in the fog colour */
    KEK_PROFILE_LOOP_SPRITE,          /* a sprite's row: a span is a row, a pixel looked at one of its columns */
    KEK_PROFILE_LOOPS
} KEK_ProfileLoop;

typedef struct KEK_ProfileCounters {
    /* kek_3d_draw_model_frame: models it was asked for and found valid,
       those the box test dropped whole, vertices transformed. */
    uint32_t models, models_culled, vertices;
    /* Faces looked at, and where they went: wholly behind the near plane or
       past the far one; off the frame, or wound backwards or too thin by
       their screen corners (most back faces end here); facing away in view
       space; cut by the near plane or the frame's sides. The rest are drawn
       whole. */
    uint32_t faces, faces_out_of_depth, faces_off_screen, faces_back, faces_clipped;
    /* Triangles handed to the rasteriser, and what became of them: wholly
       dissolved by fog, covering no pixel, set up as flat, affine or
       perspective textured. */
    uint32_t triangles, triangles_dissolved, triangles_empty;
    uint32_t triangles_flat, triangles_affine, triangles_perspective;
    /* Rows with pixels in them, and the perspective divides along them. */
    uint32_t rows, divides;
    /* Per loop: spans, pixels the loop looked at, pixels it wrote. Looked at
       less written is what depth rejected (and the dissolving loops' fog,
       and the sky's depth that was not empty). */
    uint32_t spans[KEK_PROFILE_LOOPS];
    uint32_t pixels_tested[KEK_PROFILE_LOOPS];
    uint32_t pixels_written[KEK_PROFILE_LOOPS];
    /* kek_level_see: rooms taken off the walk's list, portals looked
       through and those that showed more of the room behind, rooms seen;
       kek_level_draw: room models drawn. */
    uint32_t rooms_walked, portals_tested, portals_passed, rooms_seen, room_models;
    /* kek_3d_draw_sky: rows with sky in them, and runs of one face. */
    uint32_t sky_rows, sky_segments;
    /* kek_sprite_draw*: sprites that got as far as their rows, the rest
       being out of view, behind the near plane, past the fog or empty. */
    uint32_t sprites;
    /* Times the clock was read. */
    uint32_t clock_reads;
} KEK_ProfileCounters;

/* One frame, or the sum of several (kek_profile_frame_add). */
typedef struct KEK_ProfileFrame {
    float ms[KEK_PROFILE_STAGES];
    /* From one kek_profile_next_frame to the next: the whole frame,
       including what no stage covers. 0 without a clock. */
    float frame_ms;
    KEK_ProfileCounters counters;
} KEK_ProfileFrame;

/* Ticks of a free-running counter. Only differences are taken, in 32 bits,
   so it may wrap; a frame must be shorter than 2^32 ticks. */
typedef uint32_t (*KEK_ProfileClock)(void* context);

/* What the engine keeps. Part of KEK_engine only under KEK_PROFILE. */
typedef struct KEK_Profile {
    KEK_ProfileClock clock;
    void* clock_context;
    float ms_per_tick;
    uint8_t fine;
    uint8_t depth[KEK_PROFILE_STAGES];
    uint32_t started[KEK_PROFILE_STAGES];
    uint32_t ticks[KEK_PROFILE_STAGES];
    uint32_t frame_started;
    uint8_t frame_open;
    KEK_ProfileCounters counters;
    KEK_ProfileFrame last;
} KEK_Profile;

/* 1 when the engine was built with KEK_PROFILE. */
int kek_profile_enabled(void);

/* clock is read at every begin and end; ticks_per_second converts its ticks
   to milliseconds. A null clock, or a rate not above 0, turns timing off. */
void kek_profile_set_clock(KEK_engine* engine, KEK_ProfileClock clock, void* context, float ticks_per_second);
/* The fine stages, TRIANGLES, RASTER and SPANS: off by default, see above. */
void kek_profile_set_fine(KEK_engine* engine, int on);
int kek_profile_fine(const KEK_engine* engine);

void kek_profile_begin(KEK_engine* engine, KEK_ProfileStage stage);
void kek_profile_end(KEK_engine* engine, KEK_ProfileStage stage);

/* Closes the frame being counted, which kek_profile_frame returns from then
   on, and starts the next from zero. kek_update calls it; a program that
   draws without kek_update (the bench) calls it itself. A stage still open
   is cut there and carries on into the next frame. */
void kek_profile_next_frame(KEK_engine* engine);
/* The last whole frame: zeros before the first, and always without
   KEK_PROFILE. */
const KEK_ProfileFrame* kek_profile_frame(const KEK_engine* engine);

/* sum += frame, field by field: for averaging over a window. */
void kek_profile_frame_add(KEK_ProfileFrame* sum, const KEK_ProfileFrame* frame);

/* Short names for printing: "update", "texels shaded". "?" out of range. */
const char* kek_profile_stage_name(int stage);
const char* kek_profile_loop_name(int loop);

#ifdef __cplusplus
}
#endif

#endif // KEK_PROFILE_H
