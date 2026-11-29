/* Rays and moving boxes against a handful of axis-aligned boxes. Positions
   are checked against KEK_MOVE_SKIN with a tolerance of a fraction of it:
   what matters is which side of a face a body ends up on, and that it never
   ends up inside. */

#include <math.h>
#include "unity.h"
#include "kek_collide.h"

#define SKIN KEK_MOVE_SKIN
#define TOL (SKIN * 0.25f)

void setUp(void) {
}

void tearDown(void) {
}

static KEK_AABB box(float x0, float y0, float z0, float x1, float y1, float z1) {
    KEK_AABB b;
    b.min = (KEK_FVec3){x0, y0, z0};
    b.max = (KEK_FVec3){x1, y1, z1};
    return b;
}

/* A 1 x 2 x 1 body with its feet at (x, y, z). */
static KEK_AABB body_at(float x, float y, float z) {
    return box(x - 0.5f, y, z - 0.5f, x + 0.5f, y + 2.f, z + 0.5f);
}

/* A floor whose top is y = 0, and a wall whose near face is x = 5. */
static const KEK_AABB WORLD[2] = {
    {{-50.f, -1.f, -50.f}, {50.f, 0.f, 50.f}},
    {{5.f, 0.f, -50.f}, {6.f, 10.f, 50.f}},
};

static void assert_not_inside(const KEK_AABB* boxes, uint32_t count, KEK_AABB body) {
    for (uint32_t i = 0; i < count; ++i) {
        TEST_ASSERT_FALSE(kek_aabb_overlap(boxes[i], body));
    }
}

/* ---- boxes ---- */

static void test_overlap_needs_interiors(void) {
    KEK_AABB a = box(0, 0, 0, 1, 1, 1);
    TEST_ASSERT_TRUE(kek_aabb_overlap(a, box(0.5f, 0.5f, 0.5f, 2, 2, 2)));
    TEST_ASSERT_FALSE(kek_aabb_overlap(a, box(1, 0, 0, 2, 1, 1)));   /* face to face */
    TEST_ASSERT_FALSE(kek_aabb_overlap(a, box(0, 1, 0, 1, 2, 1)));
    TEST_ASSERT_FALSE(kek_aabb_overlap(a, box(3, 3, 3, 4, 4, 4)));
}

static void test_around(void) {
    KEK_AABB b = kek_aabb_around((KEK_FVec3){1, 2, 3}, (KEK_FVec3){0.5f, 1, 2});
    TEST_ASSERT_EQUAL_FLOAT(0.5f, b.min.x);
    TEST_ASSERT_EQUAL_FLOAT(1.f, b.min.y);
    TEST_ASSERT_EQUAL_FLOAT(5.f, b.max.z);
}

/* ---- rays ---- */

static void test_ray_hits_near_face_with_normal(void) {
    KEK_RayHit hit;
    TEST_ASSERT_TRUE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 1, 0}, (KEK_FVec3){1, 0, 0}, 100.f, &hit));
    TEST_ASSERT_EQUAL_UINT32(1, hit.index);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 5.f, hit.t);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 5.f, hit.point.x);
    TEST_ASSERT_EQUAL_FLOAT(-1.f, hit.normal.x);
    TEST_ASSERT_EQUAL_FLOAT(0.f, hit.normal.y);
}

static void test_ray_picks_nearest(void) {
    KEK_RayHit hit;
    /* Down at the floor from above; the wall is beside, not below. */
    TEST_ASSERT_TRUE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 3, 0}, (KEK_FVec3){0, -1, 0}, 100.f, &hit));
    TEST_ASSERT_EQUAL_UINT32(0, hit.index);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 3.f, hit.t);
    TEST_ASSERT_EQUAL_FLOAT(1.f, hit.normal.y);
}

static void test_ray_respects_max_t_and_direction(void) {
    KEK_RayHit hit = {0};
    hit.index = 99;
    TEST_ASSERT_FALSE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 1, 0}, (KEK_FVec3){1, 0, 0}, 4.f, &hit));
    TEST_ASSERT_FALSE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 1, 0}, (KEK_FVec3){-1, 0, 0}, 100.f, &hit));
    TEST_ASSERT_EQUAL_UINT32(99, hit.index); /* left alone */
    /* Not unit length: t is in multiples of dir. */
    TEST_ASSERT_TRUE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 1, 0}, (KEK_FVec3){2, 0, 0}, 100.f, &hit));
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 2.5f, hit.t);
}

static void test_ray_parallel_outside_misses(void) {
    KEK_RayHit hit;
    KEK_AABB b = box(0, 0, 0, 1, 1, 1);
    TEST_ASSERT_FALSE(kek_ray_aabbs(&b, 1, (KEK_FVec3){-1, 2, 0.5f}, (KEK_FVec3){1, 0, 0}, 10.f, &hit));
}

