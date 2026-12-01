/* kek_3d_draw_sky: which pixels it fills, which face lands where, and that
   nothing is left uncovered at any orientation.

   Each face is a 2 x 2 texture of its own four colours, so a pixel says both
   which face it came from and which quarter of it. What it should be is
   worked out here from the header's description, independently of the
   engine's tables: the direction through the pixel's centre, the face its
   largest component points at, and that face's right and up as seen from
   inside, right being up x forward as it is for the camera (+X is right of
   +Z with +Y up). Pixels within a margin of a face's edge or of the line
   between its quarters are not judged: the span steps affine between exact
   ends, which may put them a pixel or two either way. */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_math.h"
#include "kek_texture.h"
#include "test_support.h"

#define SKY_PI 3.14159265358979f
#define SKY_MARGIN 0.08f

static KEK_engine e;
static KEK_Sky sky;

/* The colour of face f's quarter q (0 top left, 1 top right, 2 bottom left,
   3 bottom right): 1..24, none of them the clear's 0. */
static uint8_t sky_color(int face, int quarter) {
    return (uint8_t)(1 + face * 4 + quarter);
}

void setUp(void) {
    int f, q;

    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
    for (f = 0; f < KEK_SKY_FACES; ++f) {
        KEK_texture* t;
        sky.faces[f] = kek_texture_create(&e, 2, 2);
        t = kek_texture_get(&e, sky.faces[f]);
        TEST_ASSERT_NOT_NULL(t);
        for (q = 0; q < 4; ++q) {
            t->data[q] = sky_color(f, q);
        }
    }
}

void tearDown(void) {
    kek_test_frame_assert_guards();
}

static KEK_camera camera_at(float pitch, float yaw, float roll) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    c.rotation = (KEK_FVec3){pitch, yaw, roll};
    return c;
}

static void draw(const KEK_camera* camera) {
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, camera));
    kek_3d_draw_sky(&e, &sky);
}

static KEK_FVec3 cross(KEK_FVec3 a, KEK_FVec3 b) {
    return (KEK_FVec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static float dot(KEK_FVec3 a, KEK_FVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/* The world direction through pixel (x, y)'s centre for this camera. */
static KEK_FVec3 pixel_direction(const KEK_camera* c, int x, int y) {
    float f = 1.f / tanf(c->fov * SKY_PI / 360.f);
    float aspect = (float)e.w / (float)e.h;
    KEK_FVec3 v = {((float)x + 0.5f) / ((float)e.w * 0.5f) - 1.f, 1.f - ((float)y + 0.5f) / ((float)e.h * 0.5f), 1.f};

    v.x *= aspect / f;
    v.y /= f;
    return kek_mat3_apply(kek_mat3_from_euler(c->rotation), v);
}

/* The colour a direction should get, or -1 too near an edge to judge. */
static int expected_color(KEK_FVec3 d) {
    static const KEK_FVec3 FORWARD[KEK_SKY_FACES] = {
        {1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, -1.f}};
    /* Upright sides; the top as pitched up from +Z, the bottom as pitched
       down from it. */
    static const KEK_FVec3 UP[KEK_SKY_FACES] = {
        {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
    int best = 0, f;
    float n, s, t;

    for (f = 1; f < KEK_SKY_FACES; ++f) {
        if (dot(d, FORWARD[f]) > dot(d, FORWARD[best])) {
            best = f;
        }
    }
    n = dot(d, FORWARD[best]);
    s = dot(d, cross(UP[best], FORWARD[best])) / n;
    t = dot(d, UP[best]) / n;
    if (fabsf(s) < SKY_MARGIN || fabsf(t) < SKY_MARGIN || fabsf(s) > 1.f - SKY_MARGIN || fabsf(t) > 1.f - SKY_MARGIN) {
        return -1;
    }
    return sky_color(best, (s > 0.f) + 2 * (t < 0.f));
}

/* Every judged pixel of the frame as expected; returns how many were. */
static int check_view(const KEK_camera* c) {
    int x, y, judged = 0;

    for (y = 0; y < (int)e.h; ++y) {
        for (x = 0; x < (int)e.w; ++x) {
            int want = expected_color(pixel_direction(c, x, y));
            if (want >= 0) {
                char message[96];
                (void)snprintf(message, sizeof message, "pixel %d, %d", x, y);
                TEST_ASSERT_EQUAL_UINT8_MESSAGE((uint8_t)want, kek_test_frame_pixel(&e, x, y), message);
                ++judged;
            }
        }
    }
    return judged;
}

static int is_sky(uint8_t pixel) {
    return pixel >= 1 && pixel <= 24;
}

void test_looking_down_z_shows_its_four_quarters(void) {
    KEK_camera c = camera_at(0.f, 0.f, 0.f);

    /* A 90-degree view: +Z fills the frame from top to bottom, and the
       aspect leaves room for -X and +X at the sides. */
    c.fov = 90.f;
    draw(&c);
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_Z, 0), kek_test_frame_pixel(&e, 120, 50));
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_Z, 1), kek_test_frame_pixel(&e, 200, 50));
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_Z, 2), kek_test_frame_pixel(&e, 120, 150));
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_Z, 3), kek_test_frame_pixel(&e, 200, 150));
    /* -X on the left, its right half against +Z; +X on the right, its left
       half against it. */
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_NEG_X, 1), kek_test_frame_pixel(&e, 10, 50));
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_X, 0), kek_test_frame_pixel(&e, 310, 50));
    TEST_ASSERT_TRUE(check_view(&c) > 40000);
}

