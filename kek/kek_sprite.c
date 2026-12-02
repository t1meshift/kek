#include "kek_sprite.h"

#include <float.h>
#include <math.h>
#include <string.h>
#include "kek_internal.h"

/* The sprite's definition, or null for a set that has no such sprite or a
   def whose runs are not inside the set's tables: a set the loader made
   always passes, a hand-built one must not index past its arrays. */
static const KEK_SpriteDef* kek_sprite_def_(const KEK_SpriteSet* set, uint16_t sprite) {
    const KEK_SpriteDef* d;

    if (!set || sprite >= set->sprites_count || sprite >= KEK_SPRITE_SPRITES_MAX
        || set->frames_count > KEK_SPRITE_FRAMES_MAX || set->clips_count > KEK_SPRITE_CLIPS_MAX
        || set->events_count > KEK_SPRITE_EVENTS_MAX) {
        return 0;
    }
    d = &set->sprites[sprite];
    if ((uint32_t)d->first_frame + d->frames_count > set->frames_count
        || (uint32_t)d->first_clip + d->clips_count > set->clips_count
        || (uint32_t)d->first_event + d->events_count > set->events_count) {
        return 0;
    }
    return d;
}

int kek_sprite_set_find(const KEK_SpriteSet* set, const char* name) {
    if (!set || !name) {
        return -1;
    }
    for (uint16_t i = 0; i < set->sprites_count && i < KEK_SPRITE_SPRITES_MAX; ++i) {
        if (strncmp(set->sprites[i].name, name, KEK_ANIM_NAME) == 0) {
            return i;
        }
    }
    return -1;
}

KEK_AnimTable kek_sprite_table(const KEK_SpriteSet* set, uint16_t sprite) {
    KEK_AnimTable table = {0, 0, 0, 0, 0};
    const KEK_SpriteDef* d = kek_sprite_def_(set, sprite);

    if (d) {
        table.clips = set->clips + d->first_clip;
        table.clips_count = d->clips_count;
        table.events = set->events + d->first_event;
        table.events_count = d->events_count;
        table.frames_count = d->frames_count;
    }
    return table;
}

void kek_sprite_init(KEK_Sprite* sprite, const KEK_SpriteSet* set, uint16_t index, KEK_FVec3 position) {
    if (!sprite) {
        return;
    }
    memset(sprite, 0, sizeof(*sprite));
    sprite->set = set;
    sprite->sprite = index;
    sprite->position = position;
    sprite->scale = 1.f;
    sprite->room = KEK_SPRITE_NO_ROOM;
    kek_anim_play(&sprite->anim, 0);
}

int kek_sprite_play(KEK_Sprite* sprite, const char* clip) {
    KEK_AnimTable table;
    int index;

    if (!sprite) {
        return 0;
    }
    table = kek_sprite_table(sprite->set, sprite->sprite);
    index = kek_anim_table_find_clip(&table, clip);
    if (index < 0) {
        return 0;
    }
    kek_anim_play(&sprite->anim, (uint16_t)index);
    return 1;
}

int kek_sprite_step(KEK_Sprite* sprites, uint16_t count, float dt, KEK_SpriteEvent* events, int max_events) {
    /* Room for one sprite's events at a step, as kek_entity_step has. */
    KEK_AnimEvent passed[8];
    int n = 0;

    if (!sprites) {
        return 0;
    }
    if (!events || max_events < 0) {
        max_events = 0;
    }
    for (uint16_t i = 0; i < count; ++i) {
        KEK_AnimTable table;
        int room = max_events - n;
        int got;

        if (!sprites[i].set) {
            continue;
        }
        table = kek_sprite_table(sprites[i].set, sprites[i].sprite);
        got = kek_anim_table_step(&table, &sprites[i].anim, dt, passed, room < 8 ? room : 8);
        for (int j = 0; events && j < got; ++j) {
            events[n].sprite = i;
            events[n].event = passed[j];
            ++n;
        }
    }
    return n;
}

