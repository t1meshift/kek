/* Sprites: stepping and events, the choice among eight views, and drawing
   into a guarded frame. Sets are built by hand here, atlas included, so that
   none of it depends on the loader (test_file_sprite.c has that).

   As in test_render_3d the assertions are the ones float cannot move: what
   is hidden behind a nearer surface, what the transparent index leaves alone,
   how many pixels a dither takes, that the scissor and the frame bound it,
   and which side of a sprite shows from where. Where a sprite lands is
   worked out from the camera's projection (focal length 1 / tan(fov / 2),
   100 pixels either way from the middle at 320 x 200). */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_brush.h"
#include "kek_sprite.h"
#include "kek_texture.h"
#include "test_support.h"

#define PI_F 3.14159265f

#define NO_PIXEL 255
#define BOX_LEFT 5
#define BOX_RIGHT 6
#define STAR 7
#define MAN_COLOR(d) (10 + (d))
#define FOG_COLOR 77
#define BACKDROP 9

enum { BOX, STAR_SPRITE, MAN, PUFF, BARE };

static KEK_engine e;
static KEK_SpriteSet set;
static KEK_camera camera;
static uint8_t snapshot[KEK_TEST_FRAME_MAX_PIXELS];

static void fill_rect(KEK_texture* t, int x, int y, int w, int h, uint8_t c) {
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            t->data[(size_t)(y + j) * t->width + (size_t)(x + i)] = c;
        }
    }
}

static KEK_SpriteDef* add_sprite(const char* name, float ppm, uint8_t flags) {
    KEK_SpriteDef* d = &set.sprites[set.sprites_count++];
    memset(d, 0, sizeof *d);
    strncpy(d->name, name, sizeof d->name - 1);
    d->pixels_per_metre = ppm;
    d->flags = flags;
    d->first_frame = set.frames_count;
    d->first_clip = set.clips_count;
    d->first_event = set.events_count;
    return d;
}

static void add_frame(KEK_SpriteDef* d, int x, int y, int w, int h, int px, int py, uint8_t flags) {
    KEK_SpriteFrame* f = &set.frames[set.frames_count++];
    f->x = (uint16_t)x;
    f->y = (uint16_t)y;
    f->w = (uint16_t)w;
    f->h = (uint16_t)h;
    f->pivot_x = (int16_t)px;
    f->pivot_y = (int16_t)py;
    f->flags = flags;
    ++d->frames_count;
}

static void add_clip(KEK_SpriteDef* d, const char* name, int first, int steps, float fps, uint8_t flags, uint8_t dirs) {
    KEK_AnimClip* c = &set.clips[set.clips_count];
    memset(c, 0, sizeof *c);
    strncpy(c->name, name, sizeof c->name - 1);
    c->first_frame = (uint16_t)first;
    c->frames_count = (uint16_t)steps;
    c->fps = fps;
    c->flags = flags;
    c->first_event = (uint16_t)(set.events_count - d->first_event);
    set.directions[set.clips_count] = dirs;
    ++set.clips_count;
    ++d->clips_count;
}

static void add_event(KEK_SpriteDef* d, KEK_AnimClip* clip, const char* name, int frame) {
    KEK_AnimClipEvent* ev = &set.events[set.events_count++];
    memset(ev, 0, sizeof *ev);
    strncpy(ev->name, name, sizeof ev->name - 1);
    ev->frame = (uint16_t)frame;
    ++d->events_count;
    ++clip->events_count;
}

/* The atlas, 32 x 32 of the transparent index except:
   (0, 0) 8 x 8, the box: left half BOX_LEFT, right half BOX_RIGHT, a 2 x 2
     hole in the left half;
   (8, 0) 8 x 8, the star: all STAR;
   (16, 0) .. the man's five views, 4 x 4 each, colour MAN_COLOR(view);
   (0, 16) 4 x 4, the bare sprite: no clips. */
static void make_set(void) {
    static const int cell[5][2] = {{16, 0}, {20, 0}, {24, 0}, {28, 0}, {16, 4}};
    KEK_TextureHandle atlas = kek_texture_create(&e, 32, 32);
    KEK_texture* t = kek_texture_get(&e, atlas);
    KEK_SpriteDef* d;

    TEST_ASSERT_NOT_NULL(t);
    memset(&set, 0, sizeof set);
    memset(t->data, NO_PIXEL, (size_t)t->width * t->height);
    fill_rect(t, 0, 0, 4, 8, BOX_LEFT);
    fill_rect(t, 4, 0, 4, 8, BOX_RIGHT);
    fill_rect(t, 2, 2, 2, 2, NO_PIXEL);
    fill_rect(t, 8, 0, 8, 8, STAR);
    for (int v = 0; v < 5; ++v) {
        fill_rect(t, cell[v][0], cell[v][1], 4, 4, (uint8_t)MAN_COLOR(v));
    }
    fill_rect(t, 0, 16, 4, 4, 3);
    set.atlas = atlas;
    set.atlas_width = 32;
    set.atlas_height = 32;
    set.transparent = NO_PIXEL;

    /* BOX: 0 frames: the box; 1 mirrored; 2 pivot at the top left. */
    d = add_sprite("box", 4.f, 0);
    add_frame(d, 0, 0, 8, 8, 4, 8, 0);
    add_frame(d, 0, 0, 8, 8, 4, 8, KEK_SPRITE_FRAME_MIRROR);
    add_frame(d, 0, 0, 8, 8, 0, 0, 0);
    add_clip(d, "plain", 0, 1, 4.f, KEK_ANIM_CLIP_LOOP, 1);
    add_clip(d, "mirror", 1, 1, 4.f, KEK_ANIM_CLIP_LOOP, 1);
    add_clip(d, "corner", 2, 1, 4.f, KEK_ANIM_CLIP_LOOP, 1);

    /* STAR: facing, pivot in the middle. */
    d = add_sprite("star", 4.f, KEK_SPRITE_DEF_FACING);
    add_frame(d, 8, 0, 8, 8, 4, 4, 0);
    add_clip(d, "still", 0, 1, 4.f, KEK_ANIM_CLIP_LOOP, 1);

    /* MAN: eight views, 1 m high at 4 pixels a metre, feet at the pivot.
       Views 5, 6 and 7 are views 3, 2 and 1 mirrored. */
    d = add_sprite("man", 4.f, 0);
    for (int v = 0; v < 8; ++v) {
        int src = v <= 4 ? v : 8 - v;
        add_frame(d, cell[src][0], cell[src][1], 4, 4, 2, 4, v > 4 ? KEK_SPRITE_FRAME_MIRROR : 0);
    }
    /* A second step, all view 0 of colour 0 would be dull: the same views. */
    for (int v = 0; v < 8; ++v) {
        int src = v <= 4 ? v : 8 - v;
        add_frame(d, cell[src][0], cell[src][1], 4, 4, 2, 4, v > 4 ? KEK_SPRITE_FRAME_MIRROR : 0);
    }
    add_clip(d, "stand", 0, 1, 4.f, KEK_ANIM_CLIP_LOOP, 8);
    add_clip(d, "walk", 0, 2, 4.f, KEK_ANIM_CLIP_LOOP, 8);
    add_clip(d, "wave", 0, 1, 4.f, KEK_ANIM_CLIP_LOOP, 1);

    /* PUFF: three steps, once, an event on the second. */
    d = add_sprite("puff", 4.f, KEK_SPRITE_DEF_FACING);
    for (int s = 0; s < 3; ++s) {
        add_frame(d, 8, 0, 8, 8, 4, 4, 0);
    }
    add_clip(d, "puff", 0, 3, 10.f, 0, 1);
    add_event(d, &set.clips[set.clips_count - 1], "pop", 1);
    add_clip(d, "loop", 0, 3, 10.f, KEK_ANIM_CLIP_LOOP, 1);

    /* BARE: a frame and no clips. */
    d = add_sprite("bare", 4.f, 0);
    add_frame(d, 0, 16, 4, 4, 2, 4, 0);
}

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
    kek_3d_set_fog(&e, 0.f, 0.f);
    kek_3d_set_fog_color(&e, FOG_COLOR);
    camera = KEK_DEFAULT_CAMERA;
    make_set();
}