void test_each_face_straight_ahead(void) {
    /* Yaw turns from +Z towards -X (kek_mat3_from_euler); pitch up is +x. */
    static const struct { float pitch, yaw; int face; } VIEWS[] = {
        {0.f, 0.f, KEK_SKY_POS_Z},
        {0.f, -SKY_PI / 2.f, KEK_SKY_POS_X},
        {0.f, SKY_PI, KEK_SKY_NEG_Z},
        {0.f, SKY_PI / 2.f, KEK_SKY_NEG_X},
        {SKY_PI / 2.f, 0.f, KEK_SKY_POS_Y},
        {-SKY_PI / 2.f, 0.f, KEK_SKY_NEG_Y},
    };
    size_t i;

    for (i = 0; i < sizeof VIEWS / sizeof VIEWS[0]; ++i) {
        KEK_camera c = camera_at(VIEWS[i].pitch, VIEWS[i].yaw, 0.f);
        int q;
        draw(&c);
        /* The centre is where all four quarters meet: one pixel diagonally
           out from it in each direction is one of them. */
        for (q = 0; q < 4; ++q) {
            int x = (int)e.w / 2 + ((q & 1) ? 10 : -11), y = (int)e.h / 2 + ((q & 2) ? 10 : -11);
            TEST_ASSERT_EQUAL_UINT8(sky_color(VIEWS[i].face, q), kek_test_frame_pixel(&e, x, y));
        }
        TEST_ASSERT_TRUE(check_view(&c) > 30000);
    }
}

/* Pitched up to the zenith and down to the nadir after a turn, and every
   step between: the horizon and the faces stay where the directions say. */
void test_pitch_from_horizon_to_zenith_and_nadir(void) {
    int i;

    for (i = -8; i <= 8; ++i) {
        float pitch = (float)i * (SKY_PI / 16.f);
        KEK_camera c = camera_at(pitch, 0.6f, 0.f);
        draw(&c);
        TEST_ASSERT_TRUE(check_view(&c) > 20000);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 0));
    }
}

