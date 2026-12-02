/* The 3D rasteriser and depth test against a guarded frame. As in
   test_render_2d, nothing here compares pixels to a reference picture; the
   assertions are the ones float cannot move: nothing outside the frame, the
   nearer surface wins whatever the draw order, what is off screen or behind
   the camera draws nothing, and what covers the screen covers all of it. */

#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_model.h"
#include "kek_texture.h"
#include "test_support.h"

static KEK_engine e;

#define NEAR_INK 2
#define FAR_INK 5

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
}

void tearDown(void) {
}

static KEK_3D_ProjectedVertex vertex(int x, int y, float depth) {
    KEK_3D_ProjectedVertex v;
    v.screen.x = x;
    v.screen.y = y;
    v.depth = depth;
    v.inv_z = 1.f / depth;
    /* UV = screen position / 64, carried as u/z and v/z like the real
       pipeline, so a textured triangle samples well outside [0, 1]. */
    v.u_over_z = ((float)x / 64.f) * v.inv_z;
    v.v_over_z = ((float)y / 64.f) * v.inv_z;
    v.shade = 0.f;
    v.fog = 0.f;
    return v;
}

static void flat(KEK_3D_ProjectedVertex a, KEK_3D_ProjectedVertex b, KEK_3D_ProjectedVertex c, uint8_t color) {
    KEK_3D_ProjectedVertex v[3];
    v[0] = a;
    v[1] = b;
    v[2] = c;
    kek_3d_triangle(&e, v, color);
}

static void textured(KEK_3D_ProjectedVertex a, KEK_3D_ProjectedVertex b, KEK_3D_ProjectedVertex c) {
    KEK_3D_ProjectedVertex v[3];
    v[0] = a;
    v[1] = b;
    v[2] = c;
    kek_3d_triangle_textured(&e, v, kek_texture_get(&e, kek_default_texture_handle(&e)));
}

/* Two triangles over the same ground, one at depth 2 and one at depth 10. */
static void near_square(uint8_t color) {
    flat(vertex(40, 30, 2.f), vertex(140, 30, 2.f), vertex(40, 130, 2.f), color);
    flat(vertex(140, 30, 2.f), vertex(140, 130, 2.f), vertex(40, 130, 2.f), color);
}

static void far_square(uint8_t color) {
    flat(vertex(40, 30, 10.f), vertex(140, 30, 10.f), vertex(40, 130, 10.f), color);
    flat(vertex(140, 30, 10.f), vertex(140, 130, 10.f), vertex(40, 130, 10.f), color);
}

void test_view_near_plane_sets_depth_precision_for_flat_and_textured_triangles(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    size_t center = (size_t)60 * e.w + 60;
    uint16_t default_depth, near_depth;

    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    flat(vertex(40, 40, 3.f), vertex(120, 40, 3.f), vertex(40, 120, 3.f), NEAR_INK);
    default_depth = e.db[center];
    TEST_ASSERT_GREATER_THAN_UINT16(0, default_depth);

    kek_flush_buffers(&e);
    camera.near_plane = 1.f;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    flat(vertex(40, 40, 3.f), vertex(120, 40, 3.f), vertex(40, 120, 3.f), NEAR_INK);
    near_depth = e.db[center];
    TEST_ASSERT_UINT16_WITHIN(1, 21845, near_depth);
    TEST_ASSERT_GREATER_THAN_UINT16(default_depth, near_depth);

    kek_flush_buffers(&e);
    textured(vertex(40, 40, 3.f), vertex(120, 40, 3.f), vertex(40, 120, 3.f));
    TEST_ASSERT_EQUAL_UINT16(near_depth, e.db[center]);
}

/* ---- Depth ---- */

void test_the_nearer_surface_wins_drawn_last(void) {
    far_square(FAR_INK);
    near_square(NEAR_INK);

    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, NEAR_INK));
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, FAR_INK));
    kek_test_frame_assert_guards();
}

void test_the_nearer_surface_wins_drawn_first(void) {
    near_square(NEAR_INK);
    far_square(FAR_INK);

    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, NEAR_INK));
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, FAR_INK));
    kek_test_frame_assert_guards();
}

/* Only where they overlap: the far surface still shows around a nearer one
   that covers part of it. */
void test_the_far_surface_shows_where_nothing_nearer_is(void) {
    flat(vertex(60, 50, 2.f), vertex(80, 50, 2.f), vertex(60, 70, 2.f), NEAR_INK);
    far_square(FAR_INK);

    TEST_ASSERT_EQUAL_UINT8(NEAR_INK, kek_test_frame_pixel(&e, 62, 52));
    TEST_ASSERT_EQUAL_UINT8(FAR_INK, kek_test_frame_pixel(&e, 120, 110));
    TEST_ASSERT_EQUAL_UINT8(0, kek_test_frame_pixel(&e, 200, 150));
    kek_test_frame_assert_guards();
}

/* The depth buffer is 1/z in 16 bits: past its range a surface is as far as a
   pixel can be, which is still nearer than the clear. */
static void square_at(float depth, uint8_t color) {
    flat(vertex(40, 30, depth), vertex(140, 30, depth), vertex(40, 130, depth), color);
    flat(vertex(140, 30, depth), vertex(140, 130, depth), vertex(40, 130, depth), color);
}

void test_a_surface_past_the_depth_range_still_draws(void) {
    square_at(1.e6f, FAR_INK);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, FAR_INK));
    kek_test_frame_assert_guards();
}

/* Nearer than the near plane saturates rather than wrapping round to far. */
void test_a_surface_nearer_than_the_depth_range_stays_nearest(void) {
    square_at(0.001f, NEAR_INK);
    square_at(2.f, FAR_INK);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, NEAR_INK));
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, FAR_INK));
    kek_test_frame_assert_guards();
}

void test_a_vertex_blit_respects_depth_and_the_frame(void) {
    near_square(NEAR_INK);

    kek_3d_blit_vertex(&e, vertex(50, 50, 10.f), FAR_INK);
    TEST_ASSERT_EQUAL_UINT8(NEAR_INK, kek_test_frame_pixel(&e, 50, 50));
    kek_3d_blit_vertex(&e, vertex(50, 50, 1.f), FAR_INK);
    TEST_ASSERT_EQUAL_UINT8(FAR_INK, kek_test_frame_pixel(&e, 50, 50));

    kek_3d_blit_vertex(&e, vertex(-1, 50, 1.f), FAR_INK);
    kek_3d_blit_vertex(&e, vertex(e.w, 50, 1.f), FAR_INK);
    kek_3d_blit_vertex(&e, vertex(50, -1, 1.f), FAR_INK);
    kek_3d_blit_vertex(&e, vertex(50, e.h, 1.f), FAR_INK);
    TEST_ASSERT_EQUAL_INT(1, kek_test_frame_count(&e, FAR_INK));
    kek_test_frame_assert_guards();
}

/* ---- Coverage and bounds ---- */

