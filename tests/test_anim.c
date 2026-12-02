/* Clip playback and drawing by frame, on a model built by hand: 6 frames,
   "walk" over frames 0..3 looping at 10 fps with "a" on its frame 0 and "b"
   on its frame 2, "die" over frames 4..5 once at 5 fps with "c" on its
   frame 1. Times are chosen to land between frame boundaries, so float
   rounding cannot move a result. A tag, "hand", hangs half a unit in
   front of the quad on every frame; the entity pass draws a small quad of
   colour 14 on it. */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_anim.h"
#include "kek_entity.h"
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
    handle = kek_model_create_animated(&e, 4, 2, 0, KEK_MODEL_FACE_COLORS, 6, 2, 3, 1);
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

    /* One tag, "hand": half a unit in front of the quad, moving right with
       it, unturned except on frame 1. */
    name(m->tags[0].name, "hand");
    for (uint16_t f = 0; f < 6; ++f) {
        m->tag_frames[f].position = (KEK_FVec3){(float)f * 0.1f, 0.f, 4.5f};
        m->tag_frames[f].rotation = kek_mat3_from_euler((KEK_FVec3){0.f, 0.f, 0.f});
    }
    m->tag_frames[1].rotation = kek_mat3_from_euler((KEK_FVec3){0.3f, -1.1f, 0.7f});
}

/* A small quad of colour 14 around its own origin, facing the camera like m:
   what hangs on the tag. */
static KEK_ModelHandle held_quad(void) {
    static const KEK_FVec3 corners[4] = {{-.2f, -.2f, 0}, {.2f, -.2f, 0}, {.2f, .2f, 0}, {-.2f, .2f, 0}};
    KEK_ModelHandle h = kek_model_create(&e, 4, 2, 0, KEK_MODEL_FACE_COLORS);
    KEK_model* q = kek_model_get(&e, h);
    TEST_ASSERT_NOT_NULL(q);
    kek_model_quantise(q, corners);
    q->faces[0] = (KEK_model_face){0, 2, 1};
    q->faces[1] = (KEK_model_face){0, 3, 2};
    q->face_colors[0] = q->face_colors[1] = 14;
    return h;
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
    TEST_ASSERT_EQUAL_UINT16(1, c->tags_count);
    TEST_ASSERT_EQUAL_STRING("hand", c->tags[0].name);
    TEST_ASSERT_TRUE(c->tag_frames != m->tag_frames);
    TEST_ASSERT_EQUAL_MEMORY(m->tag_frames, c->tag_frames, 6 * sizeof(KEK_model_tag_frame));
}

static void test_a_model_has_at_most_eight_tags(void) {
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID,
                             kek_model_create_animated(&e, 4, 2, 0, 0, 1, 0, 0, KEK_MODEL_TAGS_MAX + 1));
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, kek_model_create_animated(&e, 4, 2, 0, 0, 1, 0, 0, KEK_MODEL_TAGS_MAX)));
}

static void assert_mat3_within(float tolerance, KEK_Mat3 want, KEK_Mat3 got) {
    for (int i = 0; i < 9; ++i) {
        TEST_ASSERT_FLOAT_WITHIN(tolerance, want.m[i], got.m[i]);
    }
}

static void test_euler_angles_round_trip_through_a_matrix(void) {
    static const KEK_FVec3 angles[] = {
        {0.f, 0.f, 0.f}, {0.4f, 1.2f, -0.5f}, {-2.9f, -0.3f, 3.0f}, {0.3f, -1.1f, 0.7f},
        /* Straight up or down: x and z are one turn. */
        {0.2f, 1.5707964f, 0.3f}, {-1.f, -1.5707964f, 0.5f},
    };
    for (size_t i = 0; i < sizeof(angles) / sizeof(angles[0]); ++i) {
        KEK_Mat3 r = kek_mat3_from_euler(angles[i]);
        assert_mat3_within(1e-5f, r, kek_mat3_from_euler(kek_mat3_to_euler(r)));
    }
}

/* A point p of what hangs, put in the world two ways: through the tag and
   the parent by hand, and through the transform kek_anim_tag gives. */