void test_fills_exactly_the_pixels_with_empty_depth(void) {
    KEK_camera c = camera_at(0.3f, 1.1f, 0.f);
    static uint16_t depth_before[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    size_t i, pixels = (size_t)e.w * e.h;
    uint32_t seed = 12345u;
    int filled = 0, kept = 0;

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    /* What the world would have left: depth here and there, in runs and
       single pixels, with a colour the sky does not use. */
    for (i = 0; i < pixels; ++i) {
        seed = seed * 1664525u + 1013904223u;
        if ((seed >> 24) < 96 || (i / e.w > 150 && i % e.w < 200)) {
            e.db[i] = (uint16_t)(1 + (seed >> 8) % 65535u);
            e.fb[i] = 200;
        }
        depth_before[i] = e.db[i];
    }
    kek_3d_draw_sky(&e, &sky);
    for (i = 0; i < pixels; ++i) {
        TEST_ASSERT_EQUAL_UINT16(depth_before[i], e.db[i]);
        if (depth_before[i] != 0) {
            TEST_ASSERT_EQUAL_UINT8(200, e.fb[i]);
            ++kept;
        } else {
            TEST_ASSERT_TRUE(is_sky(e.fb[i]));
            ++filled;
        }
    }
    TEST_ASSERT_TRUE(filled > 10000 && kept > 10000);
}

void test_a_full_depth_buffer_draws_nothing(void) {
    KEK_camera c = camera_at(0.f, 0.f, 0.f);
    size_t i;

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    for (i = 0; i < (size_t)e.w * e.h; ++i) {
        e.db[i] = 1;
    }
    kek_3d_draw_sky(&e, &sky);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

void test_turning_moves_it_and_moving_does_not(void) {
    static uint8_t first[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    size_t pixels = (size_t)e.w * e.h;
    KEK_camera c = camera_at(0.2f, 0.4f, 0.f);

    draw(&c);
    memcpy(first, e.fb, pixels);
    c.position = (KEK_FVec3){120.f, -35.f, 4000.f};
    draw(&c);
    TEST_ASSERT_EQUAL_MEMORY(first, e.fb, pixels);
    c.rotation.y += 0.05f;
    draw(&c);
    TEST_ASSERT_TRUE(memcmp(first, e.fb, pixels) != 0);
    c.rotation.y -= 0.05f;
    c.rotation.x += 0.05f;
    draw(&c);
    TEST_ASSERT_TRUE(memcmp(first, e.fb, pixels) != 0);
}

/* The camera at the cube's centre, any way round, any lens: every pixel
   filled, every judged pixel the face it should be. */
void test_no_pixel_left_uncovered_at_random_orientations(void) {
    uint32_t seed = 777u;
    int i;

    for (i = 0; i < 300; ++i) {
        KEK_camera c;
        float r[4];
        int k;
        for (k = 0; k < 4; ++k) {
            seed = seed * 1664525u + 1013904223u;
            r[k] = (float)(seed >> 8) / 16777216.f;
        }
        c = camera_at((r[0] * 2.f - 1.f) * SKY_PI, (r[1] * 2.f - 1.f) * SKY_PI, (r[2] * 2.f - 1.f) * SKY_PI);
        c.fov = 30.f + r[3] * 130.f;
        draw(&c);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 0));
        if (c.fov < 100.f) {
            (void)check_view(&c);
        }
    }
}

void test_odd_frame_sizes_stay_inside_the_frame(void) {
    static const uint16_t SIZES[][2] = {{1, 1}, {7, 3}, {33, 200}, {320, 1}, {97, 61}};
    size_t i;

    for (i = 0; i < sizeof SIZES / sizeof SIZES[0]; ++i) {
        KEK_camera c = camera_at(0.7f, -2.f, 0.3f);
        kek_test_frame_attach(&e, SIZES[i][0], SIZES[i][1]);
        draw(&c);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 0));
        kek_test_frame_assert_guards();
    }
}

void test_a_face_that_does_not_resolve_is_the_fog_colour(void) {
    KEK_camera c = camera_at(0.f, 0.f, 0.f);
    KEK_TextureHandle odd = kek_texture_create(&e, 3, 2);

    kek_3d_set_fog_color(&e, 99);
    sky.faces[KEK_SKY_POS_Z] = KEK_TEXTURE_HANDLE_INVALID;
    sky.faces[KEK_SKY_NEG_X] = odd;
    draw(&c);
    TEST_ASSERT_EQUAL_UINT8(99, kek_test_frame_pixel(&e, 160, 100));
    TEST_ASSERT_EQUAL_UINT8(99, kek_test_frame_pixel(&e, 2, 100));
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_X, 0), kek_test_frame_pixel(&e, 317, 60));
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 0));
}

void test_nothing_without_a_view(void) {
    kek_test_frame_clear(&e);
    kek_3d_draw_sky(&e, &sky);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_3d_draw_sky(0, &sky);
}

void test_draws_into_a_bound_render_target(void) {
    KEK_TextureHandle target = kek_texture_create(&e, 64, 32);
    KEK_texture* t = kek_texture_get(&e, target);
    KEK_camera c = camera_at(0.f, 0.f, 0.f);
    int i;

    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_TRUE(kek_target_bind(&e, target, KEK_TARGET_CLEAR_COLOR));
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_sky(&e, &sky);
    kek_target_restore(&e);
    for (i = 0; i < 64 * 32; ++i) {
        TEST_ASSERT_TRUE(is_sky(t->data[i]));
    }
    /* Straight ahead is +Z, its top left quarter up and to the left. */
    TEST_ASSERT_EQUAL_UINT8(sky_color(KEK_SKY_POS_Z, 0), t->data[12 * 64 + 28]);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_looking_down_z_shows_its_four_quarters);
    RUN_TEST(test_each_face_straight_ahead);
    RUN_TEST(test_pitch_from_horizon_to_zenith_and_nadir);
    RUN_TEST(test_fills_exactly_the_pixels_with_empty_depth);
    RUN_TEST(test_a_full_depth_buffer_draws_nothing);
    RUN_TEST(test_turning_moves_it_and_moving_does_not);
    RUN_TEST(test_no_pixel_left_uncovered_at_random_orientations);
    RUN_TEST(test_odd_frame_sizes_stay_inside_the_frame);
    RUN_TEST(test_a_face_that_does_not_resolve_is_the_fog_colour);
    RUN_TEST(test_nothing_without_a_view);
    RUN_TEST(test_draws_into_a_bound_render_target);
    return UNITY_END();
}