void test_triangles_wholly_off_each_edge_draw_nothing(void) {
    int w = e.w, h = e.h;

    flat(vertex(10, -300, 2.f), vertex(w - 10, -250, 2.f), vertex(w / 2, -200, 2.f), NEAR_INK);
    flat(vertex(10, h + 200, 2.f), vertex(w / 2, h + 300, 2.f), vertex(w - 10, h + 250, 2.f), NEAR_INK);
    flat(vertex(-300, 5, 2.f), vertex(-250, h - 5, 2.f), vertex(-200, h / 2, 2.f), NEAR_INK);
    flat(vertex(w + 200, 5, 2.f), vertex(w + 250, h - 5, 2.f), vertex(w + 300, h / 2, 2.f), NEAR_INK);
    textured(vertex(10, -300, 2.f), vertex(w - 10, -250, 2.f), vertex(w / 2, -200, 2.f));
    textured(vertex(w + 200, 5, 2.f), vertex(w + 250, h - 5, 2.f), vertex(w + 300, h / 2, 2.f));

    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_test_frame_assert_guards();
}

void test_triangles_hanging_off_every_edge_stay_in_the_frame(void) {
    const int cx[3] = { 0, e.w / 2, e.w - 1 };
    const int cy[3] = { 0, e.h / 2, e.h - 1 };
    int i, j;

    for (i = 0; i < 3; ++i) {
        for (j = 0; j < 3; ++j) {
            int x = cx[i], y = cy[j];
            flat(vertex(x - 40, y - 30, 3.f), vertex(x + 50, y - 10, 4.f), vertex(x - 10, y + 45, 5.f), NEAR_INK);
            flat(vertex(x - 40, y - 30, 3.f), vertex(x - 10, y + 45, 5.f), vertex(x + 50, y - 10, 4.f), NEAR_INK);
            textured(vertex(x + 40, y + 30, 3.f), vertex(x - 50, y + 10, 4.f), vertex(x + 10, y - 45, 5.f));
        }
    }
    kek_test_frame_assert_guards();
}

void test_degenerate_triangles_stay_in_the_frame(void) {
    int w = e.w, h = e.h;

    flat(vertex(5, 5, 2.f), vertex(5, 5, 2.f), vertex(5, 5, 2.f), NEAR_INK);
    flat(vertex(-40, 7, 2.f), vertex(w / 2, 7, 2.f), vertex(w + 40, 7, 2.f), NEAR_INK);
    flat(vertex(-40, -40, 2.f), vertex(20, 20, 2.f), vertex(w + 40, w + 40, 2.f), NEAR_INK);
    flat(vertex(w, h, 2.f), vertex(w, h, 2.f), vertex(w, h, 2.f), NEAR_INK);
    textured(vertex(-40, 7, 2.f), vertex(w / 2, 7, 2.f), vertex(w + 40, 7, 2.f));
    kek_test_frame_assert_guards();
}

/* Both windings: kek_3d_triangle takes either, and either way round the
   frame has to be covered. */
void test_a_triangle_larger_than_the_frame_fills_it(void) {
    int w = e.w, h = e.h;

    flat(vertex(-10 * w, -10 * h, 3.f), vertex(10 * w, -10 * h, 3.f), vertex(w / 2, 10 * h, 3.f), NEAR_INK);
    TEST_ASSERT_EQUAL_INT(w * h, kek_test_frame_count(&e, NEAR_INK));

    kek_test_frame_clear(&e);
    flat(vertex(-10 * w, -10 * h, 3.f), vertex(w / 2, 10 * h, 3.f), vertex(10 * w, -10 * h, 3.f), NEAR_INK);
    TEST_ASSERT_EQUAL_INT(w * h, kek_test_frame_count(&e, NEAR_INK));
    kek_test_frame_assert_guards();
}

/* The default texture has no index 0 anywhere, so a full frame of samples
   leaves nothing unpainted — under either wrap mode, with UVs running far
   past [0, 1] in both directions. */
void test_a_textured_triangle_larger_than_the_frame_fills_it_in_both_wrap_modes(void) {
    int w = e.w, h = e.h;
    int mode;

    for (mode = 0; mode < 2; ++mode) {
        kek_texture_set_warp_mode(&e, mode ? KEK_TEXTURE_WARP_REPEAT : KEK_TEXTURE_WARP_CLAMP);
        kek_test_frame_clear(&e);
        textured(vertex(-10 * w, -10 * h, 3.f), vertex(10 * w, -10 * h, 3.f), vertex(w / 2, 10 * h, 3.f));
        TEST_ASSERT_EQUAL_INT(w * h, kek_test_frame_painted(&e));
        kek_test_frame_assert_guards();
    }
}

/* The rows a triangle is walked in cover exactly the pixels a closed triangle
   contains: every edge function >= 0, or every one <= 0, worked out here in
   64-bit integers. Random triangles, some reaching far off the frame, each on
   a cleared frame and compared pixel for pixel over the whole of it. */
static uint32_t lcg_state;

static int lcg_range(int lo, int hi) {
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lo + (int)((lcg_state >> 8) % (uint32_t)(hi - lo + 1));
}

static int64_t edge(int ax, int ay, int bx, int by, int x, int y) {
    return (int64_t)(x - ax) * (by - ay) - (int64_t)(y - ay) * (bx - ax);
}

void test_rows_cover_exactly_the_pixels_of_the_closed_triangle(void) {
    int t, x, y;

    lcg_state = 12345u;
    for (t = 0; t < 400; ++t) {
        int reach = t % 4 == 0 ? 20000 : 400;
        int ax = lcg_range(-reach, e.w + reach), ay = lcg_range(-reach, e.h + reach);
        int bx = lcg_range(-40, e.w + 40), by = lcg_range(-40, e.h + 40);
        int cx = t % 3 == 0 ? bx + lcg_range(-3, 3) : lcg_range(-40, e.w + 40);
        int cy = t % 3 == 0 ? by + lcg_range(-60, 60) : lcg_range(-40, e.h + 40);

        kek_test_frame_clear(&e);
        flat(vertex(ax, ay, 3.f), vertex(bx, by, 3.f), vertex(cx, cy, 3.f), NEAR_INK);
        for (y = 0; y < e.h; ++y) {
            for (x = 0; x < e.w; ++x) {
                int64_t w0 = edge(bx, by, cx, cy, x, y);
                int64_t w1 = edge(cx, cy, ax, ay, x, y);
                int64_t w2 = edge(ax, ay, bx, by, x, y);
                int area = edge(ax, ay, bx, by, cx, cy) != 0;
                int inside = area && ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0));
                if (inside != (kek_test_frame_pixel(&e, x, y) == NEAR_INK)) {
                    char message[128];
                    (void)snprintf(message, sizeof(message), "triangle %d (%d,%d) (%d,%d) (%d,%d), pixel (%d,%d)",
                             t, ax, ay, bx, by, cx, cy, x, y);
                    TEST_FAIL_MESSAGE(message);
                }
            }
        }
    }
    kek_test_frame_assert_guards();
}

/* A side that is not a power of two leaves the span loop's masks out, and so
   do more than 65,536 texels; either way the texture goes through the sampler
   per pixel instead. Still every pixel, in both wrap modes, and nothing
   outside the frame. */