void tearDown(void) {
    kek_test_frame_assert_guards();
}

static KEK_Sprite make(int which, float x, float y, float z) {
    KEK_Sprite s;
    kek_sprite_init(&s, &set, (uint16_t)which, (KEK_FVec3){x, y, z});
    return s;
}

static void begin(void) {
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
}

/* Pixels of the frame that hold colour c, and the bounds they lie in. */
typedef struct Extent {
    int count, x0, x1, y0, y1;
} Extent;

static Extent extent_of(int color) {
    Extent r = {0, 1 << 20, -1, 1 << 20, -1};
    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            if (e.fb[(size_t)y * e.w + x] == color) {
                ++r.count;
                r.x0 = x < r.x0 ? x : r.x0;
                r.x1 = x > r.x1 ? x : r.x1;
                r.y0 = y < r.y0 ? y : r.y0;
                r.y1 = y > r.y1 ? y : r.y1;
            }
        }
    }
    return r;
}

static int depth_painted(void) {
    int n = 0;
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        n += e.db[i] != 0;
    }
    return n;
}

static void fill_frame(uint8_t color) {
    memset(e.fb, color, (size_t)e.w * e.h);
}

/* ---- Stepping ---- */

void test_a_sprite_starts_on_clip_zero_at_scale_one_in_no_room(void) {
    KEK_Sprite s = make(PUFF, 1.f, 2.f, 3.f);

    TEST_ASSERT_EQUAL_PTR(&set, s.set);
    TEST_ASSERT_EQUAL_UINT16(PUFF, s.sprite);
    TEST_ASSERT_EQUAL_FLOAT(2.f, s.position.y);
    TEST_ASSERT_EQUAL_FLOAT(1.f, s.scale);
    TEST_ASSERT_EQUAL_UINT8(0, s.flags);
    TEST_ASSERT_EQUAL_UINT16(KEK_SPRITE_NO_ROOM, s.room);
    TEST_ASSERT_EQUAL_UINT16(0, s.anim.clip);
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_frame(&s, 0) - set.sprites[PUFF].first_frame);
}

void test_play_finds_a_clip_by_name_and_restarts_it(void) {
    KEK_Sprite s = make(PUFF, 0.f, 0.f, 1.f);

    TEST_ASSERT_EQUAL_INT(1, kek_sprite_play(&s, "loop"));
    TEST_ASSERT_EQUAL_UINT16(1, s.anim.clip);
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_step(&s, 1, 0.15f, 0, 0));
    TEST_ASSERT_EQUAL_INT16(1, s.anim.shown);
    TEST_ASSERT_EQUAL_INT(1, kek_sprite_play(&s, "loop"));
    TEST_ASSERT_EQUAL_INT16(-1, s.anim.shown);
    /* A clip it does not have: nothing changes. A clip of another sprite of
       the set is not its own. */
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_play(&s, "stand"));
    TEST_ASSERT_EQUAL_UINT16(1, s.anim.clip);
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_play(0, "loop"));
}

/* Events come with the sprite's index in the array, in array order, and an
   empty slot is passed over. */
void test_step_reports_events_with_the_sprite_that_had_them(void) {
    KEK_Sprite sprites[4];
    KEK_SpriteEvent events[8];
    int n;

    memset(sprites, 0, sizeof sprites);
    sprites[1] = make(PUFF, 0.f, 0.f, 1.f);
    sprites[2] = make(STAR_SPRITE, 0.f, 0.f, 1.f);
    sprites[3] = make(PUFF, 0.f, 0.f, 1.f);

    n = kek_sprite_step(sprites, 4, 0.15f, events, 8);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_UINT16(1, events[0].sprite);
    TEST_ASSERT_EQUAL_UINT16(3, events[1].sprite);
    TEST_ASSERT_EQUAL_STRING("pop", events[0].event.name);
    TEST_ASSERT_EQUAL_UINT16(1, events[0].event.frame);
    TEST_ASSERT_EQUAL_UINT16(0, events[0].event.clip);

    /* Not again on the next step, which stays on the same step. */
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_step(sprites, 4, 0.01f, events, 8));
}

void test_step_stops_at_max_events_and_takes_none_without_room(void) {
    KEK_Sprite sprites[3];
    KEK_SpriteEvent events[1];

    for (int i = 0; i < 3; ++i) {
        sprites[i] = make(PUFF, 0.f, 0.f, 1.f);
    }
    TEST_ASSERT_EQUAL_INT(1, kek_sprite_step(sprites, 3, 0.15f, events, 1));
    TEST_ASSERT_EQUAL_UINT16(0, events[0].sprite);
    /* The others still moved on. */
    TEST_ASSERT_EQUAL_INT16(1, sprites[2].anim.shown);

    for (int i = 0; i < 3; ++i) {
        sprites[i] = make(PUFF, 0.f, 0.f, 1.f);
    }
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_step(sprites, 3, 0.15f, 0, 8));
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_step(0, 3, 0.15f, events, 1));
}

void test_a_clip_that_does_not_loop_finishes_on_its_last_frame(void) {
    KEK_Sprite s = make(PUFF, 0.f, 0.f, 1.f);
    int last = set.sprites[PUFF].first_frame + 2;

    TEST_ASSERT_EQUAL_INT(0, s.anim.finished);
    (void)kek_sprite_step(&s, 1, 0.25f, 0, 0);
    TEST_ASSERT_EQUAL_INT(0, s.anim.finished);
    (void)kek_sprite_step(&s, 1, 0.25f, 0, 0);
    TEST_ASSERT_EQUAL_INT(1, s.anim.finished);
    TEST_ASSERT_EQUAL_INT(last, kek_sprite_frame(&s, 0));
    (void)kek_sprite_step(&s, 1, 5.f, 0, 0);
    TEST_ASSERT_EQUAL_INT(1, s.anim.finished);
    TEST_ASSERT_EQUAL_INT(last, kek_sprite_frame(&s, 0));
}

void test_a_clip_that_loops_wraps(void) {
    KEK_Sprite s = make(PUFF, 0.f, 0.f, 1.f);

    (void)kek_sprite_play(&s, "loop");
    (void)kek_sprite_step(&s, 1, 0.25f, 0, 0);
    TEST_ASSERT_EQUAL_INT(2, kek_sprite_frame(&s, 0) - set.sprites[PUFF].first_frame);
    (void)kek_sprite_step(&s, 1, 0.1f, 0, 0);
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_frame(&s, 0) - set.sprites[PUFF].first_frame);
    TEST_ASSERT_EQUAL_INT(0, s.anim.finished);
}

