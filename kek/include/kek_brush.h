#ifndef KEK_BRUSH_H
#define KEK_BRUSH_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_collide.h"
#include "kek_model.h"
#include "kek_texture.h"

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

/* Level geometry as solid boxes, the way early level editors built rooms out
   of brushes: a floor is a slab, a wall is a slab, a step is a box. The same
   boxes are what kek_move_aabb collides with, so what is drawn and what is
   solid cannot disagree.

   kek_brush_model turns a set of them into one model. Build one model per
   room rather than one per box or one for the whole level: kek_3d_draw_model
   drops a model outside the view before transforming it, so a room behind the
   camera costs a few compares, and the room's vertices are two bytes an axis,
   within a thousandth of a unit across 64. The step between them is a power
   of two and the model's box starts on a multiple of it, so a corner on a
   grid of 0.25 lands on the same spot in every brush model, and two models
   meeting there round it to the same pixel. */

/* Which sides of a brush to build, as seen from outside it. */
#define KEK_BRUSH_POS_X 1u
#define KEK_BRUSH_NEG_X 2u
#define KEK_BRUSH_POS_Y 4u  /* the top */
#define KEK_BRUSH_NEG_Y 8u  /* the bottom */
#define KEK_BRUSH_POS_Z 16u
#define KEK_BRUSH_NEG_Z 32u
#define KEK_BRUSH_ALL 63u

typedef struct KEK_Brush {
    KEK_AABB box;
    /* Palette index of its faces, used where the model has no texture. */
    uint8_t color;
    /* KEK_BRUSH_* bits; 0 means all six. Leaving out sides nobody sees, the
       underside of a floor or the outside of an outer wall, saves their
       faces; back faces are dropped early anyway, so it is memory more than
       time. */
    uint8_t sides;
} KEK_Brush;

/* Most brushes one model takes: three corners of UV per face, twelve faces a
   brush, in 16-bit counts. Sides cut at the corners of others (below) take
   more faces than that, and a model whose faces pass 21,845 is refused. */
#define KEK_BRUSH_MODEL_MAX 1820u

/* Most corners of other brushes one side takes on its edges. */
#define KEK_BRUSH_SIDE_JOINS 60

/* Some brushes, by array and count. */
typedef struct KEK_BrushList {
    const KEK_Brush* brushes;
    uint16_t count;
} KEK_BrushList;

/* One model with the built sides of the brushes, wound to face out of the
   brush. With a valid texture the sides are mapped in world space, one
   repeat of the texture every `repeat` units, so neighbouring brushes line
   up; draw it under KEK_TEXTURE_WARP_REPEAT. Without one they take their
   brush's colour. The texture is shared, not owned.

   A side is two triangles, unless corners of the other brushes lie on its
   edges, within 1/1024 of a unit and between the edge's ends: then those
   corners are corners of the side too, and it is cut into a fan of
   triangles through them. Otherwise the two would meet at a T, and the
   rasteriser, rounding each triangle's corners to pixels on their own,
   leaves a line of pixels between them that neither covers: the sky shows
   through the seam. A side with corners on every edge, a wall with the
   floor's and the ceiling's on both, takes a point in its middle and two
   triangles more. Only the corners of sides that are built count.

   Brushes with min not below max on every axis, or not finite, are left out.
   KEK_MODEL_HANDLE_INVALID when none is left, count is past
   KEK_BRUSH_MODEL_MAX, the faces past 21,845, a side takes more than
   KEK_BRUSH_SIDE_JOINS corners, repeat is not above 0 with a texture, or
   the arena or the handle table is full. */
KEK_ModelHandle kek_brush_model(KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                KEK_TextureHandle texture, float repeat);

/* The same, cutting the sides at the corners of `others` too: the brushes
   drawn by other models that meet these, the walls a floor meets, the next
   room's floor at a doorway. Without them a seam between two models still
   cracks. Listing the model's own brushes among them changes nothing.
   Building costs every side a box test against every brush listed, at load. */
KEK_ModelHandle kek_brush_model_joined(KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                       const KEK_BrushList* others, uint16_t others_count,
                                       KEK_TextureHandle texture, float repeat);

#ifdef __cplusplus
}
#endif

#endif // KEK_BRUSH_H