void test_a_texture_of_any_size_fills_the_frame_in_both_wrap_modes(void) {
    static const uint16_t sizes[2][2] = { { 3, 5 }, { 512, 256 } };
    int w = e.w, h = e.h;
    KEK_3D_ProjectedVertex v[3];
    size_t i;
    int mode;

    for (i = 0; i < 2; ++i) {
        KEK_TextureHandle handle = kek_texture_create(&e, sizes[i][0], sizes[i][1]);
        KEK_texture* texture = kek_texture_get(&e, handle);

        TEST_ASSERT_NOT_NULL(texture);
        memset(texture->data, 9, (size_t)sizes[i][0] * sizes[i][1]);
        for (mode = 0; mode < 2; ++mode) {
            kek_texture_set_warp_mode(&e, mode ? KEK_TEXTURE_WARP_REPEAT : KEK_TEXTURE_WARP_CLAMP);
            kek_test_frame_clear(&e);
            v[0] = vertex(-10 * w, -10 * h, 3.f);
            v[1] = vertex(10 * w, -10 * h, 3.f);
            v[2] = vertex(w / 2, 10 * h, 3.f);
            kek_3d_triangle_textured(&e, v, texture);
            TEST_ASSERT_EQUAL_INT(w * h, kek_test_frame_count(&e, 9));
            kek_test_frame_assert_guards();
        }
        kek_texture_destroy(&e, handle);
    }
    kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_CLAMP);
}

/* The masked path wraps under REPEAT as the sampler does: a 256x256 texture,
   the most the masks take, drawn across many repeats with a different index
   in every texel, comes out the same pixel for pixel whichever whole number
   of repeats the UVs are shifted by. */
void test_repeat_wraps_the_same_whatever_repeat_it_starts_in(void) {
    static uint8_t first[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    KEK_TextureHandle handle = kek_texture_create(&e, 256, 256);
    KEK_texture* texture = kek_texture_get(&e, handle);
    const float shifts[3] = { 0.f, 3.f, -7.f };
    KEK_3D_ProjectedVertex v[3];
    size_t i, k;

    TEST_ASSERT_NOT_NULL(texture);
    for (i = 0; i < (size_t)256 * 256; ++i) {
        texture->data[i] = (uint8_t)(1 + (i * 7 + (i >> 8) * 13) % 255);
    }
    kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_REPEAT);
    for (k = 0; k < 3; ++k) {
        kek_test_frame_clear(&e);
        for (i = 0; i < 3; ++i) {
            v[i] = vertex(i == 1 ? 310 : 5, i == 2 ? 195 : 5, 2.f);
            v[i].u_over_z = ((float)(i == 1) * 2.25f + shifts[k]) * v[i].inv_z;
            v[i].v_over_z = ((float)(i == 2) * 1.75f - shifts[k]) * v[i].inv_z;
        }
        kek_3d_triangle_textured(&e, v, texture);
        if (k == 0) {
            memcpy(first, e.fb, sizeof(first));
            TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_painted(&e));
        } else {
            TEST_ASSERT_EQUAL_UINT8_ARRAY(first, e.fb, sizeof(first));
        }
    }
    kek_test_frame_assert_guards();
    kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_CLAMP);
    kek_texture_destroy(&e, handle);
}

/* Under CLAMP, UVs past the far corner sample the far corner's texel and
   nothing else, however far past it they are. */
void test_uvs_past_the_texture_sample_its_edge_under_clamp(void) {
    KEK_TextureHandle handle = kek_texture_create(&e, 4, 4);
    KEK_texture* texture = kek_texture_get(&e, handle);
    KEK_3D_ProjectedVertex v[3];
    int i;

    TEST_ASSERT_NOT_NULL(texture);
    for (i = 0; i < 16; ++i) {
        texture->data[i] = (uint8_t)(i + 1);
    }
    for (i = 0; i < 3; ++i) {
        v[i] = vertex(i == 1 ? 300 : 10, i == 2 ? 190 : 10, 3.f);
        v[i].u_over_z = (1.f + (float)i * 50.f) * v[i].inv_z;
        v[i].v_over_z = (1.f + (float)i * 7.f) * v[i].inv_z;
    }
    kek_3d_triangle_textured(&e, v, texture);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, 16));
    TEST_ASSERT_EQUAL_INT(kek_test_frame_painted(&e), kek_test_frame_count(&e, 16));
    kek_test_frame_assert_guards();
    kek_texture_destroy(&e, handle);
}

/* ---- Whole models ---- */

static void draw_cube(float x, float y, float z, float turn) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_model* cube = kek_model_get(&e, kek_default_cube_model_handle(&e));
    KEK_FVec3 pos;
    KEK_FVec3 rotation;

    pos.x = x;
    pos.y = y;
    pos.z = z;
    rotation.x = turn;
    rotation.y = turn * 2.f;
    rotation.z = turn * 0.5f;
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, cube, (KEK_Transform3D){pos, rotation, {1.f, 1.f, 1.f}});
}

void test_a_cube_in_front_of_the_camera_draws(void) {
    draw_cube(0.f, 0.f, 3.f, 0.6f);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_painted(&e));
    kek_test_frame_assert_guards();
}

void test_model_scale_changes_coverage_and_view_is_cached(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_model* cube = kek_model_get(&e, kek_default_cube_model_handle(&e));
    KEK_Transform3D transform = {{0.f, 0.f, 5.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    int normal_pixels, scaled_pixels;

    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_3d_draw_model(&e, cube, transform);
    normal_pixels = kek_test_frame_painted(&e);
    TEST_ASSERT_GREATER_THAN_INT(0, normal_pixels);

    kek_flush_buffers(&e);
    transform.scale = (KEK_FVec3){2.f, 2.f, 2.f};
    kek_3d_draw_model(&e, cube, transform);
    scaled_pixels = kek_test_frame_painted(&e);
    TEST_ASSERT_GREATER_THAN_INT(normal_pixels, scaled_pixels);

    kek_flush_buffers(&e);
    camera.position.x = 100.f;
    kek_3d_draw_model(&e, cube, transform);
    TEST_ASSERT_EQUAL_INT(scaled_pixels, kek_test_frame_painted(&e));

    kek_flush_buffers(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_3d_draw_model(&e, cube, transform);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

/* The view-space vertices are a temporary from the arena. A model with more
   than the arena can hold is not drawn — and not read either, so its arrays
   can be as short as this one's. The arena is whole again afterwards, and a
   model that fits still draws. */
void test_a_model_too_big_to_transform_draws_nothing(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_model huge = *kek_model_get(&e, kek_default_cube_model_handle(&e));
    size_t free_bytes = kek_arena_available(&e);

    /* 65535 view-space vertices are 786,420 bytes, past the test arena. */
    huge.verts_count = 0xFFFFu;
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, &huge, (KEK_Transform3D){(KEK_FVec3){ 0.f, 0.f, 3.f }, (KEK_FVec3){ 0.f, 0.f, 0.f }, {1.f, 1.f, 1.f}});
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));

    draw_cube(0.f, 0.f, 3.f, 0.6f);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_painted(&e));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    kek_test_frame_assert_guards();
}