/* ---- The table of a sprite ---- */

void test_a_sprites_table_holds_its_own_clips(void) {
    KEK_AnimTable man = kek_sprite_table(&set, MAN);
    KEK_AnimTable puff = kek_sprite_table(&set, PUFF);

    TEST_ASSERT_EQUAL_UINT16(3, man.clips_count);
    TEST_ASSERT_EQUAL_INT(1, kek_anim_table_find_clip(&man, "walk"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_table_find_clip(&man, "puff"));
    TEST_ASSERT_EQUAL_UINT16(2, puff.clips_count);
    TEST_ASSERT_EQUAL_UINT16(1, puff.events_count);
    TEST_ASSERT_EQUAL_UINT16(16, man.frames_count);
    TEST_ASSERT_NULL(kek_sprite_table(&set, 99).clips);
    TEST_ASSERT_NULL(kek_sprite_table(0, 0).clips);
}

/* ---- The eight views ---- */

/* Where the camera must stand to be at `angle` radians round a sprite
   turned by yaw, from its front towards its left, from the sprite's own
   axes: its front is its model's +Z turned by the yaw (kek_math's matrix),
   its right +X. */
static KEK_FVec3 camera_round(KEK_FVec3 at, float yaw, float angle) {
    KEK_Mat3 m = kek_mat3_from_euler((KEK_FVec3){0.f, yaw, 0.f});
    KEK_FVec3 front = kek_mat3_apply(m, (KEK_FVec3){0.f, 0.f, 1.f});
    KEK_FVec3 right = kek_mat3_apply(m, (KEK_FVec3){1.f, 0.f, 0.f});

    return (KEK_FVec3){at.x + 5.f * (cosf(angle) * front.x - sinf(angle) * right.x), 3.f,
                       at.z + 5.f * (cosf(angle) * front.z - sinf(angle) * right.z)};
}

void test_the_front_of_a_sprite_is_a_models_front(void) {
    for (int i = 0; i < 12; ++i) {
        float yaw = (float)i * PI_F / 6.f;
        KEK_FVec3 at = {1.f, 0.f, -2.f};

        TEST_ASSERT_EQUAL_INT(0, kek_sprite_direction(at, yaw, camera_round(at, yaw, 0.f)));
        TEST_ASSERT_EQUAL_INT(4, kek_sprite_direction(at, yaw, camera_round(at, yaw, PI_F)));
        TEST_ASSERT_EQUAL_INT(2, kek_sprite_direction(at, yaw, camera_round(at, yaw, PI_F / 2.f)));
        TEST_ASSERT_EQUAL_INT(6, kek_sprite_direction(at, yaw, camera_round(at, yaw, -PI_F / 2.f)));
    }
}

void test_each_of_the_eight_views_takes_its_45_degrees(void) {
    KEK_FVec3 at = {0.f, 0.f, 0.f};

    for (int yaw_step = 0; yaw_step < 3; ++yaw_step) {
        float yaw = (float)yaw_step * 1.1f;
        /* Every 5 degrees round, none on a sector's edge (22.5 + 45 k). */
        for (int deg = 0; deg < 360; deg += 5) {
            int want = (int)floorf((float)deg / 45.f + 0.5f) & 7;
            KEK_FVec3 from = camera_round(at, yaw, (float)deg * PI_F / 180.f);

            TEST_ASSERT_EQUAL_INT_MESSAGE(want, kek_sprite_direction(at, yaw, from), "wrong view");
        }
    }
}

void test_the_camera_over_a_sprite_or_at_any_height_sees_the_front(void) {
    KEK_FVec3 at = {2.f, 0.f, 2.f};

    TEST_ASSERT_EQUAL_INT(0, kek_sprite_direction(at, 1.f, (KEK_FVec3){2.f, 50.f, 2.f}));
    TEST_ASSERT_EQUAL_INT(kek_sprite_direction(at, 0.4f, (KEK_FVec3){5.f, 0.f, 0.f}),
                          kek_sprite_direction(at, 0.4f, (KEK_FVec3){5.f, 40.f, 0.f}));
}

/* The frame of a clip of eight views is first + step * 8 + view; of one view,
   first + step, whatever the view asked for. */
void test_frames_are_laid_out_step_by_view(void) {
    KEK_Sprite s = make(MAN, 0.f, 0.f, 5.f);
    int base = set.sprites[MAN].first_frame;

    TEST_ASSERT_EQUAL_INT(base, kek_sprite_frame(&s, 0));
    TEST_ASSERT_EQUAL_INT(base + 5, kek_sprite_frame(&s, 5));
    (void)kek_sprite_play(&s, "walk");
    TEST_ASSERT_EQUAL_INT(base + 3, kek_sprite_frame(&s, 3));
    (void)kek_sprite_step(&s, 1, 0.3f, 0, 0);
    TEST_ASSERT_EQUAL_INT(base + 8 + 3, kek_sprite_frame(&s, 3));
    /* A view out of range is the front. */
    TEST_ASSERT_EQUAL_INT(base + 8, kek_sprite_frame(&s, 8));
    TEST_ASSERT_EQUAL_INT(base + 8, kek_sprite_frame(&s, -1));
    /* One view: the same whichever. */
    (void)kek_sprite_play(&s, "wave");
    TEST_ASSERT_EQUAL_INT(base, kek_sprite_frame(&s, 5));
}

void test_a_sprite_without_clips_shows_its_first_frame(void) {
    KEK_Sprite s = make(BARE, 0.f, 0.f, 5.f);

    TEST_ASSERT_EQUAL_INT(set.sprites[BARE].first_frame, kek_sprite_frame(&s, 0));
    TEST_ASSERT_EQUAL_INT(0, kek_sprite_step(&s, 1, 1.f, 0, 0));
    TEST_ASSERT_EQUAL_INT(set.sprites[BARE].first_frame, kek_sprite_frame(&s, 3));
}

void test_frames_of_an_empty_slot_or_unknown_sprite_are_none(void) {
    KEK_Sprite s = make(MAN, 0.f, 0.f, 5.f);

    s.sprite = 40;
    TEST_ASSERT_EQUAL_INT(-1, kek_sprite_frame(&s, 0));
    s.set = 0;
    TEST_ASSERT_EQUAL_INT(-1, kek_sprite_frame(&s, 0));
    TEST_ASSERT_EQUAL_INT(-1, kek_sprite_frame(0, 0));
}

/* Which picture is on the screen for each way the sprite is turned, with the
   camera fixed: the views' colours, and for the three mirrored views the
   colours of the views they mirror. */
void test_the_view_drawn_is_the_one_the_camera_sees(void) {
    for (int step = 0; step < 24; ++step) {
        KEK_Sprite s = make(MAN, 0.f, 0.f, 4.f);
        /* The camera at the origin is at angle a round the sprite, from its
           front towards its left, when it is turned by pi - a; a is a view's
           middle and 15 degrees to either side. */
        int view = step / 3, off = step % 3 - 1;
        float a = ((float)view * 45.f + (float)off * 15.f) * PI_F / 180.f;
        int want = view <= 4 ? view : 8 - view;

        s.yaw = PI_F - a;
        TEST_ASSERT_EQUAL_INT(view, kek_sprite_direction(s.position, s.yaw, camera.position));

        begin();
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT_MESSAGE(MAN_COLOR(want), kek_test_frame_pixel(&e, 160, 90), "wrong picture");
        TEST_ASSERT_TRUE(extent_of(MAN_COLOR(want)).count > 100);
    }
}

/* ---- Drawing ---- */

void test_a_sprite_stands_on_its_pivot(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    Extent left, right;
    float k = 1.f / tanf(75.f * PI_F / 360.f) * 100.f / 4.f;   /* pixels to a metre at 4 */

    begin();
    kek_sprite_draw(&e, &s, 1);
    left = extent_of(BOX_LEFT);
    right = extent_of(BOX_RIGHT);
    TEST_ASSERT_TRUE(left.count > 0 && right.count > 0);
    /* 2 m wide, 2 m high, the pivot at the middle of the bottom edge: at
       the screen's centre, the feet on the row of the horizon. */
    TEST_ASSERT_INT_WITHIN(2, 160 - (int)(k * 1.f), left.x0);
    TEST_ASSERT_INT_WITHIN(2, 160 + (int)(k * 1.f), right.x1);
    TEST_ASSERT_INT_WITHIN(2, 100, right.y1 + 1);
    TEST_ASSERT_INT_WITHIN(2, 100 - (int)(k * 2.f), right.y0);
    TEST_ASSERT_INT_WITHIN(1, 159, left.x1);
    TEST_ASSERT_INT_WITHIN(1, 160, right.x0);
    /* Nothing else was drawn, hole apart. */
    TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), left.count + right.count);
}

