#include "kek_level.h"

#include <float.h>
#include <math.h>
#include <string.h>
#include "kek.h"
#include "kek_3d.h"
#include "kek_entity.h"
#include "kek_internal.h"
#include "kek_macro.h"

/* An entity's room and a level's are the same index, and "none" has to be
   the same value in both for kek_entity_draw_seen to take seen as it is. */
KEK_STATIC_ASSERT_DECL(level_room_none, KEK_LEVEL_ROOM_NONE == KEK_ENTITY_NO_ROOM);

/* Portals one move may cross: through a short corridor and out again in a
   single step is two; eight is a teleport, which the volumes settle. */
#define KEK_LEVEL_TRACK_CROSSINGS_ 8
/* Steps of the visibility walk before it gives up and sees every room. A
   step is a room popped off the work list, which happens again only when its
   rectangle grew; in any real level each room is popped a few times. */
#define KEK_LEVEL_WALK_STEPS_ (KEK_LEVEL_ROOMS_MAX * 16u)
/* Pixels added round a portal's projected rectangle on every side. The
   rasteriser truncates projected corners toward zero, so a triangle seen
   through a doorway lands up to a pixel off the doorway's exact projection;
   two covers that and float's disagreement between the two projections. */
#define KEK_LEVEL_RECT_MARGIN_ 2