void test_a_cube_behind_the_camera_or_past_the_far_plane_draws_nothing(void) {
    draw_cube(0.f, 0.f, -3.f, 0.6f);
    draw_cube(0.f, 0.f, 2000.f, 0.6f);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_test_frame_assert_guards();
}

/* The camera inside the cube, and cubes straddling the near plane and the
   edges of the view: every face that reaches the rasteriser has been through
   kek_3d_clip_near and comes out with vertices far off screen. */
void test_cubes_through_the_near_plane_and_off_the_edges_stay_in_the_frame(void) {
    const float offsets[] = { -3.f, -0.6f, 0.f, 0.6f, 3.f };
    size_t i, j;

    draw_cube(0.f, 0.f, 0.f, 0.f);
    draw_cube(0.f, 0.f, 0.f, 0.9f);
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        for (j = 0; j < sizeof(offsets) / sizeof(offsets[0]); ++j) {
            draw_cube(offsets[i], offsets[j], 0.3f, 0.4f);
            draw_cube(offsets[i], offsets[j], 2.f, 1.3f);
        }
    }
    kek_test_frame_assert_guards();
}

/* A wall 35 units to the right, 82 tall, running from 50 behind the camera to
   50 in front, so its far end is on screen and the lateral cull lets it
   through. The near-plane clip puts vertices on z = 0.1, where each unit of
   offset is ~1300 px: a clipped triangle reaches (45772, -50832) and twice its
   area passes INT_MAX. The backface test has to get the sign right anyway:
   one winding draws, the other draws nothing. */
static void draw_wall(int facing_camera) {
    static const KEK_FVec3 positions[4] = {
        { 35.f, -2.f, -50.f }, { 35.f, 80.f, -50.f },
        { 35.f, 80.f,  50.f }, { 35.f, -2.f,  50.f }
    };
    static KEK_model_vertex verts[4];
    static const KEK_model_face front[2] = { { 0, 2, 1 }, { 0, 3, 2 } };
    static KEK_model_face faces[2];
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_model wall;
    KEK_FVec3 zero = { 0.f, 0.f, 0.f };
    size_t i;

    for (i = 0; i < 2; ++i) {
        faces[i] = front[i];
        if (!facing_camera) {
            faces[i].b = front[i].c;
            faces[i].c = front[i].b;
        }
    }

    memset(&wall, 0, sizeof(wall));
    wall.verts = verts;
    wall.faces = faces;
    wall.verts_count = 4;
    wall.faces_count = 2;
    wall.texture = KEK_TEXTURE_HANDLE_INVALID;
    kek_model_quantise(&wall, positions);
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, &wall, (KEK_Transform3D){zero, zero, {1.f, 1.f, 1.f}});
}

void test_a_huge_wall_across_the_near_plane_is_culled_by_its_winding_alone(void) {
    draw_wall(1);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_painted(&e));
    kek_test_frame_assert_guards();

    kek_test_frame_clear(&e);
    draw_wall(0);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_test_frame_assert_guards();
}

/* ---- Lighting ----

   No reference pictures here either. What float cannot move: a face square
   to the light is the colour itself, a face turned away with no ambient is
   the darkest row and nothing else, ambient 1 is no lighting at all, and a
   shade between two rows is exactly those two rows in the proportion the
   dither promises. */

#define LEVELS KEK_PALETTE_SHADING_LEVELS
#define WHITE 15

static uint8_t shaded(int level, uint8_t color) {
    return e.shading_palette[256 * level + color];
}

static KEK_3D_ProjectedVertex vertex_shaded(int x, int y, float depth, float shade) {
    KEK_3D_ProjectedVertex v = vertex(x, y, depth);
    v.shade = shade;
    return v;
}

/* A 2x2 panel drawn through kek_3d_draw_model in the model's default colour.
   Corners in order around the panel; the faces wind them so that
   cross(b - a, c - a) points the way the panel faces. */
static void draw_panel(const KEK_FVec3 corners[4], const KEK_camera* camera) {
    static KEK_model_vertex verts[4];
    static const KEK_model_face faces[2] = { { 0, 2, 1 }, { 0, 3, 2 } };
    KEK_camera cam = *camera;
    KEK_model panel;
    KEK_FVec3 zero = { 0.f, 0.f, 0.f };

    memset(&panel, 0, sizeof(panel));
    panel.verts = verts;
    panel.faces = (KEK_model_face*)faces;
    panel.verts_count = 4;
    panel.faces_count = 2;
    panel.texture = KEK_TEXTURE_HANDLE_INVALID;
    kek_model_quantise(&panel, corners);
    kek_3d_begin_view(&e, &cam);
    kek_3d_draw_model(&e, &panel, (KEK_Transform3D){zero, zero, {1.f, 1.f, 1.f}});
}

/* Square to the default camera at depth z, facing it: its normal is -z. */
static void draw_panel_facing_camera(float z) {
    KEK_FVec3 corners[4];
    corners[0] = (KEK_FVec3){ -1.f, -1.f, z };
    corners[1] = (KEK_FVec3){  1.f, -1.f, z };
    corners[2] = (KEK_FVec3){  1.f,  1.f, z };
    corners[3] = (KEK_FVec3){ -1.f,  1.f, z };
    draw_panel(corners, &KEK_DEFAULT_CAMERA);
}

/* Every painted pixel is this colour, and there is at least one. */
static void assert_painted_all(uint8_t color) {
    int painted = kek_test_frame_painted(&e);
    TEST_ASSERT_GREATER_THAN_INT(0, painted);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, color));
    kek_test_frame_assert_guards();
}

void test_a_face_square_to_the_light_is_its_own_colour(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 1.f }, 0.f);
    draw_panel_facing_camera(3.f);
    assert_painted_all(WHITE);
}

void test_a_face_turned_from_the_light_with_no_ambient_is_the_darkest_row(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, -1.f }, 0.f);
    draw_panel_facing_camera(3.f);
    assert_painted_all(shaded(LEVELS - 1, WHITE));
}

void test_full_ambient_switches_lighting_off(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, -1.f }, 1.f);
    draw_panel_facing_camera(3.f);
    assert_painted_all(WHITE);
}

/* Not scaled by the length of the direction it was given. */
void test_the_light_direction_is_normalised(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 40.f }, 0.f);
    TEST_ASSERT_EQUAL_FLOAT(1.f, e.light.direction.z);
    draw_panel_facing_camera(3.f);
    assert_painted_all(WHITE);
}

/* The light stays in the world. A panel at x = 3 facing -x, lit square on by
   a light travelling +x, seen from a camera turned to look at it from several
   angles: still fully lit every time. A light that turned with the camera
   would see the panel's normal as -z and leave it dark. */