int kek_sprite_direction(KEK_FVec3 position, float yaw, KEK_FVec3 camera) {
    /* tan(22.5 degrees): the sectors' edges, so that no angle is taken. */
    const float edge = 0.41421356f;
    float s = sinf(yaw), c = cosf(yaw);
    float dx = camera.x - position.x, dz = camera.z - position.z;
    /* The camera along the sprite's front, (-sin, cos), and along its left,
       the other way from its right, (cos, sin): in a world where +X is to the
       right of one facing +Z. */
    float front = -s * dx + c * dz;
    float left = -c * dx - s * dz;
    float af = fabsf(front), al = fabsf(left);

    if (!(af > 0.f || al > 0.f)) {
        return 0;
    }
    if (al <= edge * af) {
        return front > 0.f ? 0 : 4;
    }
    if (af <= edge * al) {
        return left > 0.f ? 2 : 6;
    }
    if (left > 0.f) {
        return front > 0.f ? 1 : 3;
    }
    return front > 0.f ? 7 : 5;
}

/* The views of the clip the sprite is playing: 8 or 1. */
static int kek_sprite_views_(const KEK_SpriteSet* set, const KEK_SpriteDef* def, const KEK_AnimState* anim) {
    return anim->clip < def->clips_count && set->directions[def->first_clip + anim->clip] == KEK_SPRITE_DIRECTIONS
        ? (int)KEK_SPRITE_DIRECTIONS : 1;
}

int kek_sprite_frame(const KEK_Sprite* sprite, int direction) {
    const KEK_SpriteSet* set;
    const KEK_SpriteDef* def;
    uint32_t local = 0;

    if (!sprite || !sprite->set) {
        return -1;
    }
    set = sprite->set;
    def = kek_sprite_def_(set, sprite->sprite);
    if (!def) {
        return -1;
    }
    if (sprite->anim.clip < def->clips_count) {
        const KEK_AnimClip* clip = &set->clips[def->first_clip + sprite->anim.clip];
        KEK_AnimTable table = kek_sprite_table(set, sprite->sprite);
        int views = kek_sprite_views_(set, def, &sprite->anim);

        if (views == 1 || direction < 0 || direction >= views) {
            direction = 0;
        }
        local = (uint32_t)clip->first_frame
              + (uint32_t)kek_anim_table_clip_frame(&table, &sprite->anim) * (uint32_t)views + (uint32_t)direction;
    }
    if (local >= def->frames_count) {
        return -1;
    }
    return (int)(def->first_frame + local);
}

/* ---- Drawing ----

   A sprite is a rectangle of the atlas stepped across a rectangle of the
   screen, both ends of each axis in fixed point 16.16 so that the loop is
   an add and a shift a pixel. */

/* How a row's pixels are decided, the same for every row of a sprite. */
typedef struct KEK_SpriteRow_ {
    uint16_t* db;                /* the row of the depth buffer and of the frame, indexed by x */
    uint8_t* fb;
    const uint8_t* src;          /* the atlas row, indexed by the fixed-point column */
    const uint8_t* const* rows;  /* the shading table's rows by x & 3 */
    const uint8_t* keep;         /* by x & 3: 0 where translucency leaves the pixel */
    const int32_t* limit;        /* fog's thresholds by x & 3 */
    int32_t fog;
    uint16_t depth;
    uint8_t transparent;
    uint8_t fog_color;
    uint8_t write_depth;
} KEK_SpriteRow_;

/* The three loops differ by what fog does and are otherwise one: a pixel is
   drawn when it is not the transparent index, translucency keeps it, and it
   is nearer than what is there; an opaque sprite writes its depth. The
   fogged share of a pixel is decided as the world's textured spans decide it
   (kek_3d_texels_fog and _dissolve): fog > limit[x & 3]. Each returns what it
   wrote, for the profiler. */
static uint32_t kek_sprite_row_plain_(const KEK_SpriteRow_* r, int x, int end, uint32_t u, uint32_t du) {
    uint16_t* db = r->db;
    uint8_t* fb = r->fb;
    const uint8_t* src = r->src;
    const uint8_t* const* rows = r->rows;
    const uint8_t* keep = r->keep;
    const uint16_t depth = r->depth;
    const uint8_t transparent = r->transparent;
    const uint8_t write_depth = r->write_depth;
    uint32_t written = 0;

    for (; x < end; ++x) {
        uint8_t texel = src[u >> 16];
        u += du;
        if (texel != transparent && keep[x & 3] && depth > db[x]) {
            ++written;
            if (write_depth) {
                db[x] = depth;
            }
            fb[x] = rows[x & 3][texel];
        }
    }
    return written;
}