static float kek_level_axis_(KEK_FVec3 v, int axis) {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

static int kek_level_finite_(KEK_FVec3 v) {
    return fabsf(v.x) <= FLT_MAX && fabsf(v.y) <= FLT_MAX && fabsf(v.z) <= FLT_MAX;
}

static int kek_level_box_valid_(KEK_AABB b) {
    return kek_level_finite_(b.min) && kek_level_finite_(b.max)
        && b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

static int kek_level_box_holds_(KEK_AABB b, KEK_FVec3 p) {
    return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y
        && p.z >= b.min.z && p.z <= b.max.z;
}

static int kek_level_room_holds_(const KEK_LevelRoom* room, KEK_FVec3 p) {
    for (uint8_t i = 0; i < room->volume_count; ++i) {
        if (kek_level_box_holds_(room->volume[i], p)) {
            return 1;
        }
    }
    return 0;
}

/* ---- Building ---- */

/* The axis a portal is flat on, or -1 when it is flat on none or on more than
   one. Flat is within KEK_LEVEL_EPSILON; across, it has to be wider than
   that. */
static int kek_level_portal_axis_(KEK_AABB r) {
    int axis = -1;

    for (int a = 0; a < 3; ++a) {
        if (kek_level_axis_(r.max, a) - kek_level_axis_(r.min, a) <= KEK_LEVEL_EPSILON) {
            if (axis >= 0) {
                return -1;
            }
            axis = a;
        }
    }
    return axis;
}

/* Which sides of the plane `axis` = c the room's volume has a face on that
   holds the whole rectangle: bit 0 for a box ending at c (the room is on the
   lower side), bit 1 for one starting there. */
static unsigned kek_level_portal_sides_(const KEK_LevelRoomDesc* room, KEK_AABB rect, int axis, float c) {
    unsigned sides = 0;

    for (uint8_t i = 0; i < room->volume_count; ++i) {
        KEK_AABB b = room->volume[i];
        int across = 1;

        for (int a = 0; a < 3; ++a) {
            if (a != axis
                && (kek_level_axis_(rect.min, a) < kek_level_axis_(b.min, a) - KEK_LEVEL_EPSILON
                    || kek_level_axis_(rect.max, a) > kek_level_axis_(b.max, a) + KEK_LEVEL_EPSILON)) {
                across = 0;
            }
        }
        if (!across) {
            continue;
        }
        if (fabsf(kek_level_axis_(b.max, axis) - c) <= KEK_LEVEL_EPSILON) {
            sides |= 1u;
        }
        if (fabsf(kek_level_axis_(b.min, axis) - c) <= KEK_LEVEL_EPSILON) {
            sides |= 2u;
        }
    }
    return sides;
}

static KEK_LevelError kek_level_check_room_(KEK_engine* e, const KEK_LevelRoomDesc* room, uint32_t* solids) {
    if (room->volume_count == 0 || room->volume_count > KEK_LEVEL_ROOM_BOXES) {
        return KEK_LEVEL_BAD_ROOM;
    }
    for (uint8_t i = 0; i < room->volume_count; ++i) {
        if (!kek_level_box_valid_(room->volume[i])) {
            return KEK_LEVEL_BAD_ROOM;
        }
    }
    for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
        const KEK_LevelBrushes* group = &room->models[g];
        if (group->count == 0) {
            continue;
        }
        if (!group->brushes || group->count > KEK_BRUSH_MODEL_MAX
            || (kek_texture_get(e, group->texture) && !(group->repeat > 0.f && group->repeat <= FLT_MAX))) {
            return KEK_LEVEL_BAD_ROOM;
        }
        *solids += group->count;
    }
    return KEK_LEVEL_OK;
}

/* Fills out with the portal as the level keeps it, rooms in axis order. */
static KEK_LevelError kek_level_check_portal_(const KEK_LevelDesc* desc, const KEK_LevelPortalDesc* p,
                                              KEK_LevelPortal* out) {
    int axis;
    float c;
    unsigned a, b;

    if (!kek_level_box_valid_(p->rect) || p->rooms[0] >= desc->rooms_count || p->rooms[1] >= desc->rooms_count
        || p->rooms[0] == p->rooms[1]) {
        return KEK_LEVEL_BAD_PORTAL;
    }
    axis = kek_level_portal_axis_(p->rect);
    if (axis < 0) {
        return KEK_LEVEL_BAD_PORTAL;
    }
    c = kek_level_axis_(p->rect.min, axis);
    a = kek_level_portal_sides_(&desc->rooms[p->rooms[0]], p->rect, axis, c);
    b = kek_level_portal_sides_(&desc->rooms[p->rooms[1]], p->rect, axis, c);

    out->rect = p->rect;
    /* Flat exactly, so tracking and projection need not care which of the
       two the desc meant. */
    if (axis == 0) {
        out->rect.max.x = c;
    } else if (axis == 1) {
        out->rect.max.y = c;
    } else {
        out->rect.max.z = c;
    }
    out->axis = (uint8_t)axis;
    out->closed = p->closed ? 1u : 0u;
    if ((a & 1u) && (b & 2u)) {
        out->rooms[0] = p->rooms[0];
        out->rooms[1] = p->rooms[1];
    } else if ((a & 2u) && (b & 1u)) {
        out->rooms[0] = p->rooms[1];
        out->rooms[1] = p->rooms[0];
    } else {
        return KEK_LEVEL_BAD_PORTAL;
    }
    return KEK_LEVEL_OK;
}

static KEK_LevelError kek_level_fail_(KEK_Level* level, KEK_LevelError error, uint16_t index) {
    level->rooms_count = 0;
    level->portals_count = 0;
    level->seen_count = 0;
    level->error_index = index;
    return error;
}

/* The brushes every model is cut against so that no seam cracks
   (kek_brush_model_joined): all the level's, whatever room they are in. Not
   only a room's and its neighbours': a corner of the room beyond put on the
   edge of a corridor's wall has to be put on the neighbouring room's side of
   that edge too, or the edge bends on one side only. out has room for
   KEK_LEVEL_ROOM_MODELS a room. */
static uint16_t kek_level_joined_(const KEK_LevelDesc* desc, KEK_BrushList* out) {
    uint16_t n = 0;

    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_LevelBrushes* group = &desc->rooms[r].models[g];
            if (group->count) {
                out[n].brushes = group->brushes;
                out[n].count = group->count;
                ++n;
            }
        }
    }
    return n;
}

