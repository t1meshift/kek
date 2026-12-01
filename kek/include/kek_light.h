#ifndef KEK_LIGHT_H
#define KEK_LIGHT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_math.h"

/* The light kek_3d_draw_model shades with: one directional light plus
   ambient, and darkening with distance. It is fixed in the world — the draw
   brings it into view space alongside the faces, so turning or moving the
   camera does not change which side of a model is lit.

   Its own header because KEK_engine holds it and kek.h cannot include
   kek_3d.h, which includes kek.h. Set it through kek_3d_set_light and
   kek_3d_set_fog rather than by hand: they keep the invariants below. */

/* What fog does to the share of a far pixel it takes (kek_3d_set_fog_mode).
   COLOR paints it fog_color: distance fades into one colour, which suits a
   cave or a room and is the default. DISSOLVE leaves it alone, neither
   colour nor depth written, so whatever is behind shows through: in the
   open, the sky (kek_3d_draw_sky), which fills what the world left empty.
   Near, a thing is whole; further, more of what is behind shows through it
   in the same 4x4 dither; past fog_end it is gone, and costs nothing. Only
   where nothing but sky can be behind: indoors the holes show the next wall
   back, or, behind the last one, the sky through a wall. A level picks the
   mode room by room (kek_level.h). */
typedef enum KEK_FogMode {
    KEK_FOG_COLOR = 0,
    KEK_FOG_DISSOLVE = 1
} KEK_FogMode;

typedef struct KEK_light {
    /* Where the light travels, in world space. Unit length, or zero for no
       direct light at all. */
    KEK_FVec3 direction;
    /* 0..1, the brightness of a face turned away from the light. 1 lights
       everything fully, which is how lighting is switched off. */
    float ambient;
    /* 0..1, the brightness of a face turned straight at the light, 1 by
       default. Below 1 the whole model is darker, ambient side included by
       the same amount: a model standing in a dim room (kek_level.h's room
       light). On the same scale as ambient. */
    float brightness;
    /* View-space depths over which lit pixels give way to fog_color.
       Off unless fog_end > fog_start. */
    float fog_start;
    float fog_end;
    uint8_t fog_color; /* index in the current palette */
    uint8_t fog_mode;  /* KEK_FogMode; KEK_FOG_COLOR at init */
    /* Nonzero: every face at its full colour, baked shade and the light
       above ignored (kek_3d_set_fullbright). 0 at init. */
    uint8_t fullbright;
} KEK_light;

#ifdef __cplusplus
}
#endif

#endif // KEK_LIGHT_H