static void assert_tag_carries(uint16_t frame, KEK_Transform3D parent) {
    static const KEK_FVec3 points[] = {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.3f, -0.2f, 0.9f}};
    const KEK_model_tag_frame* t = &m->tag_frames[frame];
    KEK_Mat3 rp = kek_mat3_from_euler(parent.rotation);
    KEK_Transform3D out;
    KEK_Mat3 ro;

    TEST_ASSERT_TRUE(kek_anim_tag(m, frame, "hand", parent, &out));
    ro = kek_mat3_from_euler(out.rotation);
    TEST_ASSERT_EQUAL_FLOAT(parent.scale.x, out.scale.x);
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); ++i) {
        KEK_FVec3 p = points[i];
        KEK_FVec3 in_model = kek_mat3_apply(t->rotation, p);
        KEK_FVec3 want, got;
        in_model = (KEK_FVec3){(in_model.x + t->position.x) * parent.scale.x,
                               (in_model.y + t->position.y) * parent.scale.y,
                               (in_model.z + t->position.z) * parent.scale.z};
        want = kek_mat3_apply(rp, in_model);
        want = (KEK_FVec3){want.x + parent.position.x, want.y + parent.position.y, want.z + parent.position.z};
        got = kek_mat3_apply(ro, (KEK_FVec3){p.x * out.scale.x, p.y * out.scale.y, p.z * out.scale.z});
        got = (KEK_FVec3){got.x + out.position.x, got.y + out.position.y, got.z + out.position.z};
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, want.x, got.x);
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, want.y, got.y);
        TEST_ASSERT_FLOAT_WITHIN(1e-4f, want.z, got.z);
    }
}

static void test_a_tag_composes_with_its_parent(void) {
    KEK_Transform3D still = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_Transform3D moved = {{1.f, 2.f, 3.f}, {0.4f, 1.2f, -0.5f}, {2.f, 2.f, 2.f}};
    KEK_Transform3D out;

    /* Unmoved, a tag is where the model has it. */
    TEST_ASSERT_TRUE(kek_anim_tag(m, 4, "hand", still, &out));
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.4f, out.position.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 4.5f, out.position.z);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.f, out.rotation.y);
    for (uint16_t f = 0; f < 6; ++f) {
        assert_tag_carries(f, still);
        assert_tag_carries(f, moved);
    }
}

static void test_a_stretched_parent_still_moves_the_tag_exactly(void) {
    KEK_Transform3D parent = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {3.f, 1.f, 2.f}};
    KEK_Transform3D out;
    TEST_ASSERT_TRUE(kek_anim_tag(m, 4, "hand", parent, &out));
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1.2f, out.position.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 9.f, out.position.z);
}

static void test_a_tag_that_is_not_there_writes_nothing(void) {
    KEK_Transform3D parent = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_Transform3D out = {{9.f, 9.f, 9.f}, {9.f, 9.f, 9.f}, {9.f, 9.f, 9.f}};

    TEST_ASSERT_EQUAL_INT(0, kek_anim_find_tag(m, "hand"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_tag(m, "foot"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_tag(m, NULL));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_find_tag(NULL, "hand"));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_tag(m, 0, "foot", parent, &out));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_tag(m, 6, "hand", parent, &out));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_tag_at(m, 0, 1, parent, &out));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_tag(NULL, 0, "hand", parent, &out));
    TEST_ASSERT_EQUAL_INT(0, kek_anim_tag(m, 0, "hand", parent, NULL));
    TEST_ASSERT_EQUAL_FLOAT(9.f, out.position.x);
    TEST_ASSERT_EQUAL_FLOAT(9.f, out.scale.z);
}

/* ---- The entity pass ---- */

static void draw_entities(KEK_Entity* list, uint16_t count) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    kek_test_frame_clear(&e);
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &camera));
    kek_entity_draw(&e, list, count);
    kek_test_frame_assert_guards();
}