void test_turning_the_camera_does_not_move_the_light(void) {
    const float turns[] = { -0.4f, 0.f, 0.4f };
    KEK_FVec3 corners[4];
    size_t i;

    corners[0] = (KEK_FVec3){ 3.f, -1.f, -1.f };
    corners[1] = (KEK_FVec3){ 3.f,  1.f, -1.f };
    corners[2] = (KEK_FVec3){ 3.f,  1.f,  1.f };
    corners[3] = (KEK_FVec3){ 3.f, -1.f,  1.f };
    kek_3d_set_light(&e, (KEK_FVec3){ 1.f, 0.f, 0.f }, 0.f);
    for (i = 0; i < sizeof(turns) / sizeof(turns[0]); ++i) {
        KEK_camera camera = KEK_DEFAULT_CAMERA;
        camera.rotation.y = -1.5707963f + turns[i];
        kek_test_frame_clear(&e);
        draw_panel(corners, &camera);
        assert_painted_all(WHITE);
    }
}

/* Half a level over the whole frame: the next row on exactly half the
   pixels, since 320x200 is whole 4x4 tiles and a fraction of 8/16 beats 8 of
   the 16 thresholds. */
void test_half_a_level_dithers_half_the_pixels_to_the_next_row(void) {
    int w = e.w, h = e.h;

    flat(vertex_shaded(-10 * w, -10 * h, 3.f, 0.5f),
         vertex_shaded(10 * w, -10 * h, 3.f, 0.5f),
         vertex_shaded(w / 2, 10 * h, 3.f, 0.5f), WHITE);
    TEST_ASSERT_NOT_EQUAL(shaded(0, WHITE), shaded(1, WHITE));
    TEST_ASSERT_EQUAL_INT(w * h / 2, kek_test_frame_count(&e, shaded(0, WHITE)));
    TEST_ASSERT_EQUAL_INT(w * h / 2, kek_test_frame_count(&e, shaded(1, WHITE)));
    kek_test_frame_assert_guards();
}

/* A shade past the table is the last row, not a read past it. */
void test_a_shade_past_the_last_level_is_the_last_row(void) {
    int w = e.w, h = e.h;

    flat(vertex_shaded(-10 * w, -10 * h, 3.f, 1000.f),
         vertex_shaded(10 * w, -10 * h, 3.f, 1000.f),
         vertex_shaded(w / 2, 10 * h, 3.f, 1000.f), WHITE);
    TEST_ASSERT_EQUAL_INT(w * h, kek_test_frame_count(&e, shaded(LEVELS - 1, WHITE)));
    kek_test_frame_assert_guards();
}

/* The same textured triangle unshaded and at the darkest level: pixel for
   pixel, the second is the first looked up in the last row. */
void test_a_shaded_texture_is_the_unshaded_one_through_the_shading_palette(void) {
    static uint8_t unshaded[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    const KEK_texture* texture = kek_texture_get(&e, kek_default_texture_handle(&e));
    KEK_3D_ProjectedVertex v[3];
    int x, y, k;

    for (k = 0; k < 2; ++k) {
        float shade = k ? (float)(LEVELS - 1) : 0.f;
        kek_test_frame_clear(&e);
        v[0] = vertex_shaded(10, 10, 3.f, shade);
        v[1] = vertex_shaded(300, 20, 3.f, shade);
        v[2] = vertex_shaded(40, 190, 3.f, shade);
        kek_3d_triangle_textured(&e, v, texture);
        for (y = 0; y < e.h; ++y) {
            for (x = 0; x < e.w; ++x) {
                uint8_t pixel = kek_test_frame_pixel(&e, x, y);
                if (!k) {
                    unshaded[y * e.w + x] = pixel;
                } else if (unshaded[y * e.w + x]) {
                    TEST_ASSERT_EQUAL_UINT8(shaded(LEVELS - 1, unshaded[y * e.w + x]), pixel);
                }
            }
        }
    }
    kek_test_frame_assert_guards();
}

void test_fog_reaches_its_color_past_the_end_and_spares_what_is_before_the_start(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 1.f }, 1.f);
    kek_3d_set_fog_color(&e, 77);

    kek_3d_set_fog(&e, 1.f, 2.f);
    draw_panel_facing_camera(5.f);
    assert_painted_all(77);

    kek_test_frame_clear(&e);
    kek_3d_set_fog(&e, 10.f, 20.f);
    draw_panel_facing_camera(3.f);
    assert_painted_all(WHITE);
}

void test_fog_with_its_end_not_past_its_start_is_off(void) {
    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 1.f }, 1.f);
    kek_3d_set_fog_color(&e, 77);
    kek_3d_set_fog(&e, 2.f, 2.f);
    draw_panel_facing_camera(5.f);
    assert_painted_all(WHITE);
}

void test_fully_fogged_model_matches_the_background_but_keeps_depth(void) {
    int painted = 0;
    int i;
    TEST_ASSERT_EQUAL_UINT8(0, e.light.fog_color);
    kek_3d_set_fog_color(&e, 77);
    kek_3d_set_fog(&e, 1.f, 2.f);
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 1.f}, 1.f);
    memset(e.fb, 77, (size_t)e.w * e.h);
    draw_panel_facing_camera(3.f);
    for (i = 0; i < e.w * e.h; ++i) {
        TEST_ASSERT_EQUAL_UINT8(77, e.fb[i]);
        painted += e.db[i] != 0;
    }
    TEST_ASSERT_GREATER_THAN_INT(0, painted);
    kek_test_frame_assert_guards();
}

void test_fogged_triangle_still_occludes_far_geometry(void) {
    KEK_3D_ProjectedVertex v[3] = {
        vertex(40, 30, 2.f), vertex(140, 30, 2.f), vertex(40, 130, 2.f)
    };
    int i;
    kek_3d_set_fog_color(&e, 77);
    for (i = 0; i < 3; ++i) v[i].fog = 1.f;
    kek_3d_triangle(&e, v, WHITE);
    far_square(FAR_INK);
    TEST_ASSERT_EQUAL_UINT8(77, kek_test_frame_pixel(&e, 50, 50));
    TEST_ASSERT_EQUAL_UINT8(FAR_INK, kek_test_frame_pixel(&e, 120, 100));
    kek_test_frame_assert_guards();
}

/* A constant half coverage uses eight pixels of every 4x4 tile, regardless
   of how much light the face got. The other pixels retain that face's shade. */
void test_fog_half_coverage_is_independent_of_light(void) {
    int case_number;
    int w = e.w, h = e.h;
    kek_3d_set_fog_color(&e, 77);
    for (case_number = 0; case_number < 2; ++case_number) {
        int shade = case_number ? LEVELS - 1 : 0;
        KEK_3D_ProjectedVertex v[3] = {
            vertex_shaded(-10 * w, -10 * h, 3.f, (float)shade),
            vertex_shaded(10 * w, -10 * h, 3.f, (float)shade),
            vertex_shaded(w / 2, 10 * h, 3.f, (float)shade)
        };
        int i;
        kek_test_frame_clear(&e);
        for (i = 0; i < 3; ++i) v[i].fog = 0.5f;
        kek_3d_triangle(&e, v, WHITE);
        TEST_ASSERT_EQUAL_INT(w * h / 2, kek_test_frame_count(&e, 77));
        TEST_ASSERT_EQUAL_INT(w * h / 2, kek_test_frame_count(&e, shaded(shade, WHITE)));
    }
    kek_test_frame_assert_guards();
}

