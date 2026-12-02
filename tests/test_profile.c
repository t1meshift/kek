/* The profiler (kek_profile.h): that its counters say what a frame did, in
   numbers a scene fixes, and that stages are timed from the clock handed in.
   Built against a kek with KEK_PROFILE whatever the build's own option
   (tests/CMakeLists.txt), so the default build checks the profiler's code
   too. The clock here is a counter that moves one tick a read, so every time
   is a count of reads. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_model.h"
#include "kek_profile.h"
#include "kek_sprite.h"
#include "kek_texture.h"
#include "test_support.h"

static KEK_engine e;
static uint32_t ticks;

static uint32_t tick_clock(void* context) {
    (void)context;
    return ticks++;
}

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
    ticks = 0;
}

void tearDown(void) {
    kek_test_frame_assert_guards();
}

static KEK_3D_ProjectedVertex vertex(int x, int y, float z, float u, float v) {
    KEK_3D_ProjectedVertex p;
    p.screen.x = x;
    p.screen.y = y;
    p.depth = z;
    p.inv_z = 1.f / z;
    p.u_over_z = u / z;
    p.v_over_z = v / z;
    p.shade = 0.f;
    p.fog = 0.f;
    return p;
}

/* The whole frame as two triangles, at one depth or receding to the right,
   as the bench's quad. */
static void screen_quad(int textured, float far_z) {
    KEK_3D_ProjectedVertex a[3], b[3];
    int w = e.w - 1, h = e.h - 1;

    a[0] = vertex(0, 0, 2.f, 0.f, 0.f);
    a[1] = vertex(w, 0, far_z, 4.f, 0.f);
    a[2] = vertex(w, h, far_z, 4.f, 4.f);
    b[0] = a[0];
    b[1] = a[2];
    b[2] = vertex(0, h, 2.f, 0.f, 4.f);
    if (textured) {
        const KEK_texture* t = kek_texture_get(&e, kek_default_texture_handle(&e));
        kek_3d_triangle_textured(&e, a, t);
        kek_3d_triangle_textured(&e, b, t);
    } else {
        kek_3d_triangle(&e, a, 20);
        kek_3d_triangle(&e, b, 20);
    }
}

static uint32_t sum(const uint32_t counts[KEK_PROFILE_LOOPS]) {
    uint32_t n = 0;
    int i;
    for (i = 0; i < KEK_PROFILE_LOOPS; ++i) {
        n += counts[i];
    }
    return n;
}

void test_profile_is_built_in(void) {
    TEST_ASSERT_EQUAL_INT(1, kek_profile_enabled());
}

void test_a_full_screen_flat_quad_writes_every_pixel_once(void) {
    const KEK_ProfileCounters* c = &kek_profile_frame(&e)->counters;
    uint32_t area = (uint32_t)e.w * e.h;

    kek_profile_next_frame(&e);
    screen_quad(0, 2.f);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_INT((int)area, kek_test_frame_painted(&e));
    TEST_ASSERT_EQUAL_UINT32(2, c->triangles);
    TEST_ASSERT_EQUAL_UINT32(2, c->triangles_flat);
    TEST_ASSERT_EQUAL_UINT32(area, c->pixels_written[KEK_PROFILE_LOOP_FLAT]);
    /* The diagonal both triangles share is looked at from both sides at a
       pixel or two where the rounding of the two edges meets: overdraw,
       which is what the difference shows. */
    TEST_ASSERT_UINT32_WITHIN(4, area, c->pixels_tested[KEK_PROFILE_LOOP_FLAT]);
    TEST_ASSERT_TRUE(c->pixels_tested[KEK_PROFILE_LOOP_FLAT] >= area);
    TEST_ASSERT_EQUAL_UINT32(area, sum(c->pixels_written));
    /* A span a row a triangle, and every row has one. */
    TEST_ASSERT_EQUAL_UINT32(c->rows, c->spans[KEK_PROFILE_LOOP_FLAT]);
    TEST_ASSERT_TRUE(c->rows >= e.h);

    /* Again at the same depth: every pixel looked at, none in front. */
    screen_quad(0, 2.f);
    kek_profile_next_frame(&e);
    TEST_ASSERT_TRUE(c->pixels_tested[KEK_PROFILE_LOOP_FLAT] >= area);
    TEST_ASSERT_EQUAL_UINT32(0, c->pixels_written[KEK_PROFILE_LOOP_FLAT]);
}