static void test_an_entity_draws_its_frame_and_what_it_holds(void) {
    KEK_Transform3D at = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_ModelHandle quad = held_quad();
    KEK_Entity ent[2];
    int alone, holding;

    kek_entity_init(&ent[0], handle, at);
    kek_entity_init(&ent[1], KEK_MODEL_HANDLE_INVALID, at);   /* a hole in the array */
    draw_entities(ent, 2);
    alone = kek_test_frame_count(&e, 12);
    TEST_ASSERT_GREATER_THAN_INT(1000, alone);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 14));

    TEST_ASSERT_EQUAL_INT(-1, kek_entity_attach(&e, &ent[0], "foot", quad));
    TEST_ASSERT_EQUAL_INT(0, kek_entity_attach(&e, &ent[0], "hand", quad));
    draw_entities(ent, 2);
    holding = kek_test_frame_count(&e, 14);
    /* In front of the quad, in the middle: it covers some of the 12. */
    TEST_ASSERT_GREATER_THAN_INT(100, holding);
    TEST_ASSERT_EQUAL_UINT8(14, kek_test_frame_pixel(&e, KEK_TEST_WIDTH / 2, KEK_TEST_HEIGHT / 2));
    TEST_ASSERT_EQUAL_INT(alone, kek_test_frame_count(&e, 12) + holding);

    /* Attaching to the same tag again replaces what hangs there. */
    TEST_ASSERT_EQUAL_INT(0, kek_entity_attach(&e, &ent[0], "hand", quad));
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, ent[0].attached[1].model);

    /* On frame 4 the tag has moved right with the quad. */
    kek_anim_play(&ent[0].anim, 1);
    kek_anim_step(m, &ent[0].anim, 0.f, NULL, 0);
    draw_entities(ent, 2);
    TEST_ASSERT_INT_WITHIN(holding / 5, holding, kek_test_frame_count(&e, 14));
    TEST_ASSERT_NOT_EQUAL(14, kek_test_frame_pixel(&e, KEK_TEST_WIDTH / 2 - 12, KEK_TEST_HEIGHT / 2));

    kek_entity_detach(&e, &ent[0], "hand");
    draw_entities(ent, 2);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 14));

    ent[0].flags |= KEK_ENTITY_HIDDEN;
    draw_entities(ent, 2);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
}

static void test_entities_step_and_report_whose_events(void) {
    KEK_Transform3D at = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_Entity ent[3];
    KEK_EntityEvent got[4];

    kek_entity_init(&ent[0], handle, at);
    kek_entity_init(&ent[1], KEK_MODEL_HANDLE_INVALID, at);
    kek_entity_init(&ent[2], handle, at);
    TEST_ASSERT_TRUE(kek_entity_play(&e, &ent[0], "walk"));
    TEST_ASSERT_TRUE(kek_entity_play(&e, &ent[2], "die"));
    TEST_ASSERT_FALSE(kek_entity_play(&e, &ent[2], "run"));
    TEST_ASSERT_EQUAL_UINT16(1, ent[2].anim.clip);

    TEST_ASSERT_EQUAL_INT(1, kek_entity_step(&e, ent, 3, 0.f, got, 4));    /* walk's frame 0: a */
    TEST_ASSERT_EQUAL_UINT16(0, got[0].entity);
    TEST_ASSERT_EQUAL_STRING("a", got[0].event.name);
    /* 0.25 s: walk to its frame 2 (b), die to its frame 1 (c). */
    TEST_ASSERT_EQUAL_INT(2, kek_entity_step(&e, ent, 3, 0.25f, got, 4));
    TEST_ASSERT_EQUAL_UINT16(0, got[0].entity);
    TEST_ASSERT_EQUAL_STRING("b", got[0].event.name);
    TEST_ASSERT_EQUAL_UINT16(2, got[1].entity);
    TEST_ASSERT_EQUAL_STRING("c", got[1].event.name);
    TEST_ASSERT_EQUAL_UINT16(5, kek_anim_frame(m, &ent[2].anim));

    /* Without room the clips still move on. */
    TEST_ASSERT_EQUAL_INT(0, kek_entity_step(&e, ent, 3, 0.2f, NULL, 4));
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_frame(m, &ent[0].anim));        /* 0.45 s: wrapped to frame 0 */
    TEST_ASSERT_EQUAL_INT(0, kek_entity_step(&e, NULL, 3, 0.2f, got, 4));
}

void test_a_model_table_views_the_model(void) {
    KEK_AnimTable t = kek_anim_model_table(m);
    KEK_AnimTable none = kek_anim_model_table(NULL);

    TEST_ASSERT_EQUAL_PTR(m->clips, t.clips);
    TEST_ASSERT_EQUAL_UINT16(2, t.clips_count);
    TEST_ASSERT_EQUAL_PTR(m->events, t.events);
    TEST_ASSERT_EQUAL_UINT16(3, t.events_count);
    TEST_ASSERT_EQUAL_UINT16(6, t.frames_count);
    TEST_ASSERT_NULL(none.clips);
    TEST_ASSERT_NULL(none.events);
    TEST_ASSERT_EQUAL_UINT16(0, none.clips_count + none.events_count + none.frames_count);
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_table_find_clip(NULL, "walk"));
}

/* Clips that belong to no model, in arrays of their own, play exactly as
   the model's: the same states, events and frames step for step. */