static uint32_t kek_sprite_row_fog_(const KEK_SpriteRow_* r, int x, int end, uint32_t u, uint32_t du) {
    uint16_t* db = r->db;
    uint8_t* fb = r->fb;
    const uint8_t* src = r->src;
    const uint8_t* const* rows = r->rows;
    const uint8_t* keep = r->keep;
    const uint16_t depth = r->depth;
    const uint8_t transparent = r->transparent;
    const uint8_t write_depth = r->write_depth;
    const uint8_t fog_color = r->fog_color;
    const int32_t fog = r->fog;
    int32_t limit[4];
    uint32_t written = 0;

    memcpy(limit, r->limit, sizeof limit);
    for (; x < end; ++x) {
        uint8_t texel = src[u >> 16];
        u += du;
        if (texel != transparent && keep[x & 3] && depth > db[x]) {
            ++written;
            if (write_depth) {
                db[x] = depth;
            }
            fb[x] = fog > limit[x & 3] ? fog_color : rows[x & 3][texel];
        }
    }
    return written;
}

static uint32_t kek_sprite_row_dissolve_(const KEK_SpriteRow_* r, int x, int end, uint32_t u, uint32_t du) {
    uint16_t* db = r->db;
    uint8_t* fb = r->fb;
    const uint8_t* src = r->src;
    const uint8_t* const* rows = r->rows;
    const uint8_t* keep = r->keep;
    const uint16_t depth = r->depth;
    const uint8_t transparent = r->transparent;
    const uint8_t write_depth = r->write_depth;
    const int32_t fog = r->fog;
    int32_t limit[4];
    uint32_t written = 0;

    memcpy(limit, r->limit, sizeof limit);
    for (; x < end; ++x) {
        uint8_t texel = src[u >> 16];
        u += du;
        if (texel != transparent && keep[x & 3] && depth > db[x] && !(fog > limit[x & 3])) {
            ++written;
            if (write_depth) {
                db[x] = depth;
            }
            fb[x] = rows[x & 3][texel];
        }
    }
    return written;
}

/* Where the pixels first..first+n-1 of the screen land on an axis of the
   frame's rectangle: pixel i's centre, first + i + 0.5, is at (lo, hi)'s
   fraction of the way across it, and the source coordinate is that of the
   `size` pixels of the art, 16.16. Held inside the art whatever the float
   rounding did: the first at least 0, the last below size, so that the loop
   never reads outside the rectangle it was given. */
static void kek_sprite_axis_(float lo, float hi, int first, int n, int size, uint32_t* out_start,
                             uint32_t* out_step) {
    const int64_t limit = (int64_t)size << 16;
    float per_pixel = (float)size / (hi - lo);
    float at = ((float)first + 0.5f - lo) * per_pixel;
    int64_t start, step;

    /* Written so that NaN and infinity fall into the first branch of each. */
    start = !(at > 0.f) ? 0 : at >= (float)size ? limit - 1 : (int64_t)(at * 65536.f);
    step = !(per_pixel < (float)size) ? limit : (int64_t)(per_pixel * 65536.f);
    if (start > limit - 1) {
        start = limit - 1;
    }
    if (n > 1 && start + step * (n - 1) > limit - 1) {
        step = (limit - 1 - start) / (n - 1);
    }
    *out_start = (uint32_t)start;
    *out_step = (uint32_t)step;
}

/* The pixel range [*first, *last) of the screen that the interval (lo, hi)
   covers by pixel centres, inside [clip_lo, clip_hi). Empty for a degenerate
   or off-screen one. The floats are bounded before they become ints. */