KEK_LevelError kek_level_build(KEK_engine* e, KEK_Level* level, const KEK_LevelDesc* desc) {
    uint32_t solids = 0;
    uint16_t next = 0, joined_count;
    size_t mark;
    KEK_BrushList* joined;

    if (!level) {
        return KEK_LEVEL_TOO_MANY;
    }
    memset(level, 0, sizeof(*level));
    level->camera_room = KEK_LEVEL_ROOM_NONE;
    level->spawn_room = KEK_LEVEL_ROOM_NONE;
    if (!e || !desc || desc->rooms_count > KEK_LEVEL_ROOMS_MAX || desc->portals_count > KEK_LEVEL_PORTALS_MAX
        || (desc->rooms_count && !desc->rooms) || (desc->portals_count && !desc->portals)) {
        return kek_level_fail_(level, KEK_LEVEL_TOO_MANY, 0);
    }

    /* Everything is checked before anything is built, so a bad desc leaves
       the arena as it was. */
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        KEK_LevelError error = kek_level_check_room_(e, &desc->rooms[r], &solids);
        if (error != KEK_LEVEL_OK) {
            return kek_level_fail_(level, error, r);
        }
    }
    if (solids > KEK_LEVEL_SOLIDS_MAX) {
        return kek_level_fail_(level, KEK_LEVEL_TOO_MANY, 0);
    }
    for (uint16_t p = 0; p < desc->portals_count; ++p) {
        KEK_LevelError error = kek_level_check_portal_(desc, &desc->portals[p], &level->portals[p]);
        if (error != KEK_LEVEL_OK) {
            return kek_level_fail_(level, error, p);
        }
    }

    /* Each room's portals in one run of room_portals: count, place, fill. */
    for (uint16_t p = 0; p < desc->portals_count; ++p) {
        ++level->rooms[level->portals[p].rooms[0]].portals_count;
        ++level->rooms[level->portals[p].rooms[1]].portals_count;
    }
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        level->rooms[r].portals_first = next;
        next = (uint16_t)(next + level->rooms[r].portals_count);
        level->rooms[r].portals_count = 0;
    }
    for (uint16_t p = 0; p < desc->portals_count; ++p) {
        for (int side = 0; side < 2; ++side) {
            KEK_LevelRoom* room = &level->rooms[level->portals[p].rooms[side]];
            level->room_portals[room->portals_first + room->portals_count++] = p;
        }
    }

    mark = kek_arena_temp_mark(&e->arena);
    joined = (KEK_BrushList*)kek_arena_temp(
        &e->arena, (size_t)KEK_LEVEL_ROOM_MODELS * desc->rooms_count * sizeof(KEK_BrushList));
    if (!joined) {
        return kek_level_fail_(level, KEK_LEVEL_NO_MEMORY, 0);
    }
    joined_count = kek_level_joined_(desc, joined);
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        const KEK_LevelRoomDesc* src = &desc->rooms[r];
        KEK_LevelRoom* room = &level->rooms[r];

        room->volume_count = src->volume_count;
        for (uint8_t i = 0; i < src->volume_count; ++i) {
            room->volume[i] = src->volume[i];
        }
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_LevelBrushes* group = &src->models[g];
            room->models[g] = KEK_MODEL_HANDLE_INVALID;
            if (group->count == 0) {
                continue;
            }
            room->models[g] = kek_brush_model_joined(e, group->brushes, group->count, joined, joined_count,
                                                     group->texture, group->repeat);
            if (room->models[g] == KEK_MODEL_HANDLE_INVALID) {
                kek_arena_temp_release(&e->arena, mark);
                return kek_level_fail_(level, KEK_LEVEL_NO_MEMORY, r);
            }
            for (uint16_t i = 0; i < group->count; ++i) {
                level->solids[level->solids_count++] = group->brushes[i].box;
            }
        }
    }
    kek_arena_temp_release(&e->arena, mark);
    level->rooms_count = desc->rooms_count;
    level->portals_count = desc->portals_count;
    level->spawn = desc->spawn;
    level->spawn_yaw = desc->spawn_yaw;
    level->spawn_room = kek_level_locate(level, desc->spawn, KEK_LEVEL_ROOM_NONE);
    return KEK_LEVEL_OK;
}

int kek_level_add_solid(KEK_Level* level, KEK_AABB box) {
    if (!level || level->solids_count >= KEK_LEVEL_SOLIDS_MAX) {
        return 0;
    }
    level->solids[level->solids_count++] = box;
    return 1;
}

/* ---- Where things are ---- */

uint16_t kek_level_locate(const KEK_Level* level, KEK_FVec3 p, uint16_t hint) {
    if (!level || !kek_level_finite_(p)) {
        return KEK_LEVEL_ROOM_NONE;
    }
    if (hint < level->rooms_count && kek_level_room_holds_(&level->rooms[hint], p)) {
        return hint;
    }
    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        if (kek_level_room_holds_(&level->rooms[r], p)) {
            return r;
        }
    }
    return KEK_LEVEL_ROOM_NONE;
}

/* Where along from -> to, as t in [after, 1], the segment leaves `room`
   through portal p: it has to end strictly on the far side and pass the
   plane within the rectangle. -1 when it does not. */