/* Exercise the small affine triangle, wide perspective triangle and the
   non-power-of-two sampled path with the same solid fog endpoint. */
void test_textured_paths_reach_the_exact_fog_color(void) {
    uint8_t texels2[4] = {WHITE, WHITE, WHITE, WHITE};
    uint8_t texels3[9] = {WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE};
    KEK_texture textures[2] = {{texels2, 2, 2}, {texels3, 3, 3}};
    const int sizes[3] = {12, 120, 120};
    int case_number;

    kek_3d_set_fog_color(&e, 77);
    for (case_number = 0; case_number < 3; ++case_number) {
        int size = sizes[case_number];
        KEK_3D_ProjectedVertex v[3] = {
            vertex(20, 20, 3.f), vertex(20 + size, 20, 3.f), vertex(20, 20 + size, 3.f)
        };
        int i, painted = 0;
        kek_test_frame_clear(&e);
        for (i = 0; i < 3; ++i) v[i].fog = 1.f;
        kek_3d_triangle_textured(&e, v, &textures[case_number == 2]);
        for (i = 0; i < e.w * e.h; ++i) {
            if (e.db[i]) {
                ++painted;
                TEST_ASSERT_EQUAL_UINT8(77, e.fb[i]);
            }
        }
        TEST_ASSERT_GREATER_THAN_INT(0, painted);
    }
    kek_test_frame_assert_guards();
}

void test_textured_fog_and_light_match_a_flat_triangle(void) {
    static uint8_t flat_frame[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    uint8_t texels2[4] = {WHITE, WHITE, WHITE, WHITE};
    uint8_t texels3[9] = {WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE};
    KEK_texture textures[2] = {{texels2, 2, 2}, {texels3, 3, 3}};
    const int sizes[3] = {12, 120, 120};
    int case_number;

    kek_3d_set_fog_color(&e, 77);
    for (case_number = 0; case_number < 3; ++case_number) {
        int size = sizes[case_number];
        KEK_3D_ProjectedVertex v[3] = {
            vertex(20, 20, 3.f), vertex(20 + size, 20, 3.f), vertex(20, 20 + size, 3.f)
        };
        int i;
        v[0].fog = 0.f; v[1].fog = 0.5f; v[2].fog = 1.f;
        v[0].shade = 0.f; v[1].shade = 1.5f; v[2].shade = 3.f;
        kek_test_frame_clear(&e);
        kek_3d_triangle(&e, v, WHITE);
        memcpy(flat_frame, e.fb, sizeof(flat_frame));
        kek_test_frame_clear(&e);
        kek_3d_triangle_textured(&e, v, &textures[case_number == 2]);
        for (i = 0; i < e.w * e.h; ++i) {
            TEST_ASSERT_EQUAL_UINT8(flat_frame[i], e.fb[i]);
        }
    }
    kek_test_frame_assert_guards();
}

/* A large triangle with a distant corner must use view depth at the pixel.
   Screen-linear coverage would fog (100, 60), although its depth is < 5. */
void test_large_triangle_fog_follows_pixel_depth(void) {
    uint8_t texels2[4] = {WHITE, WHITE, WHITE, WHITE};
    uint8_t texels3[9] = {WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE};
    KEK_texture textures[2] = {{texels2, 2, 2}, {texels3, 3, 3}};
    int pass;
    kek_3d_set_fog_color(&e, 77);
    for (pass = 0; pass < 4; ++pass) {
        int small = pass == 3;
        KEK_3D_ProjectedVertex v[3] = {
            vertex(20, 20, 2.f), vertex(small ? 44 : 300, 20, 20.f),
            vertex(20, small ? 44 : 180, 2.f)
        };
        int i;
        kek_test_frame_clear(&e);
        for (i = 0; i < 3; ++i) v[i].fog = (v[i].depth - 5.f) / 5.f;
        if (pass) kek_3d_triangle_textured(&e, v, &textures[pass == 2]);
        else kek_3d_triangle(&e, v, WHITE);
        TEST_ASSERT_EQUAL_UINT8(WHITE, kek_test_frame_pixel(&e, small ? 25 : 100, small ? 30 : 60));
        TEST_ASSERT_EQUAL_UINT8(77, kek_test_frame_pixel(&e, small ? 42 : 290, 22));
    }
    kek_test_frame_assert_guards();
}

/* ---- KEK_FOG_DISSOLVE ---- */

#define BEHIND_INK 99

static uint8_t colour_frame[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
static uint16_t colour_depth[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];

/* The triangle drawn as a flat one, a small affine one, a wide perspective
   one, or one sampled per pixel from a texture whose sides are not powers
   of two: every loop that has a dissolve variant. */
static void draw_by_path(KEK_3D_ProjectedVertex v[3], int path) {
    static uint8_t texels2[4] = {WHITE, WHITE, WHITE, WHITE};
    static uint8_t texels3[9] = {WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE};
    KEK_texture pow2 = {texels2, 2, 2}, odd = {texels3, 3, 3};
    KEK_3D_ProjectedVertex copy[3];

    memcpy(copy, v, sizeof(copy));
    if (path == 0) {
        kek_3d_triangle(&e, copy, WHITE);
    } else {
        kek_3d_triangle_textured(&e, copy, path == 3 ? &odd : &pow2);
    }
}

/* Draws the triangle under colour fog, then under dissolve over a frame of
   BEHIND_INK: every pixel colour fog gave the fog colour is left exactly as
   it was, colour and depth, and every other is drawn as colour fog drew it.
   Returns how many were left. */
static int assert_dissolve_skips_what_colour_fogs(KEK_3D_ProjectedVertex v[3], int path) {
    int i, left = 0, drawn = 0;

    kek_3d_set_fog_color(&e, 77);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);
    kek_test_frame_clear(&e);
    draw_by_path(v, path);
    memcpy(colour_frame, e.fb, (size_t)e.w * e.h);
    memcpy(colour_depth, e.db, sizeof(uint16_t) * (size_t)e.w * e.h);

    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    kek_test_frame_clear(&e);
    memset(e.fb, BEHIND_INK, (size_t)e.w * e.h);
    draw_by_path(v, path);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);

    for (i = 0; i < e.w * e.h; ++i) {
        if (colour_depth[i] != 0 && colour_frame[i] == 77) {
            TEST_ASSERT_EQUAL_UINT8(BEHIND_INK, e.fb[i]);
            TEST_ASSERT_EQUAL_UINT16(0, e.db[i]);
            ++left;
        } else if (colour_depth[i] != 0) {
            TEST_ASSERT_EQUAL_UINT8(colour_frame[i], e.fb[i]);
            TEST_ASSERT_EQUAL_UINT16(colour_depth[i], e.db[i]);
            ++drawn;
        } else {
            TEST_ASSERT_EQUAL_UINT8(BEHIND_INK, e.fb[i]);
            TEST_ASSERT_EQUAL_UINT16(0, e.db[i]);
        }
    }
    TEST_ASSERT_GREATER_THAN_INT(0, drawn);
    kek_test_frame_assert_guards();
    return left;
}