void test_scale_and_distance_scale_the_picture(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    Extent near_, far_, big;

    begin();
    kek_sprite_draw(&e, &s, 1);
    near_ = extent_of(BOX_RIGHT);
    s.position.z = 8.f;
    begin();
    kek_sprite_draw(&e, &s, 1);
    far_ = extent_of(BOX_RIGHT);
    TEST_ASSERT_INT_WITHIN(2, (near_.x1 - near_.x0 + 1) / 2, far_.x1 - far_.x0 + 1);
    TEST_ASSERT_INT_WITHIN(2, (near_.y1 - near_.y0 + 1) / 2, far_.y1 - far_.y0 + 1);
    s.scale = 2.f;
    begin();
    kek_sprite_draw(&e, &s, 1);
    big = extent_of(BOX_RIGHT);
    TEST_ASSERT_INT_WITHIN(2, near_.x1 - near_.x0 + 1, big.x1 - big.x0 + 1);
}

void test_a_pivot_in_the_corner_puts_the_picture_to_its_right_and_below(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    Extent all;

    (void)kek_sprite_play(&s, "corner");
    begin();
    kek_sprite_draw(&e, &s, 1);
    all = extent_of(BOX_RIGHT);
    TEST_ASSERT_INT_WITHIN(1, 160, extent_of(BOX_LEFT).x0);
    TEST_ASSERT_INT_WITHIN(1, 100, extent_of(BOX_LEFT).y0);
    TEST_ASSERT_TRUE(all.x1 > 160 && all.y1 > 100);
}

void test_a_mirror_frame_is_the_picture_turned_round(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);

    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(BOX_LEFT, kek_test_frame_pixel(&e, 150, 80));
    TEST_ASSERT_EQUAL_INT(BOX_RIGHT, kek_test_frame_pixel(&e, 170, 80));
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_pixel(&e, 160 - 80, 80));

    (void)kek_sprite_play(&s, "mirror");
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(BOX_RIGHT, kek_test_frame_pixel(&e, 150, 80));
    TEST_ASSERT_EQUAL_INT(BOX_LEFT, kek_test_frame_pixel(&e, 170, 80));
}

/* A mirrored frame is the other one stepped backwards: every pixel is its
   mirror image about the pivot's column. */
void test_a_mirror_frame_is_exactly_the_mirror_image(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    static uint8_t plain[KEK_TEST_FRAME_MAX_PIXELS];
    Extent whole;

    begin();
    kek_sprite_draw(&e, &s, 1);
    memcpy(plain, e.fb, (size_t)e.w * e.h);
    (void)kek_sprite_play(&s, "mirror");
    begin();
    kek_sprite_draw(&e, &s, 1);
    whole = extent_of(BOX_LEFT);
    TEST_ASSERT_TRUE(whole.count > 0);
    for (int y = 0; y < e.h; ++y) {
        for (int x = 1; x < e.w; ++x) {
            int mx = 319 - x;
            TEST_ASSERT_EQUAL_UINT8(plain[(size_t)y * e.w + (size_t)x], e.fb[(size_t)y * e.w + (size_t)mx]);
        }
    }
}

void test_the_transparent_index_leaves_the_frame_and_the_depth_alone(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    Extent box;
    int solid = 0;

    begin();
    fill_frame(BACKDROP);
    kek_sprite_draw(&e, &s, 1);
    /* The hole is art pixels (2..3, 2..3) of the box, 8.15 screen pixels
       each from its left edge (127) and top (35): x 143..160, y 51..67. */
    TEST_ASSERT_EQUAL_INT(BACKDROP, kek_test_frame_pixel(&e, 150, 60));
    TEST_ASSERT_EQUAL_INT(BOX_LEFT, kek_test_frame_pixel(&e, 150, 80));
    box = extent_of(BOX_LEFT);
    TEST_ASSERT_TRUE(box.count > 0);
    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            uint8_t c = e.fb[(size_t)y * e.w + x];
            if (c == BOX_LEFT || c == BOX_RIGHT) {
                ++solid;
                TEST_ASSERT_TRUE(e.db[(size_t)y * e.w + x] != 0);
            } else {
                TEST_ASSERT_EQUAL_UINT8(BACKDROP, c);
                TEST_ASSERT_EQUAL_UINT16(0, e.db[(size_t)y * e.w + x]);
            }
        }
    }
    TEST_ASSERT_EQUAL_INT(depth_painted(), solid);
}

/* ---- Depth ---- */

/* What the depth buffer holds for a surface z away: 1 / z at 65535 * near. */
static uint16_t depth_at(float z) {
    return (uint16_t)(65535.0 * (double)camera.near_plane / (double)z);
}

void test_what_is_nearer_hides_a_sprite_and_what_is_behind_does_not(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    int opaque;

    begin();
    kek_sprite_draw(&e, &s, 1);
    opaque = extent_of(STAR).count;
    TEST_ASSERT_TRUE(opaque > 1000);

    /* A depth buffer that holds something nearer than any pixel of it. */
    begin();
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        e.db[i] = 65535;
    }
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));

    /* Left half nearer: the right half shows, and writes depth where it does. */
    begin();
    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < 160; ++x) {
            e.db[(size_t)y * e.w + x] = 65535;
        }
    }
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_TRUE(extent_of(STAR).x0 >= 160);
    TEST_ASSERT_INT_WITHIN(opaque / 10, opaque / 2, extent_of(STAR).count);

    /* Something behind only: all of it shows, over it. */
    begin();
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        e.db[i] = 1;
        e.fb[i] = BACKDROP;
    }
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(opaque, extent_of(STAR).count);
}

/* A wall drawn by the rasteriser, nearer than the sprite, over its middle:
   the sprite shows round it and not through it. */