void test_a_receding_textured_quad_goes_perspective_and_divides(void) {
    const KEK_ProfileCounters* c = &kek_profile_frame(&e)->counters;
    uint32_t area = (uint32_t)e.w * e.h;

    kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_REPEAT);
    kek_profile_next_frame(&e);
    screen_quad(1, 12.f);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_UINT32(2, c->triangles_perspective);
    TEST_ASSERT_EQUAL_UINT32(0, c->triangles_affine);
    TEST_ASSERT_UINT32_WITHIN(4, area, sum(c->pixels_tested));
    TEST_ASSERT_EQUAL_UINT32(area, sum(c->pixels_written));
    TEST_ASSERT_EQUAL_UINT32(area, c->pixels_written[KEK_PROFILE_LOOP_TEXELS]);
    /* One divide at each row's start and one at each span's end. */
    TEST_ASSERT_EQUAL_UINT32(c->rows + c->spans[KEK_PROFILE_LOOP_TEXELS], c->divides);
}

void test_the_cube_is_counted_from_model_to_pixels(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_model* cube = kek_model_get(&e, kek_default_cube_model_handle(&e));
    const KEK_ProfileCounters* c = &kek_profile_frame(&e)->counters;
    uint32_t drawn;

    TEST_ASSERT_NOT_NULL(cube);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_profile_next_frame(&e);
    kek_3d_draw_model(&e, cube, (KEK_Transform3D){{0.f, 0.f, 3.f}, {0.4f, 0.7f, 0.f}, {1.f, 1.f, 1.f}});
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_UINT32(1, c->models);
    TEST_ASSERT_EQUAL_UINT32(cube->verts_count, c->vertices);
    TEST_ASSERT_EQUAL_UINT32(cube->faces_count, c->faces);
    /* A closed box seen from outside: some faces turn away, most of them
       caught by their screen corners' winding before the view-space test. */
    TEST_ASSERT_TRUE(c->faces_off_screen + c->faces_back > 0);
    drawn = c->faces - c->faces_out_of_depth - c->faces_off_screen - c->faces_back - c->faces_clipped;
    TEST_ASSERT_EQUAL_UINT32(drawn, c->triangles);
    TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), (int)sum(c->pixels_written));
}

void test_the_sky_alone_fills_the_frame(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_Sky sky;
    const KEK_ProfileCounters* c = &kek_profile_frame(&e)->counters;
    int f;

    /* No faces: every one drawn in the fog colour. */
    for (f = 0; f < KEK_SKY_FACES; ++f) {
        sky.faces[f] = KEK_TEXTURE_HANDLE_INVALID;
    }
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_profile_next_frame(&e);
    kek_3d_draw_sky(&e, &sky);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_UINT32(e.h, c->sky_rows);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)e.w * e.h, c->pixels_written[KEK_PROFILE_LOOP_SKY_FOG]);
    TEST_ASSERT_EQUAL_UINT32(c->sky_segments, c->spans[KEK_PROFILE_LOOP_SKY_FOG]);
}

/* A sprite is a sprite, and its rows are the sprite loop's spans: the pixels
   it looked at and the ones it wrote, the transparent ones among the first
   only. */
