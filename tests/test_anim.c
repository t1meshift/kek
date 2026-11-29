/* Clip playback and drawing by frame, on a model built by hand: 6 frames,
   "walk" over frames 0..3 looping at 10 fps with "a" on its frame 0 and "b"
   on its frame 2, "die" over frames 4..5 once at 5 fps with "c" on its
   frame 1. Times are chosen to land between frame boundaries, so float
   rounding cannot move a result. */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_anim.h"
#include "kek_model.h"
#include "test_support.h"

static KEK_engine e;
static KEK_ModelHandle handle;
static KEK_model* m;
static KEK_AnimEvent ev[8];

static void name(char dst[KEK_MODEL_CLIP_NAME], const char* s) {
    memset(dst, 0, KEK_MODEL_CLIP_NAME);
    (void)snprintf(dst, KEK_MODEL_CLIP_NAME, "%s", s);
}

void setUp(void) {
    /* A quad in front of the camera; frames 1..5 move it right by f, so
       frame 5 is out of view. */
    static const KEK_FVec3 base[4] = {{-1, -1, 5}, {1, -1, 5}, {1, 1, 5}, {-1, 1, 5}};
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
    handle = kek_model_create_animated(&e, 4, 2, 0, KEK_MODEL_FACE_COLORS, 6, 2, 3);
    m = kek_model_get(&e, handle);
    TEST_ASSERT_NOT_NULL(m);
    for (uint16_t f = 0; f < 6; ++f) {
        KEK_FVec3 p[4];
        for (int v = 0; v < 4; ++v) {
            p[v] = base[v];
            p[v].x += (f == 5) ? 50.f : (float)f * 0.1f;
        }
        kek_model_quantise_frame(m, f, p);
    }
    m->faces[0] = (KEK_model_face){0, 2, 1};
    m->faces[1] = (KEK_model_face){0, 3, 2};
    m->face_colors[0] = m->face_colors[1] = 12;

    name(m->clips[0].name, "walk");
    m->clips[0].first_frame = 0;
    m->clips[0].frames_count = 4;
    m->clips[0].fps = 10.f;
    m->clips[0].flags = KEK_MODEL_CLIP_LOOP;
    m->clips[0].first_event = 0;
    m->clips[0].events_count = 2;
    name(m->clips[1].name, "die");
    m->clips[1].first_frame = 4;
    m->clips[1].frames_count = 2;
    m->clips[1].fps = 5.f;
    m->clips[1].flags = 0;
    m->clips[1].first_event = 2;
    m->clips[1].events_count = 1;
    name(m->events[0].name, "a");
    m->events[0].frame = 0;
    name(m->events[1].name, "b");
    m->events[1].frame = 2;
    name(m->events[2].name, "c");
    m->events[2].frame = 1;
}

void tearDown(void) {
}

static KEK_AnimState walk(void) {
    KEK_AnimState s;
    kek_anim_play(&s, (uint16_t)kek_anim_find_clip(m, "walk"));
    return s;
}

static void test_find_clip(void) {
    TEST_ASSERT_EQUAL_INT(0, kek_anim_find_clip(m, "walk"));
    TEST_ASSERT_EQUAL_INT(1, kek_anim_find_clip(m, "die"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_clip(m, "run"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_clip(m, NULL));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_clip(NULL, "walk"));
}

static void test_first_step_reports_the_first_frame(void) {
    KEK_AnimState s = walk();
    TEST_ASSERT_EQUAL_INT(1, kek_anim_step(m, &s, 0.f, ev, 8));
    TEST_ASSERT_EQUAL_STRING("a", ev[0].name);
    TEST_ASSERT_EQUAL_UINT16(0, ev[0].frame);
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_frame(m, &s));
    /* Standing on the same frame reports nothing more. */
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.05f, ev, 8));
}

static void test_a_loop_steps_and_wraps(void) {
    KEK_AnimState s = walk();
    kek_anim_step(m, &s, 0.05f, ev, 8);                         /* frame 0 */
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.1f, ev, 8)); /* 1 */
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_frame(m, &s));
    TEST_ASSERT_EQUAL_INT(1, kek_anim_step(m, &s, 0.1f, ev, 8)); /* 2: b */
    TEST_ASSERT_EQUAL_STRING("b", ev[0].name);
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.1f, ev, 8)); /* 3 */
    TEST_ASSERT_EQUAL_INT(1, kek_anim_step(m, &s, 0.1f, ev, 8)); /* wraps to 0: a */
    TEST_ASSERT_EQUAL_STRING("a", ev[0].name);
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_frame(m, &s));
    TEST_ASSERT_FALSE(s.finished);
    /* The clock wraps too: it does not grow without end. */
    TEST_ASSERT_TRUE(s.time < 0.4f);
}

static void test_a_step_across_the_wrap_reports_in_order(void) {
    KEK_AnimState s = walk();
    kek_anim_step(m, &s, 0.35f, ev, 8);       /* a, b on the way to frame 3 */
    TEST_ASSERT_EQUAL_UINT16(3, kek_anim_frame(m, &s));
    /* 3 -> 0, 1, 2: a then b. */
    TEST_ASSERT_EQUAL_INT(2, kek_anim_step(m, &s, 0.3f, ev, 8));
    TEST_ASSERT_EQUAL_STRING("a", ev[0].name);
    TEST_ASSERT_EQUAL_STRING("b", ev[1].name);
    TEST_ASSERT_EQUAL_UINT16(2, kek_anim_frame(m, &s));
}