void test_a_wall_in_front_hides_the_part_of_the_sprite_behind_it(void) {
    static const KEK_Brush wall = {{{-0.2f, -1.f, 2.f}, {0.2f, 3.f, 2.5f}}, 12, 0};
    KEK_ModelHandle h = kek_brush_model(&e, &wall, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f);
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    static const KEK_Transform3D id = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    int wall_pixels;

    TEST_ASSERT_NOT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, h);
    begin();
    kek_3d_draw_model(&e, kek_model_get(&e, h), id);
    memcpy(snapshot, e.fb, (size_t)e.w * e.h);
    wall_pixels = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(wall_pixels > 1000);
    kek_sprite_draw(&e, &s, 1);
    /* Not a pixel of the wall is changed, and the star shows to either side
       of it and above it. */
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        if (snapshot[i] != 0) {
            TEST_ASSERT_EQUAL_UINT8(snapshot[i], e.fb[i]);
        }
    }
    TEST_ASSERT_TRUE(extent_of(STAR).count > 100);
    TEST_ASSERT_EQUAL_UINT8(snapshot[(size_t)100 * e.w + 160], kek_test_frame_pixel(&e, 160, 100));
    TEST_ASSERT_NOT_EQUAL_INT(STAR, kek_test_frame_pixel(&e, 160, 100));
    TEST_ASSERT_EQUAL_INT(STAR, kek_test_frame_pixel(&e, 135, 100));
    TEST_ASSERT_EQUAL_INT(STAR, kek_test_frame_pixel(&e, 185, 100));
    TEST_ASSERT_TRUE(extent_of(STAR).x1 - extent_of(STAR).x0 > 50);
}

/* A sprite stands for something with a body: a quarter of its width nearer
   than its pivot. A wall a hair behind the pivot does not cut it; one in
   front of its front does. */
void test_a_sprite_is_a_quarter_of_its_width_nearer_than_its_pivot(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);   /* 2 m wide: 0.5 nearer */
    int shown;

    begin();
    kek_sprite_draw(&e, &s, 1);
    shown = extent_of(STAR).count;

    for (int i = 0; i < 3; ++i) {
        /* Depth at 1 / z, the buffer's scale: 65535 * near / z. */
        float z = i == 0 ? 3.9f : i == 1 ? 3.7f : 3.3f;
        begin();
        for (size_t p = 0; p < (size_t)e.w * e.h; ++p) {
            e.db[p] = depth_at(z);
        }
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT(i < 2 ? shown : 0, extent_of(STAR).count);
    }
}

/* ---- Translucency ---- */

void test_a_dithered_sprite_draws_half_or_a_quarter_of_its_pixels_and_no_depth(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    int opaque, half, quarter;

    begin();
    kek_sprite_draw(&e, &s, 1);
    opaque = extent_of(STAR).count;
    TEST_ASSERT_EQUAL_INT(opaque, depth_painted());

    s.flags = KEK_SPRITE_DITHER_50;
    begin();
    kek_sprite_draw(&e, &s, 1);
    half = extent_of(STAR).count;
    TEST_ASSERT_INT_WITHIN(opaque / 20, opaque / 2, half);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, depth_painted(), "a dithered sprite wrote depth");

    s.flags = KEK_SPRITE_DITHER_25;
    begin();
    kek_sprite_draw(&e, &s, 1);
    quarter = extent_of(STAR).count;
    TEST_ASSERT_INT_WITHIN(opaque / 10, opaque / 4, quarter);
    TEST_ASSERT_EQUAL_INT(0, depth_painted());

    /* Both: the sparser. */
    s.flags = KEK_SPRITE_DITHER_25 | KEK_SPRITE_DITHER_50;
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(quarter, extent_of(STAR).count);
}

/* A checkerboard: no two neighbouring pixels of a row are both drawn. */
void test_the_half_dither_is_a_checkerboard(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);

    s.flags = KEK_SPRITE_DITHER_50;
    begin();
    kek_sprite_draw(&e, &s, 1);
    for (int y = 40; y < 160; ++y) {
        for (int x = 100; x < 220; ++x) {
            TEST_ASSERT_FALSE(kek_test_frame_pixel(&e, x, y) == STAR && kek_test_frame_pixel(&e, x + 1, y) == STAR);
            TEST_ASSERT_FALSE(kek_test_frame_pixel(&e, x, y) == STAR && kek_test_frame_pixel(&e, x, y + 1) == STAR);
        }
    }
}

/* A dithered sprite is still hidden by what is nearer, and does not hide what
   is behind the pixels it leaves; nor what it draws over. */
void test_a_dithered_sprite_is_tested_against_depth_and_hides_nothing(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);

    s.flags = KEK_SPRITE_DITHER_50;
    begin();
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        e.db[i] = 65535;
    }
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));

    /* Drawn over the world's far wall, then a nearer thing at the same
       pixels, which is not hidden by the dither it came after. */
    begin();
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        e.db[i] = depth_at(20.f);
    }
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_TRUE(extent_of(STAR).count > 0);
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        TEST_ASSERT_EQUAL_UINT16(depth_at(20.f), e.db[i]);
    }
}

/* ---- Clipping ---- */

void test_the_scissor_bounds_a_sprite(void) {
    KEK_Sprite s = make(BOX, 0.f, 0.f, 4.f);
    Extent a, b;

    begin();
    kek_3d_set_scissor(&e, 150, 70, 170, 98);
    kek_sprite_draw(&e, &s, 1);
    a = extent_of(BOX_LEFT);
    b = extent_of(BOX_RIGHT);
    TEST_ASSERT_TRUE(a.count > 0 && b.count > 0);
    TEST_ASSERT_TRUE(a.x0 >= 150 && b.x1 < 170);
    TEST_ASSERT_TRUE(a.y0 >= 70 && a.y1 < 98 && b.y0 >= 70 && b.y1 < 98);
    TEST_ASSERT_EQUAL_INT((170 - 150) * (98 - 70), a.count + b.count);

    /* Wholly outside it: nothing. */
    begin();
    kek_3d_set_scissor(&e, 0, 0, 20, 20);
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

/* A scissor does not change which pixels land where: what is inside it is
   what the unclipped sprite has there. */
void test_a_scissored_sprite_is_the_whole_one_cut(void) {
    KEK_Sprite s = make(MAN, 0.5f, 0.f, 4.f);

    s.yaw = PI_F;
    begin();
    kek_sprite_draw(&e, &s, 1);
    memcpy(snapshot, e.fb, (size_t)e.w * e.h);
    begin();
    kek_3d_set_scissor(&e, 170, 70, 185, 99);
    kek_sprite_draw(&e, &s, 1);
    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            int inside = x >= 170 && x < 185 && y >= 70 && y < 99;
            TEST_ASSERT_EQUAL_UINT8(inside ? snapshot[(size_t)y * e.w + (size_t)x] : 0, e.fb[(size_t)y * e.w + (size_t)x]);
        }
    }
}

/* The frame's own edges, every one, with the guards watching. */
void test_a_sprite_over_the_frames_edges_is_cut_there(void) {
    static const float at[4][3] = {{-3.5f, 0.f, 4.f}, {3.5f, 0.f, 4.f}, {0.f, 2.5f, 4.f}, {0.f, -1.5f, 4.f}};

    for (int i = 0; i < 4; ++i) {
        KEK_Sprite s = make(STAR_SPRITE, at[i][0], at[i][1], at[i][2]);
        begin();
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_TRUE_MESSAGE(extent_of(STAR).count > 0, "nothing of a sprite half on the frame");
    }
    /* Huge, and at the near plane's edge. */
    {
        KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 0.2f);
        s.scale = 50.f;
        begin();
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT(e.w * e.h, extent_of(STAR).count);
    }
}