void test_a_sprite_is_counted_from_the_sprite_to_its_rows(void) {
    static KEK_SpriteSet set;
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_Sprite sprite;
    const KEK_ProfileCounters* c = &kek_profile_frame(&e)->counters;
    KEK_texture* t;
    int opaque = 0;

    memset(&set, 0, sizeof set);
    set.atlas = kek_texture_create(&e, 8, 8);
    t = kek_texture_get(&e, set.atlas);
    TEST_ASSERT_NOT_NULL(t);
    memset(t->data, 9, (size_t)8 * 8);
    for (int i = 0; i < 4; ++i) {
        t->data[i] = 200;   /* the transparent index */
    }
    set.atlas_width = set.atlas_height = 8;
    set.transparent = 200;
    set.sprites_count = 1;
    set.frames_count = 1;
    strcpy(set.sprites[0].name, "s");
    set.sprites[0].pixels_per_metre = 8.f;
    set.sprites[0].frames_count = 1;
    set.frames[0].w = 8;
    set.frames[0].h = 8;
    set.frames[0].pivot_x = 4;
    set.frames[0].pivot_y = 4;
    kek_sprite_init(&sprite, &set, 0, (KEK_FVec3){0.f, 0.f, 4.f});

    kek_profile_set_clock(&e, tick_clock, 0, 1000.f);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_profile_next_frame(&e);
    kek_sprite_draw(&e, &sprite, 1);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_UINT32(1, c->sprites);
    TEST_ASSERT_TRUE(kek_profile_frame(&e)->ms[KEK_PROFILE_SPRITES] > 0.f);
    TEST_ASSERT_TRUE(c->spans[KEK_PROFILE_LOOP_SPRITE] > 0);
    TEST_ASSERT_TRUE(c->pixels_tested[KEK_PROFILE_LOOP_SPRITE] > c->pixels_written[KEK_PROFILE_LOOP_SPRITE]);
    for (size_t i = 0; i < (size_t)e.w * e.h; ++i) {
        opaque += e.fb[i] != 0;
    }
    TEST_ASSERT_EQUAL_UINT32((uint32_t)opaque, c->pixels_written[KEK_PROFILE_LOOP_SPRITE]);
    TEST_ASSERT_EQUAL_UINT32(sum(c->pixels_written), c->pixels_written[KEK_PROFILE_LOOP_SPRITE]);
}

void test_stages_are_timed_by_the_clock_and_nest(void) {
    const KEK_ProfileFrame* frame = kek_profile_frame(&e);

    kek_profile_set_clock(&e, tick_clock, 0, 1000.f); /* a tick a millisecond */
    kek_profile_next_frame(&e);
    kek_profile_begin(&e, KEK_PROFILE_HUD);
    kek_profile_begin(&e, KEK_PROFILE_HUD); /* inside itself: counted once */
    kek_profile_begin(&e, KEK_PROFILE_PRESENT);
    kek_profile_end(&e, KEK_PROFILE_PRESENT);
    kek_profile_end(&e, KEK_PROFILE_HUD);
    kek_profile_end(&e, KEK_PROFILE_HUD);
    /* Off until kek_profile_set_fine: no reads. */
    kek_profile_begin(&e, KEK_PROFILE_TRIANGLES);
    kek_profile_begin(&e, KEK_PROFILE_RASTER);
    kek_profile_begin(&e, KEK_PROFILE_SPANS);
    kek_profile_end(&e, KEK_PROFILE_SPANS);
    kek_profile_end(&e, KEK_PROFILE_RASTER);
    kek_profile_end(&e, KEK_PROFILE_TRIANGLES);
    kek_profile_next_frame(&e);

    /* Reads 1..5 this frame: HUD at 1 and 4, PRESENT at 2 and 3, the next
       frame at 5, the last at 0. */
    TEST_ASSERT_EQUAL_FLOAT(3.f, frame->ms[KEK_PROFILE_HUD]);
    TEST_ASSERT_EQUAL_FLOAT(1.f, frame->ms[KEK_PROFILE_PRESENT]);
    TEST_ASSERT_EQUAL_FLOAT(0.f, frame->ms[KEK_PROFILE_RASTER]);
    TEST_ASSERT_EQUAL_FLOAT(5.f, frame->frame_ms);
    TEST_ASSERT_EQUAL_UINT32(5, frame->counters.clock_reads);

    /* Reads 1..6 here, the next frame at 7. */
    kek_profile_set_fine(&e, 1);
    kek_profile_begin(&e, KEK_PROFILE_TRIANGLES);
    kek_profile_begin(&e, KEK_PROFILE_RASTER);
    kek_profile_begin(&e, KEK_PROFILE_SPANS);
    kek_profile_end(&e, KEK_PROFILE_SPANS);
    kek_profile_end(&e, KEK_PROFILE_RASTER);
    kek_profile_end(&e, KEK_PROFILE_TRIANGLES);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_FLOAT(5.f, frame->ms[KEK_PROFILE_TRIANGLES]);
    TEST_ASSERT_EQUAL_FLOAT(3.f, frame->ms[KEK_PROFILE_RASTER]);
    TEST_ASSERT_EQUAL_FLOAT(1.f, frame->ms[KEK_PROFILE_SPANS]);
}