static void test_ray_from_inside_hits_at_zero(void) {
    KEK_RayHit hit;
    KEK_AABB b = box(0, 0, 0, 1, 1, 1);
    TEST_ASSERT_TRUE(kek_ray_aabbs(&b, 1, (KEK_FVec3){0.5f, 0.5f, 0.5f}, (KEK_FVec3){0, 0, 1}, 10.f, &hit));
    TEST_ASSERT_EQUAL_FLOAT(0.f, hit.t);
    TEST_ASSERT_EQUAL_FLOAT(0.f, hit.normal.x);
    TEST_ASSERT_EQUAL_FLOAT(0.f, hit.normal.y);
    TEST_ASSERT_EQUAL_FLOAT(0.f, hit.normal.z);
}

static void test_ray_rejects_nan(void) {
    KEK_RayHit hit;
    TEST_ASSERT_FALSE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){NAN, 1, 0}, (KEK_FVec3){1, 0, 0}, 100.f, &hit));
    TEST_ASSERT_FALSE(kek_ray_aabbs(WORLD, 2, (KEK_FVec3){0, 1, 0}, (KEK_FVec3){1, 0, 0}, NAN, &hit));
}

/* ---- moving ---- */

static void test_free_move_goes_all_the_way(void) {
    KEK_AABB b = body_at(0, 1, 0);
    unsigned flags = kek_move_aabb(WORLD, 2, &b, (KEK_FVec3){1, 0.5f, -2}, 0.f);
    TEST_ASSERT_EQUAL_UINT(0, flags);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.5f, b.min.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.5f, b.min.y);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, -2.5f, b.min.z);
}

static void test_lands_on_floor(void) {
    KEK_AABB b = body_at(0, 1, 0);
    unsigned flags = kek_move_aabb(WORLD, 2, &b, (KEK_FVec3){0, -3, 0}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_GROUND);
    TEST_ASSERT_FLOAT_WITHIN(TOL, SKIN, b.min.y);
    assert_not_inside(WORLD, 2, b);

    /* Standing: a small fall is stopped at once and still reports ground. */
    flags = kek_move_aabb(WORLD, 2, &b, (KEK_FVec3){0, -0.01f, 0}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_GROUND);
    TEST_ASSERT_FLOAT_WITHIN(TOL, SKIN, b.min.y);
}

static void test_ceiling(void) {
    KEK_AABB roof = box(-5, 4, -5, 5, 5, 5);
    KEK_AABB b = body_at(0, 0.5f, 0);
    unsigned flags = kek_move_aabb(&roof, 1, &b, (KEK_FVec3){0, 3, 0}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_CEILING);
    TEST_ASSERT_FALSE(flags & KEK_MOVE_GROUND);
    TEST_ASSERT_FLOAT_WITHIN(TOL, 4.f - SKIN, b.max.y);
}

static void test_wall_stops_and_slides(void) {
    KEK_AABB b = body_at(0, SKIN, 0);
    unsigned flags = kek_move_aabb(WORLD, 2, &b, (KEK_FVec3){10, -0.01f, 3}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_FALSE(flags & KEK_MOVE_HIT_Z);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_GROUND);
    TEST_ASSERT_FLOAT_WITHIN(TOL, 5.f - SKIN, b.max.x);
    /* Along the wall, the whole way: the floor under it does not snag. */
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 2.5f, b.min.z);
    assert_not_inside(WORLD, 2, b);
}

static void test_no_tunnelling(void) {
    KEK_AABB thin = box(3, 0, -5, 3.01f, 3, 5);
    KEK_AABB b = body_at(0, 0, 0);
    unsigned flags = kek_move_aabb(&thin, 1, &b, (KEK_FVec3){1000, 0, 0}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_TRUE(b.max.x < 3.f);
}

static void test_inside_can_walk_out(void) {
    KEK_AABB crate = box(-1, 0, -1, 1, 1, 1);
    KEK_AABB b = body_at(0, 0.5f, 0);
    unsigned flags = kek_move_aabb(&crate, 1, &b, (KEK_FVec3){3, 0, 0}, 0.f);
    TEST_ASSERT_EQUAL_UINT(0, flags);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 2.5f, b.min.x);
}

/* A floor at 0 and a step 0.3 high starting at x = 2. */
static const KEK_AABB STAIR[2] = {
    {{-50.f, -1.f, -50.f}, {50.f, 0.f, 50.f}},
    {{2.f, 0.f, -50.f}, {50.f, 0.3f, 50.f}},
};