void test_fog_is_colour_until_set_otherwise(void) {
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_DISSOLVE, e.light.fog_mode);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);
}

/* Half coverage over the whole frame: exactly half of every 4x4 tile is
   left empty, on every path, and the same half colour fog paints. */
void test_dissolve_leaves_exactly_the_dithered_share_empty(void) {
    int w = e.w, h = e.h, path;

    for (path = 0; path < 4; ++path) {
        /* The affine path takes only a small triangle: there, a third of
           its pixels by area is close enough, so the exact share is
           checked on the frame-filling ones. */
        int small = path == 1;
        KEK_3D_ProjectedVertex v[3] = {
            small ? vertex(20, 20, 3.f) : vertex(-10 * w, -10 * h, 3.f),
            small ? vertex(60, 20, 3.f) : vertex(10 * w, -10 * h, 3.f),
            small ? vertex(20, 60, 3.f) : vertex(w / 2, 10 * h, 3.f)
        };
        int i, left;
        for (i = 0; i < 3; ++i) v[i].fog = 0.5f;
        left = assert_dissolve_skips_what_colour_fogs(v, path);
        if (small) {
            TEST_ASSERT_GREATER_THAN_INT(0, left);
        } else {
            TEST_ASSERT_EQUAL_INT(w * h / 2, left);
        }
    }
}

/* Coverage from none to all across the triangle, with a shade that varies:
   the stepped fog and the stepped shade both, on every path. */
void test_dissolve_follows_varying_fog_on_every_path(void) {
    const int sizes[4] = {120, 12, 120, 120};
    int path;

    for (path = 0; path < 4; ++path) {
        int size = sizes[path];
        KEK_3D_ProjectedVertex v[3] = {
            vertex(20, 20, 3.f), vertex(20 + size, 20, 3.f), vertex(20, 20 + size, 3.f)
        };
        v[0].fog = 0.f; v[1].fog = 0.5f; v[2].fog = 1.f;
        v[0].shade = 0.f; v[1].shade = 1.5f; v[2].shade = 3.f;
        TEST_ASSERT_GREATER_THAN_INT(0, assert_dissolve_skips_what_colour_fogs(v, path));
    }
}

/* Past the fog's end nothing is written, and what is behind shows. */
void test_dissolve_past_the_fog_end_writes_nothing(void) {
    int path, i;

    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 1.f }, 1.f);
    kek_3d_set_fog_color(&e, 77);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    kek_3d_set_fog(&e, 1.f, 2.f);
    draw_panel_facing_camera(5.f);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    for (i = 0; i < e.w * e.h; ++i) {
        TEST_ASSERT_EQUAL_UINT16(0, e.db[i]);
    }

    for (path = 0; path < 4; ++path) {
        KEK_3D_ProjectedVertex v[3] = {
            vertex(40, 30, 2.f), vertex(path == 1 ? 60 : 140, 30, 2.f), vertex(40, path == 1 ? 50 : 130, 2.f)
        };
        kek_test_frame_clear(&e);
        for (i = 0; i < 3; ++i) v[i].fog = 1.f + (float)i;
        draw_by_path(v, path);
        TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
        far_square(FAR_INK);
        TEST_ASSERT_EQUAL_UINT8(FAR_INK, kek_test_frame_pixel(&e, 45, 35));
    }

    /* Before the start it is whole. */
    kek_test_frame_clear(&e);
    kek_3d_set_fog(&e, 10.f, 20.f);
    draw_panel_facing_camera(3.f);
    assert_painted_all(WHITE);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);
}

void test_a_dissolved_vertex_blit_writes_nothing(void) {
    KEK_3D_ProjectedVertex v = vertex(10, 10, 3.f);
    v.fog = 1.f;
    kek_3d_set_fog_color(&e, 77);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    kek_3d_blit_vertex(&e, v, WHITE);
    TEST_ASSERT_EQUAL_UINT8(0, kek_test_frame_pixel(&e, 10, 10));
    TEST_ASSERT_EQUAL_UINT16(0, e.db[10 * e.w + 10]);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);
    kek_3d_blit_vertex(&e, v, WHITE);
    TEST_ASSERT_EQUAL_UINT8(77, kek_test_frame_pixel(&e, 10, 10));
}

/* Depth written inside the rectangle x0 <= x < x1, y0 <= y < y1, and
   outside it. */
static void count_depth(int x0, int y0, int x1, int y1, size_t* inside, size_t* outside) {
    int x, y;

    *inside = *outside = 0;
    for (y = 0; y < e.h; ++y) {
        for (x = 0; x < e.w; ++x) {
            if (e.db[(size_t)y * e.w + x] != 0) {
                if (x >= x0 && x < x1 && y >= y0 && y < y1) {
                    ++*inside;
                } else {
                    ++*outside;
                }
            }
        }
    }
}

/* kek_level_draw cuts each room to where its portals show it with the
   scissor; nothing may land outside it, flat, perspective or affine, and a
   triangle that covers it covers all of it. */
void test_the_scissor_bounds_every_path_and_resets_with_the_view(void) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    const int x0 = 50, y0 = 40, x1 = 150, y1 = 120;
    const int w = e.w, h = e.h;
    /* Zero before the first pass, which draws whole and only sets them. */
    size_t inside = 0, outside = 0;
    int pass;

    /* Each pass drawn whole first, for what lands inside the rectangle, then
       under the scissor, which must keep exactly that. */
    for (pass = 0; pass < 6; ++pass) {
        size_t expected = inside;

        kek_test_frame_clear(&e);
        if (pass % 2) {
            kek_3d_set_scissor(&e, x0, y0, x1, y1);
        } else {
            kek_3d_reset_scissor(&e);
        }
        if (pass / 2 == 0) {
            flat(vertex(-10, -10, 3.f), vertex(w + 10, -10, 3.f), vertex(-10, h + 10, 3.f), NEAR_INK);
            flat(vertex(w + 10, -10, 3.f), vertex(w + 10, h + 10, 3.f), vertex(-10, h + 10, 3.f), NEAR_INK);
        } else if (pass / 2 == 1) {
            textured(vertex(-10, -10, 3.f), vertex(w + 10, -10, 4.f), vertex(-10, h + 10, 3.f));
            textured(vertex(w + 10, -10, 4.f), vertex(w + 10, h + 10, 4.f), vertex(-10, h + 10, 3.f));
        } else {
            /* Small and flat in depth: the affine path, across a corner. */
            textured(vertex(x0 - 20, y0 - 20, 3.f), vertex(x0 + 20, y0 - 20, 3.f), vertex(x0 - 20, y0 + 20, 3.f));
            textured(vertex(x0 + 20, y0 - 20, 3.f), vertex(x0 + 20, y0 + 20, 3.f), vertex(x0 - 20, y0 + 20, 3.f));
        }
        count_depth(x0, y0, x1, y1, &inside, &outside);
        if (pass % 2) {
            TEST_ASSERT_EQUAL_size_t(0, outside);
            TEST_ASSERT_EQUAL_size_t(expected, inside);
        } else {
            TEST_ASSERT_GREATER_THAN_size_t(0, outside);
            TEST_ASSERT_GREATER_THAN_size_t(0, inside);
        }
    }

    /* Past the frame is cut to it; a new view is the whole frame again. */
    kek_3d_set_scissor(&e, -100, -100, w + 100, h + 100);
    TEST_ASSERT_EQUAL_INT32(0, e.scissor_x0);
    TEST_ASSERT_EQUAL_INT32(w, e.scissor_x1);
    kek_3d_set_scissor(&e, x0, y0, x1, y1);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_test_frame_clear(&e);
    flat(vertex(-10, -10, 3.f), vertex(w + 10, -10, 3.f), vertex(-10, h + 10, 3.f), NEAR_INK);
    flat(vertex(w + 10, -10, 3.f), vertex(w + 10, h + 10, 3.f), vertex(-10, h + 10, 3.f), NEAR_INK);
    count_depth(0, 0, w, h, &inside, &outside);
    TEST_ASSERT_EQUAL_size_t((size_t)w * (size_t)h, inside);
}