static float kek_level_crossing_(const KEK_LevelPortal* p, uint16_t room, KEK_FVec3 from, KEK_FVec3 to,
                                 float after) {
    int axis = p->axis;
    float c = kek_level_axis_(p->rect.min, axis);
    /* The side the room is on: -1 below the plane, +1 above it. */
    float side = p->rooms[0] == room ? -1.f : 1.f;
    float f = kek_level_axis_(from, axis) - c, t_end = kek_level_axis_(to, axis) - c;
    float t;

    if (!(side * t_end < 0.f) || !(side * f >= -KEK_LEVEL_EPSILON)) {
        return -1.f;
    }
    t = f == t_end ? 0.f : f / (f - t_end);
    if (t < 0.f) {
        t = 0.f;
    }
    if (t < after) {
        return -1.f;
    }
    for (int a = 0; a < 3; ++a) {
        float at;
        if (a == axis) {
            continue;
        }
        at = kek_level_axis_(from, a) + t * (kek_level_axis_(to, a) - kek_level_axis_(from, a));
        if (at < kek_level_axis_(p->rect.min, a) - KEK_LEVEL_EPSILON
            || at > kek_level_axis_(p->rect.max, a) + KEK_LEVEL_EPSILON) {
            return -1.f;
        }
    }
    return t;
}

uint16_t kek_level_track(const KEK_Level* level, uint16_t room, KEK_FVec3 from, KEK_FVec3 to) {
    uint16_t through = KEK_LEVEL_ROOM_NONE; /* the portal just crossed, not to go back through */
    float after = 0.f;

    if (!level || room >= level->rooms_count || !kek_level_finite_(from) || !kek_level_finite_(to)) {
        return kek_level_locate(level, to, KEK_LEVEL_ROOM_NONE);
    }
    for (int crossing = 0; crossing < KEK_LEVEL_TRACK_CROSSINGS_; ++crossing) {
        const KEK_LevelRoom* r = &level->rooms[room];
        uint16_t best = KEK_LEVEL_ROOM_NONE;
        float best_t = 2.f;

        for (uint16_t i = 0; i < r->portals_count; ++i) {
            uint16_t p = level->room_portals[r->portals_first + i];
            float t;
            if (p == through) {
                continue;
            }
            t = kek_level_crossing_(&level->portals[p], room, from, to, after);
            if (t >= 0.f && t < best_t) {
                best = p;
                best_t = t;
            }
        }
        if (best == KEK_LEVEL_ROOM_NONE) {
            break;
        }
        room = level->portals[best].rooms[level->portals[best].rooms[0] == room ? 1 : 0];
        through = best;
        after = best_t;
    }
    if (kek_level_room_holds_(&level->rooms[room], to)) {
        return room;
    }
    return kek_level_locate(level, to, room);
}

/* ---- What the camera sees ---- */

static int kek_level_rect_empty_(KEK_LevelRect r) {
    return r.x0 >= r.x1 || r.y0 >= r.y1;
}

static KEK_LevelRect kek_level_rect_clip_(KEK_LevelRect a, KEK_LevelRect b) {
    return (KEK_LevelRect){KEK_MAX(a.x0, b.x0), KEK_MAX(a.y0, b.y0), KEK_MIN(a.x1, b.x1), KEK_MIN(a.y1, b.y1)};
}

/* Whether a holds all of b; an empty b is held by anything. */
static int kek_level_rect_holds_(KEK_LevelRect a, KEK_LevelRect b) {
    return kek_level_rect_empty_(b)
        || (!kek_level_rect_empty_(a) && a.x0 <= b.x0 && a.y0 <= b.y0 && a.x1 >= b.x1 && a.y1 >= b.y1);
}

static KEK_LevelRect kek_level_rect_union_(KEK_LevelRect a, KEK_LevelRect b) {
    if (kek_level_rect_empty_(a)) {
        return b;
    }
    if (kek_level_rect_empty_(b)) {
        return a;
    }
    return (KEK_LevelRect){KEK_MIN(a.x0, b.x0), KEK_MIN(a.y0, b.y0), KEK_MAX(a.x1, b.x1), KEK_MAX(a.y1, b.y1)};
}

/* What the walk needs of the view, worked out once a frame. */
typedef struct KEK_LevelView_ {
    KEK_FVec3 camera;
    KEK_Mat3 rotation;
    float focal, aspect, half_w, half_h;
    float near;
    /* Where a portal is cut short of the camera, in view depth: see
       kek_level_portal_rect_. */
    float cut;
    KEK_LevelRect screen;
} KEK_LevelView_;