static int kek_sprite_cover_(float lo, float hi, int clip_lo, int clip_hi, int* first, int* last) {
    float a = ceilf(lo - 0.5f), b = ceilf(hi - 0.5f);

    if (a < (float)clip_lo) {
        a = (float)clip_lo;
    }
    if (b > (float)clip_hi) {
        b = (float)clip_hi;
    }
    if (!(a < b)) {
        return 0;
    }
    *first = (int)a;
    *last = (int)b;
    return 1;
}

/* Beyond this, in pixels, a sprite is not worth working out: it is a corner
   of the sprite's rectangle at the edge of float's reach. Far past any
   frame, and short of where an int would overflow. */
#define KEK_SPRITE_REACH_ 1e7f

static int kek_sprite_finite_(float v) {
    return fabsf(v) < KEK_SPRITE_REACH_;
}

static void kek_sprite_draw_one_(KEK_engine* e, const KEK_Sprite* spr) {
    const KEK_SpriteSet* set = spr->set;
    const KEK_SpriteDef* def = kek_sprite_def_(set, spr->sprite);
    const KEK_SpriteFrame* fr;
    const KEK_texture* atlas;
    const KEK_camera* camera = &e->view_camera;
    const KEK_light* light = &e->light;
    KEK_FVec3 view;
    KEK_SpriteRow_ row;
    const uint8_t* shade_rows[4][4];
    uint8_t keep[2][4];
    int32_t limits[4][4];
    uint16_t* db;
    uint8_t* fb;
    uint8_t flags = spr->flags;
    float z, inv_z, fog, metres, kx, sx, sy, x0, x1, y0, y1, bias;
    int index, views, mirror, facing, shade;
    int ixa, ixb, iya, iyb;
    uint32_t u, du, v, dv;
    int w, h;

    if (!def || !(spr->scale > 0.f) || !(spr->scale <= 1e6f) || !(def->pixels_per_metre > 0.f)) {
        return;
    }
    if (!e->graphics.sprite_translucency) {
        flags &= (uint8_t)~(KEK_SPRITE_DITHER_50 | KEK_SPRITE_DITHER_25);
    }
    atlas = kek_texture_get(e, set->atlas);
    if (!atlas || !atlas->data || atlas->width != set->atlas_width || atlas->height != set->atlas_height) {
        return;
    }

    view = kek_mat3_apply(e->view_rotation, (KEK_FVec3){
        spr->position.x - camera->position.x,
        spr->position.y - camera->position.y,
        spr->position.z - camera->position.z});
    z = view.z;
    /* Not cut by the near plane: its pivot behind it, or past the far one, and
       it is out. The comparisons are false for NaN too. */
    if (!(z > camera->near_plane && z < camera->far_plane && kek_sprite_finite_(view.x)
          && kek_sprite_finite_(view.y))) {
        return;
    }

    /* Fog from the pivot's depth, as a vertex's (kek_3d.c); complete, it is
       gone, as a triangle with every corner fogged is. */
    fog = kek_fog_enabled_(e) ? (z - light->fog_start) / (light->fog_end - light->fog_start) : 0.f;
    if (fog >= 1.f) {
        return;
    }

    views = kek_sprite_views_(set, def, &spr->anim);
    index = kek_sprite_frame(spr, views == (int)KEK_SPRITE_DIRECTIONS
                                      ? kek_sprite_direction(spr->position, spr->yaw, camera->position) : 0);
    if (index < 0) {
        return;
    }
    fr = &set->frames[index];
    w = fr->w;
    h = fr->h;
    if (w == 0 || h == 0 || (uint32_t)fr->x + fr->w > atlas->width || (uint32_t)fr->y + fr->h > atlas->height) {
        return;
    }
    mirror = (fr->flags & KEK_SPRITE_FRAME_MIRROR) != 0;

    /* The pivot on the screen, and how many pixels of the screen one of the
       art's is: the projection's scale at the pivot's depth. The frame's
       width and height are square pixels here, half_w / aspect being half_h. */
    inv_z = 1.f / z;
    sx = (view.x * e->view_focal_length * inv_z / e->view_aspect_ratio + 1.f) * e->view_half_w;
    sy = (1.f - view.y * e->view_focal_length * inv_z) * e->view_half_h;
    metres = spr->scale / def->pixels_per_metre;
    kx = e->view_focal_length * e->view_half_h * inv_z * metres;

    x0 = sx - (float)(mirror ? w - fr->pivot_x : fr->pivot_x) * kx;
    x1 = x0 + (float)w * kx;
    y0 = sy - (float)fr->pivot_y * kx;
    y1 = y0 + (float)h * kx;

    facing = (flags & KEK_SPRITE_FACING) != 0
          || ((flags & KEK_SPRITE_UPRIGHT) == 0 && (def->flags & KEK_SPRITE_DEF_FACING) != 0);
    if (!facing) {
        /* Its top and bottom as the camera sees them, up the world's Y, for
           its height: under a pitched camera they are at other depths from
           the pivot, and the picture shortens. Its width stays the pivot's,
           and it does not lean. A point behind the near plane keeps the
           flat rectangle. */
        const KEK_Mat3* r = &e->view_rotation;
        float up = (float)fr->pivot_y * metres, down = (float)(h - fr->pivot_y) * metres;
        KEK_FVec3 top = {view.x + r->m[1] * up, view.y + r->m[4] * up, view.z + r->m[7] * up};
        KEK_FVec3 bottom = {view.x - r->m[1] * down, view.y - r->m[4] * down, view.z - r->m[7] * down};

        if (top.z > camera->near_plane && bottom.z > camera->near_plane) {
            y0 = (1.f - top.y * e->view_focal_length / top.z) * e->view_half_h;
            y1 = (1.f - bottom.y * e->view_focal_length / bottom.z) * e->view_half_h;
        }
    }
    if (!(kek_sprite_finite_(x0) && kek_sprite_finite_(x1) && kek_sprite_finite_(y0) && kek_sprite_finite_(y1))
        || !(x1 > x0) || !(y1 > y0)) {
        return;
    }
    /* The frame, cut by the scissor, which is always inside it. */
    if (!kek_sprite_cover_(x0, x1, e->scissor_x0, e->scissor_x1, &ixa, &ixb)
        || !kek_sprite_cover_(y0, y1, e->scissor_y0, e->scissor_y1, &iya, &iyb)) {
        return;
    }
    kek_sprite_axis_(x0, x1, ixa, ixb - ixa, w, &u, &du);
    kek_sprite_axis_(y0, y1, iya, iyb - iya, h, &v, &dv);
    if (mirror) {
        /* Backwards across the rectangle: column c of the art is column
           w - 1 - c, which in 16.16 is (w << 16) - 1 minus where it was. */
        u = (((uint32_t)w << 16) - 1u) - u;
        du = 0u - du;
    }

    KEK_PROFILE_COUNT_(e, sprites, 1);

    /* One shade for the whole sprite, the engine's light's brightness as a
       model's dimming is (kek_3d_draw_model_frame), unless it is lit by
       nothing. The rows it picks, by the pixel's place in the 4x4 pattern.
       Everything a row picks by its y is worked out here, once a sprite:
       a sprite is a few rows of a few pixels, so per-row work was most of
       its cost (callgrind, 4,800 instructions a sprite of ~80 pixels). */
    shade = (flags & KEK_SPRITE_FULLBRIGHT) != 0 || kek_fullbright_(e) ? 0
          : kek_3d_shade_to_fixed((1.f - light->brightness) * (float)(KEK_PALETTE_SHADING_LEVELS - 1));
    kek_3d_shade_rows(e, shade, shade_rows);
    /* Translucency by the checkerboard, or every second pixel of every
       second row: by y & 1 and x & 3. */
    for (int k = 0; k < 4; ++k) {
        for (int odd = 0; odd < 2; ++odd) {
            keep[odd][k] = (flags & KEK_SPRITE_DITHER_25) != 0 ? (uint8_t)(odd == 0 && (k & 1) == 0)
                         : (flags & KEK_SPRITE_DITHER_50) != 0 ? (uint8_t)(((odd + k) & 1) == 0)
                         : 1u;
        }
    }
    /* Fog's thresholds by the world's own tables, by y & 3. */
    for (int k = 0; k < 4; ++k) {
        kek_3d_fog_limits(k, limits[k]);
    }

    /* The depth the sprite is tested and written at: its pivot's, a quarter
       of its width nearer (kek_sprite.h). */
    bias = 0.25f * (float)w * metres;
    memset(&row, 0, sizeof row);
    row.depth = kek_3d_depth_of(e, 1.f / (z - bias > camera->near_plane ? z - bias : camera->near_plane));
    row.transparent = set->transparent;
    row.fog_color = light->fog_color;
    row.fog = kek_3d_fog_to_fixed(fog);
    row.write_depth = (flags & (KEK_SPRITE_DITHER_50 | KEK_SPRITE_DITHER_25)) == 0;

    db = e->db + (size_t)iya * e->w;
    fb = e->fb + (size_t)iya * e->w;
    for (int y = iya; y < iyb; ++y, db += e->w, fb += e->w) {
        uint32_t src_row = v >> 16;
        uint32_t written;

        v += dv;
        if (src_row >= (uint32_t)h) {
            src_row = (uint32_t)h - 1u;
        }
        row.db = db;
        row.fb = fb;
        row.src = atlas->data + (size_t)(fr->y + src_row) * atlas->width + fr->x;
        row.rows = shade_rows[y & 3];
        row.keep = keep[y & 1];
        row.limit = limits[y & 3];
        if (row.fog <= 0) {
            written = kek_sprite_row_plain_(&row, ixa, ixb, u, du);
        } else if (kek_fog_effective_mode_(e) == KEK_FOG_DISSOLVE) {
            written = kek_sprite_row_dissolve_(&row, ixa, ixb, u, du);
        } else {
            written = kek_sprite_row_fog_(&row, ixa, ixb, u, du);
        }
        (void)written;
        KEK_PROFILE_SPAN_(&e->profile.counters, KEK_PROFILE_LOOP_SPRITE, ixb - ixa);
        KEK_PROFILE_WRITTEN_(&e->profile.counters, KEK_PROFILE_LOOP_SPRITE, written);
    }
}