void test_clear_depth_preserves_color_and_allows_further_viewmodel_to_draw(void) {
    KEK_engine empty = {0};
    int near_count_before;
    size_t i;

    kek_clear_depth(NULL);
    kek_clear_depth(&empty);

    near_square(NEAR_INK);
    near_count_before = kek_test_frame_count(&e, NEAR_INK);
    TEST_ASSERT_GREATER_THAN_INT(0, near_count_before);
    TEST_ASSERT_GREATER_THAN_UINT16(0, e.db[60 * e.w + 60]);

    /* Before clearing depth, a further triangle is occluded by the nearer square. */
    far_square(FAR_INK);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, FAR_INK));

    kek_clear_depth(&e);

    /* Colour pixels remain intact while every depth entry is cleared to 0. */
    TEST_ASSERT_EQUAL_INT(near_count_before, kek_test_frame_count(&e, NEAR_INK));
    for (i = 0; i < (size_t)e.w * e.h; ++i) {
        TEST_ASSERT_EQUAL_UINT16(0, e.db[i]);
    }

    /* A further triangle (viewmodel) now draws over the cleared depth region,
       leaving surrounding colour pixels untouched. */
    flat(vertex(50, 40, 10.f), vertex(90, 40, 10.f), vertex(50, 80, 10.f), FAR_INK);
    TEST_ASSERT_EQUAL_UINT8(FAR_INK, kek_test_frame_pixel(&e, 55, 45));
    TEST_ASSERT_GREATER_THAN_UINT16(0, e.db[45 * e.w + 55]);
    TEST_ASSERT_EQUAL_UINT8(NEAR_INK, kek_test_frame_pixel(&e, 120, 110));
    kek_test_frame_assert_guards();
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_the_nearer_surface_wins_drawn_last);
    RUN_TEST(test_the_nearer_surface_wins_drawn_first);
    RUN_TEST(test_the_far_surface_shows_where_nothing_nearer_is);
    RUN_TEST(test_a_surface_past_the_depth_range_still_draws);
    RUN_TEST(test_a_surface_nearer_than_the_depth_range_stays_nearest);
    RUN_TEST(test_a_vertex_blit_respects_depth_and_the_frame);
    RUN_TEST(test_triangles_wholly_off_each_edge_draw_nothing);
    RUN_TEST(test_triangles_hanging_off_every_edge_stay_in_the_frame);
    RUN_TEST(test_degenerate_triangles_stay_in_the_frame);
    RUN_TEST(test_a_triangle_larger_than_the_frame_fills_it);
    RUN_TEST(test_a_textured_triangle_larger_than_the_frame_fills_it_in_both_wrap_modes);
    RUN_TEST(test_rows_cover_exactly_the_pixels_of_the_closed_triangle);
    RUN_TEST(test_a_texture_of_any_size_fills_the_frame_in_both_wrap_modes);
    RUN_TEST(test_repeat_wraps_the_same_whatever_repeat_it_starts_in);
    RUN_TEST(test_uvs_past_the_texture_sample_its_edge_under_clamp);
    RUN_TEST(test_a_cube_in_front_of_the_camera_draws);
    RUN_TEST(test_model_scale_changes_coverage_and_view_is_cached);
    RUN_TEST(test_view_near_plane_sets_depth_precision_for_flat_and_textured_triangles);
    RUN_TEST(test_a_cube_behind_the_camera_or_past_the_far_plane_draws_nothing);
    RUN_TEST(test_cubes_through_the_near_plane_and_off_the_edges_stay_in_the_frame);
    RUN_TEST(test_a_huge_wall_across_the_near_plane_is_culled_by_its_winding_alone);
    RUN_TEST(test_a_face_square_to_the_light_is_its_own_colour);
    RUN_TEST(test_a_face_turned_from_the_light_with_no_ambient_is_the_darkest_row);
    RUN_TEST(test_full_ambient_switches_lighting_off);
    RUN_TEST(test_the_light_direction_is_normalised);
    RUN_TEST(test_turning_the_camera_does_not_move_the_light);
    RUN_TEST(test_half_a_level_dithers_half_the_pixels_to_the_next_row);
    RUN_TEST(test_a_shade_past_the_last_level_is_the_last_row);
    RUN_TEST(test_a_shaded_texture_is_the_unshaded_one_through_the_shading_palette);
    RUN_TEST(test_fog_reaches_its_color_past_the_end_and_spares_what_is_before_the_start);
    RUN_TEST(test_fog_with_its_end_not_past_its_start_is_off);
    RUN_TEST(test_fully_fogged_model_matches_the_background_but_keeps_depth);
    RUN_TEST(test_fogged_triangle_still_occludes_far_geometry);
    RUN_TEST(test_fog_half_coverage_is_independent_of_light);
    RUN_TEST(test_textured_paths_reach_the_exact_fog_color);
    RUN_TEST(test_textured_fog_and_light_match_a_flat_triangle);
    RUN_TEST(test_large_triangle_fog_follows_pixel_depth);
    RUN_TEST(test_a_model_too_big_to_transform_draws_nothing);
    RUN_TEST(test_fog_is_colour_until_set_otherwise);
    RUN_TEST(test_dissolve_leaves_exactly_the_dithered_share_empty);
    RUN_TEST(test_dissolve_follows_varying_fog_on_every_path);
    RUN_TEST(test_dissolve_past_the_fog_end_writes_nothing);
    RUN_TEST(test_a_dissolved_vertex_blit_writes_nothing);
    RUN_TEST(test_the_scissor_bounds_every_path_and_resets_with_the_view);
    RUN_TEST(test_clear_depth_preserves_color_and_allows_further_viewmodel_to_draw);
    return UNITY_END();
}