static float kek_level_clampf_(float v, float lo, float hi) {
    /* NaN to hi: a projection that went wrong shows more, not less. */
    return v >= lo ? (v <= hi ? v : hi) : (v < lo ? lo : hi);
}

/* The part of the screen a portal covers, before the margin: the box round
   the projection of whatever of it lies at view depth cut or more. Returns 0
   when none of it does.

   Why cut and not the near plane: a pixel the room behind shows in is a ray
   from the camera through the portal to something at near or deeper, and
   where it passes the portal it can be much shallower than near, when the
   doorway is to one side. That point is on screen, inside the frustum, so its
   depth is at least its distance times the cosine of the frustum's widest
   angle, which is what cut is with near for the distance. Anything shallower
   than cut is nearer the camera than near, and kek_level_see has already
   taken a portal that near to show everything. */
static int kek_level_portal_rect_(const KEK_LevelView_* v, const KEK_LevelPortal* p, KEK_LevelRect* out) {
    KEK_FVec3 corners[4], clipped[8];
    int a0 = p->axis == 0 ? 1 : 0, a1 = p->axis == 2 ? 1 : 2;
    int n = 0;
    float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
    float w = 2.f * v->half_w, h = 2.f * v->half_h;

    for (int k = 0; k < 4; ++k) {
        KEK_FVec3 c = p->rect.min;
        float u = (k == 1 || k == 2) ? kek_level_axis_(p->rect.max, a0) : kek_level_axis_(p->rect.min, a0);
        float s = k >= 2 ? kek_level_axis_(p->rect.max, a1) : kek_level_axis_(p->rect.min, a1);
        if (a0 == 0) c.x = u; else c.y = u;
        if (a1 == 1) c.y = s; else c.z = s;
        corners[k] = kek_mat3_apply(v->rotation, (KEK_FVec3){c.x - v->camera.x, c.y - v->camera.y,
                                                              c.z - v->camera.z});
    }
    /* The loop of corners cut by z >= cut, one plane, Sutherland-Hodgman. */
    for (int k = 0; k < 4; ++k) {
        KEK_FVec3 a = corners[k], b = corners[(k + 1) % 4];
        float da = a.z - v->cut, db = b.z - v->cut;
        if (da >= 0.f) {
            clipped[n++] = a;
        }
        if ((da < 0.f && db > 0.f) || (da > 0.f && db < 0.f)) {
            float t = da / (da - db);
            clipped[n++] = (KEK_FVec3){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), v->cut};
        }
    }
    if (n == 0) {
        return 0;
    }
    for (int k = 0; k < n; ++k) {
        float inv_z = 1.f / clipped[k].z;
        float sx = (clipped[k].x * v->focal * inv_z / v->aspect + 1.f) * v->half_w;
        float sy = (1.f - clipped[k].y * v->focal * inv_z) * v->half_h;
        /* Clamped a little past the screen before anything is an int; a
           corner at the edge of cut projects far outside it. */
        sx = kek_level_clampf_(sx, -16.f, w + 16.f);
        sy = kek_level_clampf_(sy, -16.f, h + 16.f);
        x0 = KEK_MIN(x0, sx);
        y0 = KEK_MIN(y0, sy);
        x1 = KEK_MAX(x1, sx);
        y1 = KEK_MAX(y1, sy);
    }
    out->x0 = (int32_t)floorf(x0) - KEK_LEVEL_RECT_MARGIN_;
    out->y0 = (int32_t)floorf(y0) - KEK_LEVEL_RECT_MARGIN_;
    out->x1 = (int32_t)floorf(x1) + 1 + KEK_LEVEL_RECT_MARGIN_;
    out->y1 = (int32_t)floorf(y1) + 1 + KEK_LEVEL_RECT_MARGIN_;
    return 1;
}

/* Square of the distance from p to the portal's rectangle. */
static float kek_level_portal_distance2_(const KEK_LevelPortal* portal, KEK_FVec3 p) {
    KEK_FVec3 q = {
        kek_level_clampf_(p.x, portal->rect.min.x, portal->rect.max.x),
        kek_level_clampf_(p.y, portal->rect.min.y, portal->rect.max.y),
        kek_level_clampf_(p.z, portal->rect.min.z, portal->rect.max.z)
    };
    q = (KEK_FVec3){p.x - q.x, p.y - q.y, p.z - q.z};
    return q.x * q.x + q.y * q.y + q.z * q.z;
}

