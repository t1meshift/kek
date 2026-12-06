/* Two-byte vertices and models built from brushes. What is checked is what
   level geometry depends on: corners land exactly where the boxes put them,
   steps between are fine enough not to open seams, the counts and the
   per-face arrays come out as the brushes ask, and the result draws, from
   outside and only from outside, without straying from the frame. */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_arena.h"
#include "kek_brush.h"
#include "kek_model.h"
#include "kek_texture.h"
#include "test_support.h"

static KEK_engine e;

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
}

void tearDown(void) {
}

static KEK_Brush brush(float x0, float y0, float z0, float x1, float y1, float z1, uint8_t color, uint8_t sides) {
    KEK_Brush b;
    b.box.min = (KEK_FVec3){x0, y0, z0};
    b.box.max = (KEK_FVec3){x1, y1, z1};
    b.color = color;
    b.sides = sides;
    return b;
}

/* ---- wide vertices ---- */

static void test_wide_model_has_wide_vertices_only(void) {
    KEK_model* m = kek_model_get(&e, kek_model_create(&e, 4, 2, 0, KEK_MODEL_WIDE_VERTS));
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_NULL(m->verts);
    TEST_ASSERT_NOT_NULL(m->verts_wide);

    m = kek_model_get(&e, kek_model_create(&e, 4, 2, 0, 0));
    TEST_ASSERT_NOT_NULL(m->verts);
    TEST_ASSERT_NULL(m->verts_wide);
}

static void test_wide_quantise_is_fine_and_exact_at_the_ends(void) {
    /* A level-sized box: 200 units, where a byte would step by 0.78. */
    static const KEK_FVec3 positions[4] = {
        {-100.f, 0.f, 0.f}, {100.f, 3.f, 0.f}, {0.123f, 1.f, 0.f}, {33.337f, 2.5f, 0.f}
    };
    KEK_model* m = kek_model_get(&e, kek_model_create(&e, 4, 1, 0, KEK_MODEL_WIDE_VERTS));
    TEST_ASSERT_NOT_NULL(m);
    kek_model_quantise(m, positions);

    for (uint16_t i = 0; i < 4; ++i) {
        KEK_FVec3 p = kek_model_position(m, i);
        /* Half a step of 200/65535, and float's own rounding at 100. */
        TEST_ASSERT_FLOAT_WITHIN(0.002f, positions[i].x, p.x);
        TEST_ASSERT_FLOAT_WITHIN(0.0001f, positions[i].y, p.y);
    }
    TEST_ASSERT_EQUAL_UINT16(0, m->verts_wide[0].x);
    TEST_ASSERT_EQUAL_UINT16(65535, m->verts_wide[1].x);
    TEST_ASSERT_EQUAL_FLOAT(-100.f, kek_model_position(m, 0).x);
}

static void test_clone_keeps_wide_vertices(void) {
    static const KEK_FVec3 positions[3] = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    KEK_model* src = kek_model_get(&e, kek_model_create(&e, 3, 1, 0, KEK_MODEL_WIDE_VERTS));
    KEK_model* copy;
    kek_model_quantise(src, positions);
    copy = kek_model_get(&e, kek_model_clone(&e, src));
    TEST_ASSERT_NOT_NULL(copy);
    TEST_ASSERT_NULL(copy->verts);
    TEST_ASSERT_NOT_NULL(copy->verts_wide);
    TEST_ASSERT_TRUE(copy->verts_wide != src->verts_wide);
    TEST_ASSERT_EQUAL_MEMORY(src->verts_wide, copy->verts_wide, 3 * sizeof(KEK_model_vertex_wide));
}

/* ---- building ---- */