static void test_a_step_longer_than_the_clip_reports_each_event_once(void) {
    KEK_AnimState s = walk();
    kek_anim_step(m, &s, 0.05f, ev, 8);
    TEST_ASSERT_EQUAL_INT(2, kek_anim_step(m, &s, 1.27f, ev, 8));
    TEST_ASSERT_EQUAL_STRING("a", ev[0].name);
    TEST_ASSERT_EQUAL_STRING("b", ev[1].name);
    /* 0.05 + 1.27 = 1.32 s at 10 fps over 4 frames: frame 13 % 4 = 1. */
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_frame(m, &s));
}

static void test_events_stop_at_the_limit(void) {
    KEK_AnimState s = walk();
    kek_anim_step(m, &s, 0.05f, ev, 8);
    TEST_ASSERT_EQUAL_INT(1, kek_anim_step(m, &s, 1.25f, ev, 1));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.f, NULL, 0));
}

static void test_a_once_clip_holds_its_last_frame(void) {
    KEK_AnimState s;
    kek_anim_play(&s, 1);
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.f, ev, 8));
    TEST_ASSERT_EQUAL_UINT16(4, kek_anim_frame(m, &s));
    TEST_ASSERT_EQUAL_INT(1, kek_anim_step(m, &s, 0.25f, ev, 8)); /* its frame 1: c */
    TEST_ASSERT_EQUAL_STRING("c", ev[0].name);
    TEST_ASSERT_EQUAL_UINT16(1, ev[0].clip);
    TEST_ASSERT_EQUAL_UINT16(5, kek_anim_frame(m, &s));
    TEST_ASSERT_FALSE(s.finished);                                /* 1.25 frames in */
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.25f, ev, 8)); /* 2.5: done */
    TEST_ASSERT_TRUE(s.finished);
    for (int i = 0; i < 10; ++i) {
        TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 1.f, ev, 8));
    }
    TEST_ASSERT_EQUAL_UINT16(5, kek_anim_frame(m, &s));
    TEST_ASSERT_TRUE(s.time <= 0.4f + 1e-6f);
}

static void test_bad_steps_and_clips_do_nothing(void) {
    KEK_AnimState s = walk();
    kek_anim_step(m, &s, 0.15f, ev, 8);
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, NAN, ev, 8));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, -5.f, ev, 8));
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_frame(m, &s));

    kek_anim_play(&s, 7);
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(m, &s, 0.5f, ev, 8));
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_frame(m, &s));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_step(NULL, &s, 0.5f, ev, 8));
}

static void draw(uint16_t frame) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    KEK_FVec3 zero = {0.f, 0.f, 0.f};
    kek_test_frame_clear(&e);
    kek_3d_set_light(&e, zero, 1.f);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_3d_draw_model_frame(&e, m, frame, (KEK_Transform3D){zero, zero, {1.f, 1.f, 1.f}});
    kek_test_frame_assert_guards();
}

static void test_drawing_takes_the_frame_asked_for(void) {
    int at0, at4;
    draw(0);
    at0 = kek_test_frame_count(&e, 12);
    TEST_ASSERT_GREATER_THAN_INT(1000, at0);
    /* Frame 4 is the same quad 0.4 to the right: as much colour, elsewhere.
       Column 191 is past frame 0's right edge (~186) and inside frame 4's
       (~196). */
    draw(4);
    at4 = kek_test_frame_count(&e, 12);
    TEST_ASSERT_INT_WITHIN(at0 / 20, at0, at4);
    TEST_ASSERT_EQUAL_UINT8(12, kek_test_frame_pixel(&e, 191, 100));
    draw(0);
    TEST_ASSERT_EQUAL_UINT8(0, kek_test_frame_pixel(&e, 191, 100));
    /* Frame 5 is out of view; frame 6 does not exist. */
    draw(5);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    draw(6);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

static void test_a_clone_keeps_the_animation(void) {
    KEK_model* c = kek_model_get(&e, kek_model_clone(&e, m));
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_UINT16(6, c->frames_count);
    TEST_ASSERT_EQUAL_UINT16(2, c->clips_count);
    TEST_ASSERT_EQUAL_UINT16(3, c->events_count);
    TEST_ASSERT_TRUE(c->frames != m->frames);
    TEST_ASSERT_EQUAL_MEMORY(m->verts, c->verts, (size_t)6 * 4 * sizeof(KEK_model_vertex));
    TEST_ASSERT_EQUAL_STRING("die", c->clips[1].name);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_find_clip);
    RUN_TEST(test_first_step_reports_the_first_frame);
    RUN_TEST(test_a_loop_steps_and_wraps);
    RUN_TEST(test_a_step_across_the_wrap_reports_in_order);
    RUN_TEST(test_a_step_longer_than_the_clip_reports_each_event_once);
    RUN_TEST(test_events_stop_at_the_limit);
    RUN_TEST(test_a_once_clip_holds_its_last_frame);
    RUN_TEST(test_bad_steps_and_clips_do_nothing);
    RUN_TEST(test_drawing_takes_the_frame_asked_for);
    RUN_TEST(test_a_clone_keeps_the_animation);
    return UNITY_END();
}