static uint16_t kek_level_see_everything_(KEK_Level* level, KEK_LevelRect screen) {
    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        level->seen[r] = 1;
        level->rects[r] = screen;
    }
    level->seen_count = level->rooms_count;
    return level->seen_count;
}

uint16_t kek_level_see(KEK_engine* e, KEK_Level* level) {
    /* The work list: rooms whose rectangle grew since they were last walked
       from. A room is on it at most once, so it never holds more than every
       room. */
    uint16_t queue[KEK_LEVEL_ROOMS_MAX];
    uint8_t queued[KEK_LEVEL_ROOMS_MAX];
    unsigned head = 0, length = 0, steps = 0;
    KEK_LevelView_ v;
    uint16_t room;

    if (!level) {
        return 0;
    }
    memset(level->seen, 0, sizeof(level->seen));
    memset(level->rects, 0, sizeof(level->rects));
    level->seen_count = 0;
    if (!e || !e->view_valid) {
        return 0;
    }

    v.camera = e->view_camera.position;
    v.rotation = e->view_rotation;
    v.focal = e->view_focal_length;
    v.aspect = e->view_aspect_ratio;
    v.half_w = e->view_half_w;
    v.half_h = e->view_half_h;
    v.near = e->view_camera.near_plane;
    /* The cosine of the angle from the view axis to a corner of the frustum:
       a corner is at (aspect, 1) / focal across for a depth of 1. */
    v.cut = v.near / sqrtf(1.f + (v.aspect * v.aspect + 1.f) / (v.focal * v.focal));
    v.screen = (KEK_LevelRect){0, 0, e->w, e->h};

    room = level->camera_room == KEK_LEVEL_ROOM_NONE
        ? kek_level_locate(level, v.camera, KEK_LEVEL_ROOM_NONE)
        : kek_level_track(level, level->camera_room, level->camera_at, v.camera);
    level->camera_room = room;
    level->camera_at = v.camera;

    if (level->see_all || room == KEK_LEVEL_ROOM_NONE || !(v.cut > 0.f)) {
        return kek_level_see_everything_(level, v.screen);
    }

    memset(queued, 0, sizeof(queued));
    level->seen[room] = 1;
    level->rects[room] = v.screen;
    queue[0] = room;
    queued[room] = 1;
    length = 1;

    while (length > 0) {
        const KEK_LevelRoom* r;
        uint16_t from = queue[head];
        KEK_LevelRect within;

        head = (head + 1) % KEK_LEVEL_ROOMS_MAX;
        --length;
        queued[from] = 0;
        if (++steps > KEK_LEVEL_WALK_STEPS_) {
            return kek_level_see_everything_(level, v.screen);
        }
        r = &level->rooms[from];
        within = level->rects[from];

        for (uint16_t i = 0; i < r->portals_count; ++i) {
            const KEK_LevelPortal* p = &level->portals[level->room_portals[r->portals_first + i]];
            uint16_t to = p->rooms[p->rooms[0] == from ? 1 : 0];
            KEK_LevelRect through;

            if (p->closed) {
                continue;
            }
            if (kek_level_portal_distance2_(p, v.camera) < v.near * v.near) {
                through = within;
            } else if (!kek_level_portal_rect_(&v, p, &through)) {
                continue;
            } else {
                through = kek_level_rect_clip_(through, within);
            }
            if (kek_level_rect_holds_(level->rects[to], through)) {
                continue;
            }
            level->rects[to] = kek_level_rect_union_(level->rects[to], through);
            level->seen[to] = 1;
            if (!queued[to]) {
                queue[(head + length) % KEK_LEVEL_ROOMS_MAX] = to;
                queued[to] = 1;
                ++length;
            }
        }
    }

    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        level->seen_count = (uint16_t)(level->seen_count + level->seen[r]);
    }
    return level->seen_count;
}

void kek_level_draw(KEK_engine* e, KEK_Level* level) {
    static const KEK_Transform3D identity = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_TextureWarpMode warp;

    if (!e || !level || !kek_level_see(e, level)) {
        return;
    }
    warp = kek_texture_get_warp_mode(e);
    kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT);
    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        if (!level->seen[r]) {
            continue;
        }
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            KEK_model* m = kek_model_get(e, level->rooms[r].models[g]);
            if (m) {
                kek_3d_draw_model(e, m, identity);
            }
        }
    }
    kek_texture_set_warp_mode(e, warp);
}