static void test_counts_follow_sides(void) {
    KEK_Brush b[2];
    KEK_model* m;
    b[0] = brush(0, 0, 0, 1, 1, 1, 4, 0);                                /* all six */
    b[1] = brush(2, 0, 0, 3, 1, 1, 9, KEK_BRUSH_POS_Y | KEK_BRUSH_NEG_X); /* two */
    m = kek_model_get(&e, kek_brush_model(&e, b, 2, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT16(16, m->verts_count);
    TEST_ASSERT_EQUAL_UINT16(16, m->faces_count);
    TEST_ASSERT_NOT_NULL(m->verts_wide);
    TEST_ASSERT_NULL(m->uvs);
    TEST_ASSERT_EQUAL_UINT8(4, m->face_colors[0]);
    TEST_ASSERT_EQUAL_UINT8(4, m->face_colors[11]);
    TEST_ASSERT_EQUAL_UINT8(9, m->face_colors[12]);
    TEST_ASSERT_EQUAL_UINT8(9, m->face_colors[15]);
    TEST_ASSERT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, m->texture);
}

static void test_corners_are_exact(void) {
    KEK_Brush b[2];
    KEK_model* m;
    b[0] = brush(-32.f, -1.f, -32.f, 32.f, 0.f, 32.f, 7, 0);
    b[1] = brush(-0.25f, 0.f, 5.5f, 0.25f, 2.75f, 6.f, 7, 0);
    m = kek_model_get(&e, kek_brush_model(&e, b, 2, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(m);
    /* Every corner of the inner box is within a thousandth of where it was
       asked to be; with bytes it would be off by up to a tenth. */
    for (uint16_t i = 8; i < 16; ++i) {
        KEK_FVec3 p = kek_model_position(m, i);
        float x = fabsf(p.x - 0.25f) < fabsf(p.x + 0.25f) ? 0.25f : -0.25f;
        float y = fabsf(p.y - 2.75f) < fabsf(p.y) ? 2.75f : 0.f;
        float z = fabsf(p.z - 6.f) < fabsf(p.z - 5.5f) ? 6.f : 5.5f;
        TEST_ASSERT_FLOAT_WITHIN(0.001f, x, p.x);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, y, p.y);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, z, p.z);
    }
}

static void test_textured_uvs_are_world_space(void) {
    KEK_Brush b = brush(0, 0, 0, 4, 2, 1, 3, KEK_BRUSH_POS_Y);
    KEK_TextureHandle tex = kek_default_texture_handle(&e);
    KEK_model* m = kek_model_get(&e, kek_brush_model(&e, &b, 1, tex, 2.f));
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL(tex, m->texture);
    TEST_ASSERT_EQUAL_UINT16(2, m->faces_count);
    TEST_ASSERT_EQUAL_UINT16(6, m->uvs_count);
    /* The top is mapped by x and z, halved by the repeat: u in [0, 2]. */
    for (uint16_t i = 0; i < 6; ++i) {
        TEST_ASSERT_TRUE(m->uvs[i].x == 0.f || m->uvs[i].x == 2.f);
        TEST_ASSERT_TRUE(m->uvs[i].y == 0.f || m->uvs[i].y == 0.5f);
    }
}

static void test_rejections(void) {
    KEK_Brush good = brush(0, 0, 0, 1, 1, 1, 1, 0);
    KEK_Brush flat = brush(0, 0, 0, 1, 0, 1, 1, 0);
    KEK_Brush nan = brush(0, NAN, 0, 1, 1, 1, 1, 0);
    KEK_Brush two[2];
    KEK_model* m;

    TEST_ASSERT_EQUAL(KEK_MODEL_HANDLE_INVALID, kek_brush_model(&e, &good, 0, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_EQUAL(KEK_MODEL_HANDLE_INVALID, kek_brush_model(&e, NULL, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_EQUAL(KEK_MODEL_HANDLE_INVALID, kek_brush_model(&e, &flat, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_EQUAL(KEK_MODEL_HANDLE_INVALID,
                      kek_brush_model(&e, &good, 1, kek_default_texture_handle(&e), 0.f));
    TEST_ASSERT_EQUAL(KEK_MODEL_HANDLE_INVALID,
                      kek_brush_model(&e, &good, (uint16_t)(KEK_BRUSH_MODEL_MAX + 1u), KEK_TEXTURE_HANDLE_INVALID, 1.f));

    /* A bad brush among good ones is left out, not the whole model. */
    two[0] = nan;
    two[1] = good;
    m = kek_model_get(&e, kek_brush_model(&e, two, 2, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT16(8, m->verts_count);
    TEST_ASSERT_EQUAL_UINT16(12, m->faces_count);
}

static void test_building_leaves_only_the_model_in_the_arena(void) {
    KEK_Brush b = brush(0, 0, 0, 1, 1, 1, 1, 0);
    size_t before = kek_arena_available(&e);
    KEK_ModelHandle h = kek_brush_model(&e, &b, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f);
    TEST_ASSERT_TRUE(kek_arena_available(&e) < before);
    kek_model_destroy(&e, h);
    TEST_ASSERT_EQUAL_size_t(before, kek_arena_available(&e));
}

/* ---- joining ---- */

/* Every edge of every triangle that lies on the line z = 6, y = 0 of the
   floors below, as pairs of x: the seam the hall and doorway floors share. */
static int seam_edges(const KEK_model* m, float* xs, int most) {
    int n = 0;
    for (uint16_t f = 0; f < m->faces_count; ++f) {
        uint16_t v[3] = {m->faces[f].a, m->faces[f].b, m->faces[f].c};
        for (int k = 0; k < 3; ++k) {
            KEK_FVec3 p = kek_model_position(m, v[k]), q = kek_model_position(m, v[(k + 1) % 3]);
            if (fabsf(p.z - 6.f) < 0.001f && fabsf(q.z - 6.f) < 0.001f && fabsf(p.y) < 0.001f
                && fabsf(q.y) < 0.001f && n + 2 <= most) {
                /* DJGPP's strict C99 headers don't declare fminf/fmaxf. */
                const int p_first = p.x <= q.x;
                xs[n++] = p_first ? p.x : q.x;
                xs[n++] = p_first ? q.x : p.x;
            }
        }
    }
    return n;
}

/* The template's crack: the doorway floor's corners at x = +-1 on the hall
   floor's long edge. Built together, the long edge is cut there, so the seam
   is the same pair of points on both sides, and nothing else changes. */
static void test_a_corner_on_an_edge_cuts_it(void) {
    KEK_Brush b[2];
    KEK_model* m;
    float xs[16];
    int n, middle = 0;

    b[0] = brush(-6.f, -0.5f, -6.f, 6.f, 0.f, 6.f, 6, KEK_BRUSH_POS_Y);
    b[1] = brush(-1.f, -0.5f, 6.f, 1.f, 0.f, 6.5f, 24, KEK_BRUSH_POS_Y);
    m = kek_model_get(&e, kek_brush_model(&e, b, 2, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(m);
    /* The hall's top is four points and two on an edge: a fan of four from
       a corner with bare edges; the doorway's, two. */
    TEST_ASSERT_EQUAL_UINT16(6, m->faces_count);
    TEST_ASSERT_EQUAL_UINT16(18, m->verts_count);
    n = seam_edges(m, xs, 16);
    for (int i = 0; i < n; i += 2) {
        /* No edge runs past a corner: [-6, -1], [-1, 1], [1, 6]. */
        TEST_ASSERT_TRUE((xs[i] < -0.999f && xs[i + 1] < -0.999f) || (xs[i] > 0.999f && xs[i + 1] > 0.999f)
                         || (fabsf(xs[i] + 1.f) < 0.001f && fabsf(xs[i + 1] - 1.f) < 0.001f));
        middle += fabsf(xs[i] + 1.f) < 0.001f && fabsf(xs[i + 1] - 1.f) < 0.001f;
    }
    /* The middle piece, once from each floor. */
    TEST_ASSERT_EQUAL_INT(2, middle);
}

/* The corners of brushes in another model count as the model's own do, and a
   side whose two opposite edges take corners at the same place is cut across
   between them: a wall with a wall standing against it, floor to ceiling. */
static void test_corners_of_others_cut_and_line_up(void) {
    KEK_Brush wall = brush(-8.5f, 0.f, 26.f, 8.5f, 7.f, 26.5f, 7, KEK_BRUSH_NEG_Z);
    KEK_Brush side = brush(-8.5f, 0.f, 14.f, -8.f, 7.f, 26.f, 7, KEK_BRUSH_POS_X);
    KEK_BrushList others = {&side, 1};
    KEK_model* alone = kek_model_get(&e, kek_brush_model(&e, &wall, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    KEK_model* m = kek_model_get(&e, kek_brush_model_joined(&e, &wall, 1, &others, 1,
                                                            KEK_TEXTURE_HANDLE_INVALID, 1.f));
    int across = 0;

    TEST_ASSERT_NOT_NULL(alone);
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT16(2, alone->faces_count);
    /* Two strips of two triangles, no point added in the middle. */
    TEST_ASSERT_EQUAL_UINT16(4, m->faces_count);
    TEST_ASSERT_EQUAL_UINT16(10, m->verts_count);
    for (uint16_t f = 0; f < m->faces_count; ++f) {
        uint16_t v[3] = {m->faces[f].a, m->faces[f].b, m->faces[f].c};
        for (int k = 0; k < 3; ++k) {
            KEK_FVec3 p = kek_model_position(m, v[k]), q = kek_model_position(m, v[(k + 1) % 3]);
            across += fabsf(p.x + 8.f) < 0.001f && fabsf(q.x + 8.f) < 0.001f;
        }
    }
    /* The line where the walls meet is an edge of both strips. */
    TEST_ASSERT_EQUAL_INT(2, across);
}

/* Exactly on a grid of 0.25, wherever the model's box is. */
static void test_corners_land_on_the_grid_in_any_model(void) {
    KEK_Brush small = brush(-1.f, 0.f, 6.f, 1.f, 0.25f, 6.5f, 7, 0);
    KEK_Brush large = brush(-30.75f, -2.f, -6.f, 1.f, 0.f, 6.f, 7, 0);
    KEK_model* a = kek_model_get(&e, kek_brush_model(&e, &small, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    KEK_model* b = kek_model_get(&e, kek_brush_model(&e, &large, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_NOT_NULL(b);
    for (uint16_t i = 0; i < 8; ++i) {
        KEK_FVec3 p = kek_model_position(a, i), q = kek_model_position(b, i);
        TEST_ASSERT_EQUAL_FLOAT(roundf(p.x * 4.f) / 4.f, p.x);
        TEST_ASSERT_EQUAL_FLOAT(roundf(p.z * 4.f) / 4.f, p.z);
        TEST_ASSERT_EQUAL_FLOAT(roundf(q.x * 4.f) / 4.f, q.x);
        TEST_ASSERT_EQUAL_FLOAT(roundf(q.y * 4.f) / 4.f, q.y);
    }
}

/* ---- drawing ---- */

static void draw(KEK_ModelHandle h, KEK_FVec3 camera_position, float yaw) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_FVec3 zero = {0.f, 0.f, 0.f};
    camera.position = camera_position;
    camera.rotation.y = yaw;
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_3d_draw_model(&e, kek_model_get(&e, h), (KEK_Transform3D){zero, zero, {1.f, 1.f, 1.f}});
    kek_test_frame_assert_guards();
}

static void test_draws_from_outside_not_from_inside(void) {
    KEK_Brush b = brush(-1, -1, 4, 1, 1, 6, 12, 0);
    KEK_ModelHandle h = kek_brush_model(&e, &b, 1, KEK_TEXTURE_HANDLE_INVALID, 1.f);
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f);

    draw(h, (KEK_FVec3){0.f, 0.f, 0.f}, 0.f);
    TEST_ASSERT_GREATER_THAN_INT(1000, kek_test_frame_count(&e, 12));

    /* From inside every side faces away. */
    draw(h, (KEK_FVec3){0.f, 0.f, 5.f}, 0.f);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

/* A room's worth of brushes, more than 16 vertices, so the frustum test
   runs on the wide box: in front it draws, turned away it is dropped. */
static void test_wide_model_is_culled_by_its_box(void) {
    KEK_Brush room[3];
    KEK_ModelHandle h;
    room[0] = brush(-3, -2, 8, 3, -1, 14, 2, 0);
    room[1] = brush(-3, -1, 14, 3, 2, 15, 4, 0);
    room[2] = brush(-4, -1, 8, -3, 2, 14, 6, 0);
    h = kek_brush_model(&e, room, 3, KEK_TEXTURE_HANDLE_INVALID, 1.f);
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f);

    draw(h, (KEK_FVec3){0.f, 0.f, 0.f}, 0.f);
    TEST_ASSERT_GREATER_THAN_INT(1000, kek_test_frame_painted(&e));

    draw(h, (KEK_FVec3){0.f, 0.f, 0.f}, 3.14159265f);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_wide_model_has_wide_vertices_only);
    RUN_TEST(test_wide_quantise_is_fine_and_exact_at_the_ends);
    RUN_TEST(test_clone_keeps_wide_vertices);
    RUN_TEST(test_counts_follow_sides);
    RUN_TEST(test_corners_are_exact);
    RUN_TEST(test_textured_uvs_are_world_space);
    RUN_TEST(test_rejections);
    RUN_TEST(test_building_leaves_only_the_model_in_the_arena);
    RUN_TEST(test_a_corner_on_an_edge_cuts_it);
    RUN_TEST(test_corners_of_others_cut_and_line_up);
    RUN_TEST(test_corners_land_on_the_grid_in_any_model);
    RUN_TEST(test_draws_from_outside_not_from_inside);
    RUN_TEST(test_wide_model_is_culled_by_its_box);
    return UNITY_END();
}