void test_a_sprite_behind_the_camera_or_out_of_its_depth_range_draws_nothing(void) {
    static const float z[] = {-4.f, 0.f, 0.05f, 0.099f, 1500.f, 1e30f};

    for (size_t i = 0; i < sizeof z / sizeof z[0]; ++i) {
        KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, z[i]);
        begin();
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, kek_test_frame_painted(&e), "drawn out of range");
    }
    {
        /* Not finite: nothing, and no crash. */
        KEK_Sprite s = make(STAR_SPRITE, NAN, 0.f, 4.f);
        begin();
        kek_sprite_draw(&e, &s, 1);
        s.position = (KEK_FVec3){0.f, INFINITY, 4.f};
        kek_sprite_draw(&e, &s, 1);
        s.position = (KEK_FVec3){0.f, 0.f, 4.f};
        s.scale = NAN;
        kek_sprite_draw(&e, &s, 1);
        s.scale = 0.f;
        kek_sprite_draw(&e, &s, 1);
        s.scale = -1.f;
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    }
}

void test_empty_hidden_and_unknown_sprites_draw_nothing(void) {
    KEK_Sprite s[3];

    s[0] = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    s[0].flags = KEK_SPRITE_HIDDEN;
    memset(&s[1], 0, sizeof s[1]);
    s[2] = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    s[2].sprite = 30;
    begin();
    kek_sprite_draw(&e, s, 3);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_sprite_draw(&e, 0, 3);
    kek_sprite_draw(0, s, 3);
}

/* A set whose mark was released has an atlas that does not resolve. */
void test_a_sprite_of_a_released_set_draws_nothing(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);
    KEK_Sprite s;
    KEK_SpriteSet other = set;

    other.atlas = kek_texture_create(&e, 32, 32);
    s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    s.set = &other;
    memset(kek_texture_get(&e, other.atlas)->data, STAR, (size_t)32 * 32);
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_TRUE(extent_of(STAR).count > 0);
    kek_texture_destroy(&e, other.atlas);
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_arena_release(&e, mark);
}

void test_the_view_must_have_begun(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);

    kek_test_frame_clear(&e);
    e.view_valid = 0;
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

/* ---- Fog ---- */

void test_a_sprite_wholly_fogged_is_dropped(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);

    for (int mode = 0; mode < 2; ++mode) {
        kek_3d_set_fog(&e, 1.f, 3.f);
        kek_3d_set_fog_mode(&e, mode ? KEK_FOG_DISSOLVE : KEK_FOG_COLOR);
        begin();
        kek_sprite_draw(&e, &s, 1);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
        TEST_ASSERT_EQUAL_INT(0, depth_painted());
    }
}

/* Fog a third of the way: about a third of the pixels are the fog colour. */
void test_colour_fog_paints_its_share_of_the_pixels_the_fog_colour(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    int opaque, fogged;

    begin();
    kek_sprite_draw(&e, &s, 1);
    opaque = extent_of(STAR).count;
    kek_3d_set_fog(&e, 2.f, 8.f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    fogged = extent_of(FOG_COLOR).count;
    TEST_ASSERT_INT_WITHIN(opaque / 10, opaque / 3, fogged);
    TEST_ASSERT_EQUAL_INT(opaque, fogged + extent_of(STAR).count);
    /* Both write depth: a fogged pixel is a pixel. */
    TEST_ASSERT_EQUAL_INT(opaque, depth_painted());
}

/* Dissolving fog leaves its share of pixels as they were, colour and depth. */
void test_dissolving_fog_leaves_its_share_of_the_pixels_alone(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    int opaque, left;

    begin();
    kek_sprite_draw(&e, &s, 1);
    opaque = extent_of(STAR).count;
    kek_3d_set_fog(&e, 2.f, 8.f);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    begin();
    fill_frame(BACKDROP);
    kek_sprite_draw(&e, &s, 1);
    left = extent_of(STAR).count;
    TEST_ASSERT_INT_WITHIN(opaque / 10, opaque * 2 / 3, left);
    TEST_ASSERT_EQUAL_INT(0, extent_of(FOG_COLOR).count);
    TEST_ASSERT_EQUAL_INT(left, depth_painted());
    TEST_ASSERT_EQUAL_INT(e.w * e.h - left, extent_of(BACKDROP).count);
}

/* The sprite's fog is the world's: the same dither at the same fog. A flat
   triangle at the sprite's depth with the same coverage fogs the same
   pixels. */
void test_fog_takes_the_pixels_a_triangles_fog_does(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    KEK_3D_ProjectedVertex v[3];
    static uint8_t sprite_fb[KEK_TEST_FRAME_MAX_PIXELS];

    kek_3d_set_fog(&e, 2.f, 8.f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    memcpy(sprite_fb, e.fb, (size_t)e.w * e.h);

    /* A big triangle across the frame, at depth 4 and fog 1/3 everywhere,
       in the star's colour. */
    begin();
    for (int i = 0; i < 3; ++i) {
        v[i].depth = 4.f;
        v[i].inv_z = 0.25f;
        v[i].u_over_z = 0.f;
        v[i].v_over_z = 0.f;
        v[i].shade = 0.f;
        v[i].fog = 1.f / 3.f;
    }
    v[0].screen = (KEK_IVec2){-10, -10};
    v[1].screen = (KEK_IVec2){400, -10};
    v[2].screen = (KEK_IVec2){-10, 300};
    kek_3d_triangle(&e, v, STAR);
    for (int y = 60; y < 100; ++y) {
        for (int x = 140; x < 180; ++x) {
            /* Wherever the sprite is, it is the colour the triangle is
               there: its own or the fog's. */
            if (sprite_fb[(size_t)y * e.w + (size_t)x] != 0) {
                TEST_ASSERT_EQUAL_UINT8(e.fb[(size_t)y * e.w + (size_t)x], sprite_fb[(size_t)y * e.w + (size_t)x]);
            }
        }
    }
}

/* ---- Light ---- */

static uint8_t shaded(int level, uint8_t color) {
    return e.shading_palette[(size_t)level * 256u + color];
}

void test_a_sprite_takes_the_lights_brightness_as_one_shade(void) {
    KEK_Sprite s = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    int dark_and_bright;

    /* Full brightness: the colour of the art. */
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_TRUE(extent_of(STAR).count > 0);

    /* None: the darkest row of the table, every pixel. */
    kek_3d_set_light_brightness(&e, 0.f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_NOT_EQUAL_UINT8(STAR, shaded(KEK_PALETTE_SHADING_LEVELS - 1, STAR));
    TEST_ASSERT_EQUAL_INT(0, extent_of(STAR).count);
    TEST_ASSERT_TRUE(extent_of(shaded(KEK_PALETTE_SHADING_LEVELS - 1, STAR)).count > 1000);
    TEST_ASSERT_EQUAL_INT(extent_of(shaded(KEK_PALETTE_SHADING_LEVELS - 1, STAR)).count, kek_test_frame_painted(&e));

    /* Half: between two rows, dithered by the same pattern as a face's. */
    kek_3d_set_light_brightness(&e, 0.5f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    {
        /* 1.5 levels: rows 1 and 2, each a half. */
        int a = extent_of(shaded(1, STAR)).count, b = extent_of(shaded(2, STAR)).count;
        dark_and_bright = a + b;
        TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), dark_and_bright);
        TEST_ASSERT_INT_WITHIN(dark_and_bright / 8, dark_and_bright / 2, a);
    }

    /* Lit by nothing: its flag, or the engine's fullbright. */
    s.flags = KEK_SPRITE_FULLBRIGHT;
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), extent_of(STAR).count);
    s.flags = 0;
    kek_3d_set_fullbright(&e, 1);
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), extent_of(STAR).count);
}