void test_a_table_of_its_own_plays_as_the_model_does(void) {
    static const float steps[] = {0.f, 0.05f, 0.13f, 0.27f, 1.01f, -1.f, 0.f, 0.09f, 0.41f};
    static KEK_AnimClip clips[2];
    static KEK_AnimClipEvent events[3];
    KEK_AnimTable own;
    KEK_AnimEvent mine[8];

    memcpy(clips, m->clips, sizeof(clips));
    memcpy(events, m->events, sizeof(events));
    own = (KEK_AnimTable){clips, 2, events, 3, 6};

    for (uint16_t clip = 0; clip < 2; ++clip) {
        KEK_AnimState sm, so;
        kek_anim_play(&sm, clip);
        kek_anim_play(&so, clip);
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
            int nm = kek_anim_step(m, &sm, steps[i], ev, 8);
            int no = kek_anim_table_step(&own, &so, steps[i], mine, 8);
            TEST_ASSERT_EQUAL_INT(nm, no);
            for (int k = 0; k < nm; ++k) {
                TEST_ASSERT_EQUAL_STRING(ev[k].name, mine[k].name);
                TEST_ASSERT_TRUE(mine[k].name >= events[0].name && mine[k].name <= events[2].name);
                TEST_ASSERT_EQUAL_UINT16(ev[k].clip, mine[k].clip);
                TEST_ASSERT_EQUAL_UINT16(ev[k].frame, mine[k].frame);
            }
            TEST_ASSERT_EQUAL_FLOAT(sm.time, so.time);
            TEST_ASSERT_EQUAL_INT16(sm.shown, so.shown);
            TEST_ASSERT_EQUAL_UINT8(sm.finished, so.finished);
            TEST_ASSERT_EQUAL_UINT16(kek_anim_frame(m, &sm), kek_anim_table_frame(&own, &so));
        }
    }
    TEST_ASSERT_EQUAL_INT(1, kek_anim_table_find_clip(&own, "die"));
    TEST_ASSERT_EQUAL_INT(-1, kek_anim_table_find_clip(&own, "run"));
}

/* Where the playhead is within its clip, for an owner that lays the clip's
   steps out its own way: "die" is frames 4..5 of the model but steps 0..1
   of its clip. */
void test_the_frame_within_the_clip(void) {
    KEK_AnimTable t = kek_anim_model_table(m);
    KEK_AnimState s;

    kek_anim_play(&s, 1);
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_table_clip_frame(&t, &s));   /* before the first step */
    kek_anim_table_step(&t, &s, 0.f, NULL, 0);
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_table_clip_frame(&t, &s));
    TEST_ASSERT_EQUAL_UINT16(4, kek_anim_table_frame(&t, &s));
    kek_anim_table_step(&t, &s, 0.3f, NULL, 0);
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_table_clip_frame(&t, &s));
    TEST_ASSERT_EQUAL_UINT16(5, kek_anim_table_frame(&t, &s));
    kek_anim_table_step(&t, &s, 5.f, NULL, 0);                         /* held on its last */
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_table_clip_frame(&t, &s));

    /* A frame table shorter than the clips claim holds the absolute frame
       below it; the frame within the clip does not depend on it. */
    t.frames_count = 3;
    TEST_ASSERT_EQUAL_UINT16(2, kek_anim_table_frame(&t, &s));
    TEST_ASSERT_EQUAL_UINT16(1, kek_anim_table_clip_frame(&t, &s));

    s.clip = 7;
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_table_clip_frame(&t, &s));
    TEST_ASSERT_EQUAL_UINT16(0, kek_anim_table_clip_frame(NULL, &s));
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
    RUN_TEST(test_a_model_has_at_most_eight_tags);
    RUN_TEST(test_euler_angles_round_trip_through_a_matrix);
    RUN_TEST(test_a_tag_composes_with_its_parent);
    RUN_TEST(test_a_stretched_parent_still_moves_the_tag_exactly);
    RUN_TEST(test_a_tag_that_is_not_there_writes_nothing);
    RUN_TEST(test_an_entity_draws_its_frame_and_what_it_holds);
    RUN_TEST(test_entities_step_and_report_whose_events);
    RUN_TEST(test_a_model_table_views_the_model);
    RUN_TEST(test_a_table_of_its_own_plays_as_the_model_does);
    RUN_TEST(test_the_frame_within_the_clip);
    return UNITY_END();
}
