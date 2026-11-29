#ifndef KEK_COLLIDE_H
#define KEK_COLLIDE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_math.h"

/* Collision against axis-aligned boxes: what makes a level walkable. The
   world is whatever array of boxes the caller keeps — a level's solids,
   crates, doors — and nothing here owns or remembers it, so a door that opens
   is a box that moves in the caller's array.

   Boxes do not rotate. A rotated prop collides as the box around it; slopes
   are stairs. That is enough for rooms, corridors and platforms, and it is
   the same few compares per box on a 486 as anywhere. */

typedef struct KEK_AABB {
    KEK_FVec3 min;
    KEK_FVec3 max;
} KEK_AABB;

/* The box from center - half to center + half. */
KEK_AABB kek_aabb_around(KEK_FVec3 center, KEK_FVec3 half);

/* 1 when the interiors intersect. Boxes that only touch, face to face, do
   not overlap: a body standing on a floor is not inside it. */
int kek_aabb_overlap(KEK_AABB a, KEK_AABB b);

typedef struct KEK_RayHit {
    float t;          /* the hit is at origin + t * dir */
    KEK_FVec3 point;
    /* The face the ray entered through, a unit vector along one axis
       pointing out of the box. Zero when the ray starts inside the box. */
    KEK_FVec3 normal;
    uint32_t index;   /* which of the boxes */
} KEK_RayHit;

/* The nearest of count boxes the ray from origin along dir meets with t in
   [0, max_t]. dir need not be unit length; t is in multiples of it, so with a
   unit dir t is a distance. A box the ray starts inside is hit at t = 0.
   Returns 1 and fills out_hit, or 0 for no hit or non-finite arguments,
   leaving out_hit alone. */
int kek_ray_aabbs(const KEK_AABB* boxes, uint32_t count, KEK_FVec3 origin, KEK_FVec3 dir, float max_t,
                  KEK_RayHit* out_hit);

/* How far short of a face a moving box stops. Rounding can then move it by
   less than this without putting it inside what it stopped at, which holds
   for coordinates within about ±1000 units of the origin. */
#define KEK_MOVE_SKIN (1.f / 1024.f)

/* What kek_move_aabb ran into. */
#define KEK_MOVE_HIT_X 1u   /* stopped along x */
#define KEK_MOVE_HIT_Z 2u   /* stopped along z */
#define KEK_MOVE_GROUND 4u  /* stopped moving down: standing on something */
#define KEK_MOVE_CEILING 8u /* stopped moving up */
#define KEK_MOVE_STEPPED 16u /* climbed a step to get further along x and z */

/* Moves body by delta through count boxes, as far as it goes without
   entering one: y first, then x, then z, each stopping KEK_MOVE_SKIN short
   of the first face in the way, so a move into a wall at an angle slides
   along it. There is no tunnelling: a box anywhere along the move stops it,
   however far the move.

   step_height lets a body that is on the ground (this move's y was stopped
   going down) climb what blocks it along x or z, up to that height: stairs
   and kerbs. It tries the move again lifted by step_height and set back
   down, and keeps whichever got further. 0 never steps.

   A box the body is already inside does not block it, so a body pushed into
   one can walk out. Returns KEK_MOVE_* flags; with non-finite arguments
   returns 0 and leaves body alone. */
unsigned kek_move_aabb(const KEK_AABB* boxes, uint32_t count, KEK_AABB* body, KEK_FVec3 delta,
                       float step_height);

#ifdef __cplusplus
}
#endif

#endif // KEK_COLLIDE_H