static int kek_sprite_skipped_(const KEK_Sprite* spr, const uint8_t* seen, uint16_t rooms) {
    return !spr->set || (spr->flags & KEK_SPRITE_HIDDEN) != 0 || (seen && spr->room < rooms && !seen[spr->room]);
}

void kek_sprite_draw(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count) {
    kek_sprite_draw_seen(e, sprites, count, 0, 0);
}

void kek_sprite_draw_seen(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count, const uint8_t* seen,
                          uint16_t rooms) {
    if (!e || !sprites || !e->view_valid) {
        return;
    }
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_SPRITES);
    for (uint16_t i = 0; i < count; ++i) {
        if (!kek_sprite_skipped_(&sprites[i], seen, rooms)) {
            kek_sprite_draw_one_(e, &sprites[i]);
        }
    }
    KEK_PROFILE_END_(e, KEK_PROFILE_SPRITES);
}

void kek_sprite_draw_level(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count, const KEK_Level* level) {
    KEK_light light;
    /* The room whose light and fog mode are in force: none, to begin with,
       which no room number is (rooms are below KEK_LEVEL_ROOMS_MAX). */
    uint32_t applied = 0x10000u;

    if (!e || !sprites || !e->view_valid) {
        return;
    }
    if (!level) {
        kek_sprite_draw_seen(e, sprites, count, 0, 0);
        return;
    }
    light = e->light;
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_SPRITES);
    for (uint16_t i = 0; i < count; ++i) {
        const KEK_Sprite* spr = &sprites[i];

        if (kek_sprite_skipped_(spr, level->seen, level->rooms_count)) {
            continue;
        }
        /* As the entity pass does for each entity, once for a run of the
           same room: the caller's light, then the room's if it has one, then
           its fog mode. */
        if (spr->room != applied) {
            e->light = light;
            (void)kek_level_light_room(e, level, spr->room);
            (void)kek_level_fog_room(e, level, spr->room);
            applied = spr->room;
        }
        kek_sprite_draw_one_(e, spr);
    }
    KEK_PROFILE_END_(e, KEK_PROFILE_SPRITES);
    e->light = light;
}