void test_a_stage_open_across_frames_is_split_between_them(void) {
    const KEK_ProfileFrame* frame = kek_profile_frame(&e);

    kek_profile_set_clock(&e, tick_clock, 0, 1000.f);
    kek_profile_next_frame(&e);              /* 0 */
    kek_profile_begin(&e, KEK_PROFILE_UPDATE); /* 1 */
    kek_profile_next_frame(&e);              /* 2: 1 ms so far */
    TEST_ASSERT_EQUAL_FLOAT(1.f, frame->ms[KEK_PROFILE_UPDATE]);
    kek_profile_end(&e, KEK_PROFILE_UPDATE);   /* 3 */
    kek_profile_next_frame(&e);              /* 4 */
    TEST_ASSERT_EQUAL_FLOAT(1.f, frame->ms[KEK_PROFILE_UPDATE]);
}

void test_without_a_clock_nothing_is_timed(void) {
    kek_profile_next_frame(&e);
    kek_profile_begin(&e, KEK_PROFILE_HUD);
    kek_profile_end(&e, KEK_PROFILE_HUD);
    kek_profile_next_frame(&e);
    TEST_ASSERT_EQUAL_FLOAT(0.f, kek_profile_frame(&e)->ms[KEK_PROFILE_HUD]);
    TEST_ASSERT_EQUAL_UINT32(0, kek_profile_frame(&e)->counters.clock_reads);
    TEST_ASSERT_EQUAL_FLOAT(0.f, kek_profile_frame(&e)->frame_ms);
}

void test_frames_add_field_by_field(void) {
    KEK_ProfileFrame a, b;

    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    a.ms[KEK_PROFILE_SKY] = 1.5f;
    a.counters.rows = 7;
    a.counters.pixels_written[KEK_PROFILE_LOOP_SKY] = 3;
    b.ms[KEK_PROFILE_SKY] = 2.f;
    b.frame_ms = 4.f;
    b.counters.rows = 5;
    b.counters.clock_reads = 9;
    kek_profile_frame_add(&a, &b);
    TEST_ASSERT_EQUAL_FLOAT(3.5f, a.ms[KEK_PROFILE_SKY]);
    TEST_ASSERT_EQUAL_FLOAT(4.f, a.frame_ms);
    TEST_ASSERT_EQUAL_UINT32(12, a.counters.rows);
    TEST_ASSERT_EQUAL_UINT32(3, a.counters.pixels_written[KEK_PROFILE_LOOP_SKY]);
    TEST_ASSERT_EQUAL_UINT32(9, a.counters.clock_reads);
}

void test_names_cover_every_stage_and_loop(void) {
    TEST_ASSERT_EQUAL_STRING("update", kek_profile_stage_name(KEK_PROFILE_UPDATE));
    TEST_ASSERT_EQUAL_STRING("present", kek_profile_stage_name(KEK_PROFILE_PRESENT));
    TEST_ASSERT_EQUAL_STRING("?", kek_profile_stage_name(KEK_PROFILE_STAGES));
    TEST_ASSERT_EQUAL_STRING("flat", kek_profile_loop_name(KEK_PROFILE_LOOP_FLAT));
    TEST_ASSERT_EQUAL_STRING("sky fog", kek_profile_loop_name(KEK_PROFILE_LOOP_SKY_FOG));
    TEST_ASSERT_EQUAL_STRING("?", kek_profile_loop_name(-1));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_profile_is_built_in);
    RUN_TEST(test_a_full_screen_flat_quad_writes_every_pixel_once);
    RUN_TEST(test_a_receding_textured_quad_goes_perspective_and_divides);
    RUN_TEST(test_the_cube_is_counted_from_model_to_pixels);
    RUN_TEST(test_the_sky_alone_fills_the_frame);
    RUN_TEST(test_a_sprite_is_counted_from_the_sprite_to_its_rows);
    RUN_TEST(test_stages_are_timed_by_the_clock_and_nest);
    RUN_TEST(test_a_stage_open_across_frames_is_split_between_them);
    RUN_TEST(test_without_a_clock_nothing_is_timed);
    RUN_TEST(test_frames_add_field_by_field);
    RUN_TEST(test_names_cover_every_stage_and_loop);
    return UNITY_END();
}