/* The direction of the light does not matter: a sprite has no side to turn
   from it. */
void test_the_lights_direction_is_not_looked_at(void) {
    KEK_Sprite s = make(MAN, 0.f, 0.f, 4.f);

    s.yaw = PI_F;
    kek_3d_set_light_brightness(&e, 0.3f);
    kek_3d_set_light(&e, (KEK_FVec3){1.f, -1.f, 1.f}, 0.2f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    memcpy(snapshot, e.fb, (size_t)e.w * e.h);
    kek_3d_set_light(&e, (KEK_FVec3){-1.f, 0.f, -1.f}, 0.9f);
    begin();
    kek_sprite_draw(&e, &s, 1);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(snapshot, e.fb, (size_t)e.w * e.h);
}

/* ---- Orientation ---- */

static Extent drawn_rows(const KEK_Sprite* s, int color) {
    begin();
    kek_sprite_draw(&e, s, 1);
    return extent_of(color);
}

void test_upright_and_facing_are_one_picture_while_the_camera_looks_level(void) {
    KEK_Sprite up = make(STAR_SPRITE, 0.7f, 0.2f, 4.f), facing = up;

    up.flags = KEK_SPRITE_UPRIGHT;
    facing.flags = KEK_SPRITE_FACING;
    begin();
    kek_sprite_draw(&e, &up, 1);
    memcpy(snapshot, e.fb, (size_t)e.w * e.h);
    begin();
    kek_sprite_draw(&e, &facing, 1);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(snapshot, e.fb, (size_t)e.w * e.h);

    /* The default is the sprite's own: the star is facing, the box upright. */
    {
        KEK_Sprite star = make(STAR_SPRITE, 0.7f, 0.2f, 4.f);
        KEK_Sprite box = make(BOX, 0.7f, 0.2f, 4.f);
        KEK_Sprite box_facing = box;

        box_facing.flags = KEK_SPRITE_FACING;
        begin();
        kek_sprite_draw(&e, &star, 1);
        TEST_ASSERT_EQUAL_INT(extent_of(STAR).count, kek_test_frame_painted(&e));
        /* Same flat picture at level view whichever. */
        begin();
        kek_sprite_draw(&e, &box, 1);
        memcpy(snapshot, e.fb, (size_t)e.w * e.h);
        begin();
        kek_sprite_draw(&e, &box_facing, 1);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(snapshot, e.fb, (size_t)e.w * e.h);
    }
}

/* Looking down, a thing standing on the floor is seen from above: its height
   shortens, and it does not lean, so its columns stay where they were. A
   facing sprite is a rectangle of the same size whichever way the camera
   points. */
void test_an_upright_sprite_foreshortens_under_pitch_and_a_facing_one_does_not(void) {
    KEK_Sprite up = make(STAR_SPRITE, 0.f, -2.5f, 5.f), facing = up;
    Extent pitched_up, pitched_facing;

    up.flags = KEK_SPRITE_UPRIGHT;
    facing.flags = KEK_SPRITE_FACING;
    camera.position.y = 0.f;

    camera.rotation.x = -0.5f;
    pitched_up = drawn_rows(&up, STAR);
    pitched_facing = drawn_rows(&facing, STAR);
    TEST_ASSERT_TRUE(pitched_up.count > 0 && pitched_facing.count > 0);
    /* The facing one is 2 m at the pivot's depth, a rectangle. */
    {
        KEK_FVec3 pivot = kek_3d_world_to_view(up.position, &camera);
        float f = 1.f / tanf(75.f * PI_F / 360.f);

        TEST_ASSERT_INT_WITHIN(2, (int)(2.f * f * 100.f / pivot.z), pitched_facing.y1 - pitched_facing.y0 + 1);
        TEST_ASSERT_INT_WITHIN(2, pitched_facing.x1 - pitched_facing.x0, pitched_up.x1 - pitched_up.x0);
    }
    TEST_ASSERT_TRUE_MESSAGE(pitched_up.y1 - pitched_up.y0 < pitched_facing.y1 - pitched_facing.y0 - 4
                             || pitched_up.y1 - pitched_up.y0 > pitched_facing.y1 - pitched_facing.y0 + 4,
                             "an upright sprite under pitch is as tall as a facing one");
    /* Its top and bottom edges are where its top and bottom points project,
       by the camera's own projection. */
    {
        KEK_FVec3 top = kek_3d_world_to_view((KEK_FVec3){0.f, -2.5f + 1.f, 5.f}, &camera);
        KEK_FVec3 bottom = kek_3d_world_to_view((KEK_FVec3){0.f, -2.5f - 1.f, 5.f}, &camera);
        float f = 1.f / tanf(75.f * PI_F / 360.f);
        int row_top = (int)((1.f - top.y * f / top.z) * 100.f + 0.5f);
        int row_bottom = (int)((1.f - bottom.y * f / bottom.z) * 100.f);

        TEST_ASSERT_INT_WITHIN(2, row_top, pitched_up.y0);
        TEST_ASSERT_INT_WITHIN(2, row_bottom, pitched_up.y1);
    }
}

/* ---- Passes ---- */

static KEK_Level level;

/* Three rooms: 0 lit and dark with a ceiling, 1 open to the sky and unlit,
   2 not seen. */
static void make_level(void) {
    memset(&level, 0, sizeof level);
    level.rooms_count = 3;
    level.rooms[0].lit = 1;
    level.rooms[0].light = (KEK_LevelRoomLight){{0.f, -1.f, 0.f}, 0.f, 0.f};
    level.rooms[1].sky = 1;
    level.seen[0] = 1;
    level.seen[1] = 1;
    level.seen[2] = 0;
}

/* Pixels of colour c between columns x0 and x1. */
static int count_in(int x0, int x1, int color) {
    int n = 0;
    for (int y = 0; y < e.h; ++y) {
        for (int x = x0; x < x1; ++x) {
            n += e.fb[(size_t)y * e.w + (size_t)x] == color;
        }
    }
    return n;
}

/* Four sprites 2 m apart across the frame, each 0.8 m wide, at x = 62, 127,
   192 and 258: rooms 0, 1, 2 and none; seen is rooms 0 and 2. */
void test_the_seen_pass_skips_the_rooms_not_seen_and_draws_the_roomless(void) {
    KEK_Sprite s[4];
    uint8_t seen[3] = {1, 0, 1};

    for (int i = 0; i < 4; ++i) {
        s[i] = make(STAR_SPRITE, -3.f + 2.f * (float)i, 0.f, 4.f);
        s[i].scale = 0.4f;
    }
    s[0].room = 0;
    s[1].room = 1;
    s[2].room = 2;
    s[3].room = KEK_SPRITE_NO_ROOM;
    begin();
    kek_sprite_draw_seen(&e, s, 4, seen, 3);
    TEST_ASSERT_TRUE(count_in(0, 95, STAR) > 100);
    TEST_ASSERT_EQUAL_INT(0, count_in(95, 160, STAR));
    TEST_ASSERT_TRUE(count_in(160, 225, STAR) > 100);
    TEST_ASSERT_TRUE(count_in(225, 320, STAR) > 100);

    /* A room past rooms is drawn like none; a null seen draws all. */
    s[1].room = 7;
    begin();
    kek_sprite_draw_seen(&e, s, 4, seen, 3);
    TEST_ASSERT_TRUE(count_in(95, 160, STAR) > 100);
    s[1].room = 1;
    begin();
    kek_sprite_draw_seen(&e, s, 4, 0, 0);
    TEST_ASSERT_TRUE(count_in(95, 160, STAR) > 100);
}

void test_the_level_pass_lights_and_fogs_by_room_and_puts_the_engines_light_back(void) {
    KEK_Sprite s[3];
    KEK_light before;
    uint8_t dark = shaded(KEK_PALETTE_SHADING_LEVELS - 1, STAR);

    make_level();
    kek_3d_set_light_brightness(&e, 0.9f);
    kek_3d_set_fog(&e, 2.f, 8.f);
    /* x 111: room 0, dark and with a ceiling: fog colour. x 160: room 1,
       open to the sky: dissolving fog, lit as the light was set. x 209: in no
       room: as the light and fog mode were set. All a third fogged. */
    s[0] = make(STAR_SPRITE, -1.5f, 0.f, 4.f);
    s[0].room = 0;
    s[1] = make(STAR_SPRITE, 0.f, 0.f, 4.f);
    s[1].room = 1;
    s[2] = make(STAR_SPRITE, 1.5f, 0.f, 4.f);
    s[2].room = KEK_SPRITE_NO_ROOM;
    for (int i = 0; i < 3; ++i) {
        s[i].scale = 0.3f;
    }
    before = e.light;
    begin();
    fill_frame(BACKDROP);
    kek_sprite_draw_level(&e, s, 3, &level);
    TEST_ASSERT_EQUAL_MEMORY(&before, &e.light, sizeof before);

    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            uint8_t c = kek_test_frame_pixel(&e, x, y);
            if (c == BACKDROP) {
                continue;
            }
            if (x < 135) {
                TEST_ASSERT_TRUE(c == dark || c == FOG_COLOR);
            } else if (x < 185) {
                /* A fogged pixel here is left, never the fog colour. */
                TEST_ASSERT_TRUE(c == STAR || c == shaded(1, STAR));
            } else {
                TEST_ASSERT_TRUE(c == STAR || c == shaded(1, STAR) || c == FOG_COLOR);
            }
        }
    }
    TEST_ASSERT_TRUE(count_in(0, 135, dark) > 100);
    TEST_ASSERT_TRUE(count_in(0, 135, FOG_COLOR) > 100);
    TEST_ASSERT_TRUE(count_in(135, 185, STAR) > 100);
    TEST_ASSERT_TRUE(count_in(185, 320, FOG_COLOR) > 100);

    /* The room not seen: its sprite is not there. */
    s[1].room = 2;
    begin();
    kek_sprite_draw_level(&e, s, 3, &level);
    TEST_ASSERT_EQUAL_INT(0, count_in(135, 185, STAR) + count_in(135, 185, shaded(1, STAR))
                             + count_in(135, 185, FOG_COLOR) + count_in(135, 185, dark));
    /* A null level is the plain pass, whatever the rooms. */
    begin();
    kek_sprite_draw_level(&e, s, 3, 0);
    TEST_ASSERT_TRUE(count_in(135, 185, FOG_COLOR) > 100);
    TEST_ASSERT_EQUAL_MEMORY(&before, &e.light, sizeof before);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_sprite_starts_on_clip_zero_at_scale_one_in_no_room);
    RUN_TEST(test_play_finds_a_clip_by_name_and_restarts_it);
    RUN_TEST(test_step_reports_events_with_the_sprite_that_had_them);
    RUN_TEST(test_step_stops_at_max_events_and_takes_none_without_room);
    RUN_TEST(test_a_clip_that_does_not_loop_finishes_on_its_last_frame);
    RUN_TEST(test_a_clip_that_loops_wraps);
    RUN_TEST(test_a_sprites_table_holds_its_own_clips);
    RUN_TEST(test_the_front_of_a_sprite_is_a_models_front);
    RUN_TEST(test_each_of_the_eight_views_takes_its_45_degrees);
    RUN_TEST(test_the_camera_over_a_sprite_or_at_any_height_sees_the_front);
    RUN_TEST(test_frames_are_laid_out_step_by_view);
    RUN_TEST(test_a_sprite_without_clips_shows_its_first_frame);
    RUN_TEST(test_frames_of_an_empty_slot_or_unknown_sprite_are_none);
    RUN_TEST(test_the_view_drawn_is_the_one_the_camera_sees);
    RUN_TEST(test_a_sprite_stands_on_its_pivot);
    RUN_TEST(test_scale_and_distance_scale_the_picture);
    RUN_TEST(test_a_pivot_in_the_corner_puts_the_picture_to_its_right_and_below);
    RUN_TEST(test_a_mirror_frame_is_the_picture_turned_round);
    RUN_TEST(test_a_mirror_frame_is_exactly_the_mirror_image);
    RUN_TEST(test_the_transparent_index_leaves_the_frame_and_the_depth_alone);
    RUN_TEST(test_what_is_nearer_hides_a_sprite_and_what_is_behind_does_not);
    RUN_TEST(test_a_wall_in_front_hides_the_part_of_the_sprite_behind_it);
    RUN_TEST(test_a_sprite_is_a_quarter_of_its_width_nearer_than_its_pivot);
    RUN_TEST(test_a_dithered_sprite_draws_half_or_a_quarter_of_its_pixels_and_no_depth);
    RUN_TEST(test_the_half_dither_is_a_checkerboard);
    RUN_TEST(test_a_dithered_sprite_is_tested_against_depth_and_hides_nothing);
    RUN_TEST(test_the_scissor_bounds_a_sprite);
    RUN_TEST(test_a_scissored_sprite_is_the_whole_one_cut);
    RUN_TEST(test_a_sprite_over_the_frames_edges_is_cut_there);
    RUN_TEST(test_a_sprite_behind_the_camera_or_out_of_its_depth_range_draws_nothing);
    RUN_TEST(test_empty_hidden_and_unknown_sprites_draw_nothing);
    RUN_TEST(test_a_sprite_of_a_released_set_draws_nothing);
    RUN_TEST(test_the_view_must_have_begun);
    RUN_TEST(test_a_sprite_wholly_fogged_is_dropped);
    RUN_TEST(test_colour_fog_paints_its_share_of_the_pixels_the_fog_colour);
    RUN_TEST(test_dissolving_fog_leaves_its_share_of_the_pixels_alone);
    RUN_TEST(test_fog_takes_the_pixels_a_triangles_fog_does);
    RUN_TEST(test_a_sprite_takes_the_lights_brightness_as_one_shade);
    RUN_TEST(test_the_lights_direction_is_not_looked_at);
    RUN_TEST(test_upright_and_facing_are_one_picture_while_the_camera_looks_level);
    RUN_TEST(test_an_upright_sprite_foreshortens_under_pitch_and_a_facing_one_does_not);
    RUN_TEST(test_the_seen_pass_skips_the_rooms_not_seen_and_draws_the_roomless);
    RUN_TEST(test_the_level_pass_lights_and_fogs_by_room_and_puts_the_engines_light_back);
    return UNITY_END();
}