static void test_steps_up_low_step(void) {
    KEK_AABB b = body_at(0, SKIN, 0);
    unsigned flags = kek_move_aabb(STAIR, 2, &b, (KEK_FVec3){2, -0.01f, 0}, 0.4f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_STEPPED);
    TEST_ASSERT_FALSE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.5f, b.min.x);
    TEST_ASSERT_FLOAT_WITHIN(TOL, 0.3f + SKIN, b.min.y);
    assert_not_inside(STAIR, 2, b);
}

static void test_no_step_when_too_high_or_disabled(void) {
    KEK_AABB b = body_at(0, SKIN, 0);
    unsigned flags = kek_move_aabb(STAIR, 2, &b, (KEK_FVec3){2, -0.01f, 0}, 0.2f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_FALSE(flags & KEK_MOVE_STEPPED);
    TEST_ASSERT_FLOAT_WITHIN(TOL, 2.f - SKIN, b.max.x);

    b = body_at(0, SKIN, 0);
    flags = kek_move_aabb(STAIR, 2, &b, (KEK_FVec3){2, -0.01f, 0}, 0.f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_FLOAT_WITHIN(TOL, SKIN, b.min.y);
}

static void test_no_step_in_the_air(void) {
    KEK_AABB b = body_at(0, 0.1f, 0);
    /* Rising: not on the ground, so the step blocks like a wall. */
    unsigned flags = kek_move_aabb(STAIR, 2, &b, (KEK_FVec3){2, 0.01f, 0}, 0.4f);
    TEST_ASSERT_TRUE(flags & KEK_MOVE_HIT_X);
    TEST_ASSERT_FALSE(flags & KEK_MOVE_STEPPED);
}

static void test_move_rejects_nan(void) {
    KEK_AABB b = body_at(0, 1, 0);
    KEK_AABB before = b;
    TEST_ASSERT_EQUAL_UINT(0, kek_move_aabb(WORLD, 2, &b, (KEK_FVec3){NAN, 0, 0}, 0.f));
    TEST_ASSERT_EQUAL_FLOAT(before.min.x, b.min.x);
    TEST_ASSERT_EQUAL_UINT(0, kek_move_aabb(NULL, 2, &b, (KEK_FVec3){1, 0, 0}, 0.f));
    /* No boxes at all is a free move. */
    TEST_ASSERT_EQUAL_UINT(0, kek_move_aabb(NULL, 0, &b, (KEK_FVec3){1, 0, 0}, 0.f));
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, before.min.x + 1.f, b.min.x);
}

/* Walking into a corner for a thousand small steps, the way a player does,
   never ends inside either wall or the floor. */
static void test_corner_grind(void) {
    static const KEK_AABB room[3] = {
        {{-10.f, -1.f, -10.f}, {10.f, 0.f, 10.f}},
        {{3.f, 0.f, -10.f}, {4.f, 3.f, 10.f}},
        {{-10.f, 0.f, 3.f}, {10.f, 3.f, 4.f}},
    };
    KEK_AABB b = body_at(0, SKIN, 0);
    for (int i = 0; i < 1000; ++i) {
        kek_move_aabb(room, 3, &b, (KEK_FVec3){0.037f, -0.02f, 0.051f}, 0.35f);
        assert_not_inside(room, 3, b);
    }
    TEST_ASSERT_FLOAT_WITHIN(TOL, 3.f - SKIN, b.max.x);
    TEST_ASSERT_FLOAT_WITHIN(TOL, 3.f - SKIN, b.max.z);
    TEST_ASSERT_FLOAT_WITHIN(TOL, SKIN, b.min.y);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_overlap_needs_interiors);
    RUN_TEST(test_around);
    RUN_TEST(test_ray_hits_near_face_with_normal);
    RUN_TEST(test_ray_picks_nearest);
    RUN_TEST(test_ray_respects_max_t_and_direction);
    RUN_TEST(test_ray_parallel_outside_misses);
    RUN_TEST(test_ray_from_inside_hits_at_zero);
    RUN_TEST(test_ray_rejects_nan);
    RUN_TEST(test_free_move_goes_all_the_way);
    RUN_TEST(test_lands_on_floor);
    RUN_TEST(test_ceiling);
    RUN_TEST(test_wall_stops_and_slides);
    RUN_TEST(test_no_tunnelling);
    RUN_TEST(test_inside_can_walk_out);
    RUN_TEST(test_steps_up_low_step);
    RUN_TEST(test_no_step_when_too_high_or_disabled);
    RUN_TEST(test_no_step_in_the_air);
    RUN_TEST(test_move_rejects_nan);
    RUN_TEST(test_corner_grind);
    return UNITY_END();
}
