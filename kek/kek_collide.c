#include "kek_collide.h"

#include <float.h>
#include <stddef.h>

static float kek_collide_axis_(KEK_FVec3 v, int axis) {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

static void kek_collide_set_axis_(KEK_FVec3* v, int axis, float value) {
    if (axis == 0) {
        v->x = value;
    } else if (axis == 1) {
        v->y = value;
    } else {
        v->z = value;
    }
}

/* Comparisons written so that NaN fails them. */
static int kek_collide_finite_(float v) {
    return v >= -FLT_MAX && v <= FLT_MAX;
}

static int kek_collide_finite3_(KEK_FVec3 v) {
    return kek_collide_finite_(v.x) && kek_collide_finite_(v.y) && kek_collide_finite_(v.z);
}

KEK_AABB kek_aabb_around(KEK_FVec3 center, KEK_FVec3 half) {
    KEK_AABB box;
    box.min = (KEK_FVec3){center.x - half.x, center.y - half.y, center.z - half.z};
    box.max = (KEK_FVec3){center.x + half.x, center.y + half.y, center.z + half.z};
    return box;
}

int kek_aabb_overlap(KEK_AABB a, KEK_AABB b) {
    return a.min.x < b.max.x && b.min.x < a.max.x
        && a.min.y < b.max.y && b.min.y < a.max.y
        && a.min.z < b.max.z && b.min.z < a.max.z;
}

/* The slab test: the ray is inside a box while it is between both faces on
   every axis, so it enters at the latest of the three entries and leaves at
   the earliest of the exits. */
int kek_ray_aabbs(const KEK_AABB* boxes, uint32_t count, KEK_FVec3 origin, KEK_FVec3 dir, float max_t,
                  KEK_RayHit* out_hit) {
    KEK_RayHit best;
    int found = 0;

    if ((!boxes && count) || !out_hit || !kek_collide_finite3_(origin) || !kek_collide_finite3_(dir)
        || !(max_t >= 0.f)) {
        return 0;
    }
    best.t = max_t;

    for (uint32_t i = 0; i < count; ++i) {
        float enter = -FLT_MAX, leave = FLT_MAX;
        int enter_axis = -1;
        int missed = 0;

        for (int axis = 0; axis < 3 && !missed; ++axis) {
            float o = kek_collide_axis_(origin, axis);
            float d = kek_collide_axis_(dir, axis);
            float lo = kek_collide_axis_(boxes[i].min, axis);
            float hi = kek_collide_axis_(boxes[i].max, axis);

            if (d == 0.f) {
                /* Parallel to this slab: inside it for good, or never. */
                missed = !(o >= lo && o <= hi);
            } else {
                float t0 = (lo - o) / d;
                float t1 = (hi - o) / d;
                if (t0 > t1) {
                    float swap = t0;
                    t0 = t1;
                    t1 = swap;
                }
                if (t0 > enter) {
                    enter = t0;
                    enter_axis = axis;
                }
                if (t1 < leave) {
                    leave = t1;
                }
                missed = enter > leave || leave < 0.f;
            }
        }
        if (missed) {
            continue;
        }

        {
            KEK_FVec3 normal = {0.f, 0.f, 0.f};
            float t = enter;
            if (t < 0.f || enter_axis < 0) {
                t = 0.f; /* starts inside */
            } else {
                /* Out of the box, against the direction of travel. */
                kek_collide_set_axis_(&normal, enter_axis, kek_collide_axis_(dir, enter_axis) > 0.f ? -1.f : 1.f);
            }
            if (t > best.t || (found && t == best.t)) {
                continue;
            }
            best.t = t;
            best.normal = normal;
            best.index = i;
            found = 1;
        }
    }

    if (found) {
        best.point = (KEK_FVec3){origin.x + best.t * dir.x, origin.y + best.t * dir.y, origin.z + best.t * dir.z};
        *out_hit = best;
    }
    return found;
}

/* Whether a box is in the way of body moving along axis: its interior
   overlaps body's on the other two axes. */
static int kek_collide_across_(const KEK_AABB* box, const KEK_AABB* body, int axis) {
    for (int other = 0; other < 3; ++other) {
        if (other == axis) {
            continue;
        }
        if (!(kek_collide_axis_(box->min, other) < kek_collide_axis_(body->max, other)
              && kek_collide_axis_(body->min, other) < kek_collide_axis_(box->max, other))) {
            return 0;
        }
    }
    return 1;
}

/* How far body can go along axis, d at most, and whether something cut it
   short. */
static float kek_collide_sweep_(const KEK_AABB* boxes, uint32_t count, const KEK_AABB* body, int axis, float d,
                                int* out_hit) {
    float allowed = d;

    *out_hit = 0;
    if (d == 0.f) {
        return 0.f;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const KEK_AABB* box = &boxes[i];
        float gap, limit;

        if (!kek_collide_across_(box, body, axis)) {
            continue;
        }
        if (d > 0.f) {
            gap = kek_collide_axis_(box->min, axis) - kek_collide_axis_(body->max, axis);
            /* Deeper in than the skin: the body is inside it, not before it. */
            if (gap < -KEK_MOVE_SKIN) {
                continue;
            }
            limit = gap - KEK_MOVE_SKIN;
            if (limit < 0.f) {
                limit = 0.f;
            }
            if (limit < allowed) {
                allowed = limit;
                *out_hit = 1;
            }
        } else {
            gap = kek_collide_axis_(body->min, axis) - kek_collide_axis_(box->max, axis);
            if (gap < -KEK_MOVE_SKIN) {
                continue;
            }
            limit = -(gap - KEK_MOVE_SKIN);
            if (limit > 0.f) {
                limit = 0.f;
            }
            if (limit > allowed) {
                allowed = limit;
                *out_hit = 1;
            }
        }
    }
    return allowed;
}

static void kek_collide_shift_(KEK_AABB* body, int axis, float by) {
    kek_collide_set_axis_(&body->min, axis, kek_collide_axis_(body->min, axis) + by);
    kek_collide_set_axis_(&body->max, axis, kek_collide_axis_(body->max, axis) + by);
}

/* Moves along axis as far as it can; returns whether it was stopped. */
static int kek_collide_move_axis_(const KEK_AABB* boxes, uint32_t count, KEK_AABB* body, int axis, float d) {
    int hit;
    float allowed = kek_collide_sweep_(boxes, count, body, axis, d, &hit);
    kek_collide_shift_(body, axis, allowed);
    return hit;
}

static unsigned kek_collide_move_flat_(const KEK_AABB* boxes, uint32_t count, KEK_AABB* body, float dx, float dz) {
    unsigned flags = 0;
    if (kek_collide_move_axis_(boxes, count, body, 0, dx)) {
        flags |= KEK_MOVE_HIT_X;
    }
    if (kek_collide_move_axis_(boxes, count, body, 2, dz)) {
        flags |= KEK_MOVE_HIT_Z;
    }
    return flags;
}

static float kek_collide_flat_distance2_(const KEK_AABB* from, const KEK_AABB* to) {
    float dx = to->min.x - from->min.x;
    float dz = to->min.z - from->min.z;
    return dx * dx + dz * dz;
}

unsigned kek_move_aabb(const KEK_AABB* boxes, uint32_t count, KEK_AABB* body, KEK_FVec3 delta,
                       float step_height) {
    unsigned flags = 0;
    KEK_AABB start, flat;
    unsigned flat_flags;

    if ((!boxes && count) || !body || !kek_collide_finite3_(body->min) || !kek_collide_finite3_(body->max)
        || !kek_collide_finite3_(delta) || !kek_collide_finite_(step_height)) {
        return 0;
    }

    if (kek_collide_move_axis_(boxes, count, body, 1, delta.y)) {
        flags |= delta.y < 0.f ? KEK_MOVE_GROUND : KEK_MOVE_CEILING;
    }

    start = *body;
    flat = start;
    flat_flags = kek_collide_move_flat_(boxes, count, &flat, delta.x, delta.z);

    if (step_height > 0.f && (flags & KEK_MOVE_GROUND) && (flat_flags & (KEK_MOVE_HIT_X | KEK_MOVE_HIT_Z))) {
        /* Up as far as the ceiling allows, across, and back down by as much:
           onto the step if there is one, back to the floor if there is not. */
        KEK_AABB stepped = start;
        unsigned stepped_flags;
        int hit;
        float up = kek_collide_sweep_(boxes, count, &stepped, 1, step_height, &hit);

        kek_collide_shift_(&stepped, 1, up);
        stepped_flags = kek_collide_move_flat_(boxes, count, &stepped, delta.x, delta.z);
        kek_collide_move_axis_(boxes, count, &stepped, 1, -up);

        if (kek_collide_flat_distance2_(&start, &stepped) > kek_collide_flat_distance2_(&start, &flat)) {
            *body = stepped;
            return flags | stepped_flags | (stepped.min.y > start.min.y ? KEK_MOVE_STEPPED : 0u);
        }
    }

    *body = flat;
    return flags | flat_flags;
}
