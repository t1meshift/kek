/* Mouse state: motion, cursor, buttons, wheel, capture, and the [input]
   settings. Driven as the platform layer drives it (kek_mouse_* events, then
   kek_update()); what matters is what the scene's update sees, so a probe
   scene records the queries on every update, as tests/test_input.c does for
   keys. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_cfg.h"
#include "kek_mouse.h"
#include "test_support.h"

#define DT 33.f
#define BTN KEK_MOUSE_LEFT

typedef struct Seen {
    int held, pressed, released;
    int32_t dx, dy, wheel;
} Seen;

typedef struct Probe {
    KEK_scene base;
    int updates;
    int enters;
    Seen at_update;
    Seen at_enter;
    Seen at_render;
    KEK_scene* request_on_press;
} Probe;

static KEK_engine e;
static Probe A;
static Probe B;

static Seen see(const KEK_engine* engine) {
    Seen s;
    s.held = kek_mouse_held(engine, BTN);
    s.pressed = kek_mouse_pressed(engine, BTN);
    s.released = kek_mouse_released(engine, BTN);
    kek_mouse_delta(engine, &s.dx, &s.dy);
    s.wheel = kek_mouse_wheel_delta(engine);
    return s;
}

static void probe_enter(KEK_scene* scene, KEK_engine* engine) {
    Probe* p = (Probe*)scene;
    p->enters++;
    p->at_enter = see(engine);
}

static void probe_update(KEK_scene* scene, KEK_engine* engine, float dt) {
    Probe* p = (Probe*)scene;
    (void)dt;
    p->updates++;
    p->at_update = see(engine);
    if (p->request_on_press && kek_mouse_pressed(engine, BTN)) {
        kek_request_scene(engine, p->request_on_press);
    }
}

static void probe_render(KEK_scene* scene, KEK_engine* engine) {
    ((Probe*)scene)->at_render = see(engine);
}

static void probe_init(Probe* p) {
    memset(p, 0, sizeof(*p));
    p->base.enter = probe_enter;
    p->base.update = probe_update;
    p->base.render = probe_render;
}

void setUp(void) {
    kek_test_init(&e);
    probe_init(&A);
    probe_init(&B);
    kek_set_scene(&e, &A.base);
}

void tearDown(void) {
}

static Seen update(Probe* p) {
    int before = p->updates;
    kek_update(&e, DT);
    TEST_ASSERT_EQUAL_INT(before + 1, p->updates);
    return p->at_update;
}

#define assert_btn(held, pressed, released, s) \
    assert_btn_at(__LINE__, (held), (pressed), (released), (s))

static void assert_btn_at(int line, int held, int pressed, int released, Seen s) {
    UNITY_TEST_ASSERT_EQUAL_INT(held, s.held, line, "held");
    UNITY_TEST_ASSERT_EQUAL_INT(pressed, s.pressed, line, "pressed");
    UNITY_TEST_ASSERT_EQUAL_INT(released, s.released, line, "released");
}

/* ---- Motion ---- */

void test_nothing_happens_after_init(void) {
    int32_t dx = 7, dy = 7;

    for (int b = 0; b < KEK_MOUSE_BUTTONS; ++b) {
        TEST_ASSERT_FALSE(kek_mouse_held(&e, b));
        TEST_ASSERT_FALSE(kek_mouse_pressed(&e, b));
        TEST_ASSERT_FALSE(kek_mouse_released(&e, b));
    }
    kek_mouse_delta(&e, &dx, &dy);
    TEST_ASSERT_EQUAL_INT32(0, dx);
    TEST_ASSERT_EQUAL_INT32(0, dy);
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_wheel_delta(&e));
    TEST_ASSERT_FALSE(kek_mouse_captured(&e));
    TEST_ASSERT_TRUE(kek_mouse_present(&e));
}

void test_motion_accumulates_until_the_update_and_resets_after_it(void) {
    Seen s;

    kek_mouse_motion(&e, 3, -2);
    kek_mouse_motion(&e, 4, 5);
    kek_mouse_motion(&e, -1, 0);
    s = update(&A);
    TEST_ASSERT_EQUAL_INT32(6, s.dx);
    TEST_ASSERT_EQUAL_INT32(3, s.dy);

    /* Gone by the render, and from the next update. */
    kek_render(&e);
    TEST_ASSERT_EQUAL_INT32(0, A.at_render.dx);
    TEST_ASSERT_EQUAL_INT32(0, A.at_render.dy);
    s = update(&A);
    TEST_ASSERT_EQUAL_INT32(0, s.dx);
    TEST_ASSERT_EQUAL_INT32(0, s.dy);
}

/* Motion is not an edge: a switch that happens outside the frame leaves it for
   the next update. */
void test_motion_survives_a_set_scene(void) {
    kek_mouse_motion(&e, 5, 6);
    kek_set_scene(&e, &B.base);
    TEST_ASSERT_EQUAL_INT32(5, B.at_enter.dx);
    TEST_ASSERT_EQUAL_INT32(5, update(&B).dx);
}

void test_delta_accepts_null_pointers(void) {
    int32_t dx = 0;
    kek_mouse_motion(&e, 9, 1);
    kek_mouse_delta(&e, &dx, NULL);
    TEST_ASSERT_EQUAL_INT32(9, dx);
    kek_mouse_delta(&e, NULL, NULL);
}

void test_motion_saturates_instead_of_wrapping(void) {
    int32_t dx, dy;
    for (int i = 0; i < 8; ++i) {
        kek_mouse_motion(&e, 0x7FFFFFFF, -0x7FFFFFFF);
    }
    kek_mouse_delta(&e, &dx, &dy);
    TEST_ASSERT_TRUE(dx > 0);
    TEST_ASSERT_TRUE(dy < 0);
}

/* ---- Cursor ---- */

void test_position_is_kept_and_clamped_to_the_frame(void) {
    kek_mouse_position(&e, 10, 20);
    TEST_ASSERT_EQUAL_INT32(10, kek_mouse_x(&e));
    TEST_ASSERT_EQUAL_INT32(20, kek_mouse_y(&e));

    kek_mouse_position(&e, -5, 9999);
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_x(&e));
    TEST_ASSERT_EQUAL_INT32((int32_t)e.h - 1, kek_mouse_y(&e));

    kek_mouse_position(&e, 9999, -1);
    TEST_ASSERT_EQUAL_INT32((int32_t)e.w - 1, kek_mouse_x(&e));
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_y(&e));

    /* A cursor is state, not an event: an update does not reset it. */
    kek_mouse_position(&e, 40, 50);
    update(&A);
    TEST_ASSERT_EQUAL_INT32(40, kek_mouse_x(&e));
    TEST_ASSERT_EQUAL_INT32(50, kek_mouse_y(&e));
}

/* ---- Buttons: the keyboard's rules ---- */

void test_a_press_is_seen_by_one_update_and_the_hold_by_every_update(void) {
    kek_mouse_button(&e, BTN, 1);
    assert_btn(1, 1, 0, update(&A));
    assert_btn(1, 0, 0, update(&A));
    assert_btn(1, 0, 0, update(&A));

    kek_mouse_button(&e, BTN, 0);
    assert_btn(0, 0, 1, update(&A));
    assert_btn(0, 0, 0, update(&A));
}

void test_a_tap_within_one_frame_is_pressed_and_released_in_the_same_update(void) {
    kek_mouse_button(&e, BTN, 1);
    kek_mouse_button(&e, BTN, 0);
    assert_btn(0, 1, 1, update(&A));
    assert_btn(0, 0, 0, update(&A));
}

void test_a_release_and_press_within_one_frame_reports_both_edges(void) {
    kek_mouse_button(&e, BTN, 1);
    update(&A);

    kek_mouse_button(&e, BTN, 0);
    kek_mouse_button(&e, BTN, 1);
    assert_btn(1, 1, 1, update(&A));
    assert_btn(1, 0, 0, update(&A));
}

void test_repeated_downs_are_not_a_second_press(void) {
    kek_mouse_button(&e, BTN, 1);
    kek_mouse_button(&e, BTN, 1);
    assert_btn(1, 1, 0, update(&A));
    kek_mouse_button(&e, BTN, 1);
    assert_btn(1, 0, 0, update(&A));
}

void test_a_release_of_a_button_never_seen_down_is_not_an_edge(void) {
    kek_mouse_button(&e, BTN, 0);
    assert_btn(0, 0, 0, update(&A));
}

void test_buttons_are_independent_and_unknown_ones_are_ignored(void) {
    kek_mouse_button(&e, KEK_MOUSE_RIGHT, 1);
    kek_mouse_button(&e, 7, 1);
    kek_mouse_button(&e, -1, 1);
    TEST_ASSERT_TRUE(kek_mouse_held(&e, KEK_MOUSE_RIGHT));
    TEST_ASSERT_TRUE(kek_mouse_pressed(&e, KEK_MOUSE_RIGHT));
    TEST_ASSERT_FALSE(kek_mouse_held(&e, KEK_MOUSE_LEFT));
    TEST_ASSERT_FALSE(kek_mouse_held(&e, KEK_MOUSE_MIDDLE));
    TEST_ASSERT_FALSE(kek_mouse_held(&e, 7));
    TEST_ASSERT_FALSE(kek_mouse_held(&e, -1));
    TEST_ASSERT_FALSE(kek_mouse_pressed(&e, 7));
    TEST_ASSERT_FALSE(kek_mouse_released(&e, -1));
}

void test_a_press_is_gone_by_render(void) {
    kek_mouse_button(&e, BTN, 1);
    update(&A);
    kek_render(&e);
    assert_btn(1, 0, 0, A.at_render);
}

/* A scene switch does not carry presses over: the click that caused it does
   not fire again on the other side. */
void test_a_requested_switch_does_not_hand_the_press_to_the_new_scene(void) {
    A.request_on_press = &B.base;
    kek_mouse_button(&e, BTN, 1);
    assert_btn(1, 1, 0, update(&A));
    TEST_ASSERT_EQUAL_PTR(&B.base, e.scene);
    assert_btn(1, 0, 0, B.at_enter);
    assert_btn(1, 0, 0, update(&B));

    kek_mouse_button(&e, BTN, 0);
    assert_btn(0, 0, 1, update(&B));
}

void test_set_scene_clears_pending_edges(void) {
    kek_mouse_button(&e, BTN, 1);
    kek_set_scene(&e, &B.base);
    assert_btn(1, 0, 0, B.at_enter);
    assert_btn(1, 0, 0, update(&B));
}

/* ---- Wheel ---- */

void test_wheel_sums_per_update_and_resets(void) {
    kek_mouse_wheel(&e, 1);
    kek_mouse_wheel(&e, 2);
    kek_mouse_wheel(&e, -1);
    TEST_ASSERT_EQUAL_INT32(2, update(&A).wheel);
    TEST_ASSERT_EQUAL_INT32(0, update(&A).wheel);
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_wheel_delta(&e));
}

/* ---- Capture and presence ---- */

void test_capture_is_a_flag_the_game_sets_and_updates_do_not_touch(void) {
    kek_mouse_set_captured(&e, 1);
    TEST_ASSERT_TRUE(kek_mouse_captured(&e));
    update(&A);
    kek_set_scene(&e, &B.base);
    TEST_ASSERT_TRUE(kek_mouse_captured(&e));
    kek_mouse_set_captured(&e, 0);
    TEST_ASSERT_FALSE(kek_mouse_captured(&e));
}

void test_present_flag(void) {
    TEST_ASSERT_TRUE(kek_mouse_present(&e));
    kek_mouse_set_present(&e, 0);
    TEST_ASSERT_FALSE(kek_mouse_present(&e));
    kek_mouse_set_present(&e, 1);
    TEST_ASSERT_TRUE(kek_mouse_present(&e));
}

void test_null_engine_is_harmless(void) {
    kek_mouse_motion(NULL, 1, 1);
    kek_mouse_position(NULL, 1, 1);
    kek_mouse_button(NULL, 0, 1);
    kek_mouse_wheel(NULL, 1);
    kek_mouse_set_present(NULL, 1);
    kek_mouse_set_captured(NULL, 1);
    TEST_ASSERT_FALSE(kek_mouse_held(NULL, 0));
    TEST_ASSERT_FALSE(kek_mouse_present(NULL));
    TEST_ASSERT_FALSE(kek_mouse_captured(NULL));
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_x(NULL));
    TEST_ASSERT_EQUAL_INT32(0, kek_mouse_wheel_delta(NULL));
}

/* ---- [input] settings ---- */

static void cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    (void)kek_input_settings_read_entry((KEK_InputSettings*)ctx, section, key, value);
}

void test_input_settings_defaults_and_sanitizing(void) {
    KEK_InputSettings def = kek_input_settings_default();
    KEK_InputSettings got = kek_get_input_settings(&e);
    KEK_InputSettings bad;
    uint32_t v = kek_input_settings_version(&e);
    volatile float zero = 0.f;

    TEST_ASSERT_EQUAL_FLOAT(1.f, def.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(0u, def.invert_y);
    TEST_ASSERT_EQUAL_FLOAT(def.sensitivity, got.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(def.invert_y, got.invert_y);
    TEST_ASSERT_EQUAL_UINT32(1u, v);

    bad.sensitivity = 1000.f;
    bad.invert_y = 9;
    kek_set_input_settings(&e, &bad);
    got = kek_get_input_settings(&e);
    TEST_ASSERT_EQUAL_FLOAT(KEK_INPUT_SENSITIVITY_MAX, got.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(1u, got.invert_y);
    TEST_ASSERT_EQUAL_UINT32(v + 1u, kek_input_settings_version(&e));

    bad.sensitivity = -3.f;
    kek_set_input_settings(&e, &bad);
    TEST_ASSERT_EQUAL_FLOAT(KEK_INPUT_SENSITIVITY_MIN, kek_get_input_settings(&e).sensitivity);

    bad.sensitivity = zero / zero; /* NaN */
    kek_set_input_settings(&e, &bad);
    TEST_ASSERT_EQUAL_FLOAT(1.f, kek_get_input_settings(&e).sensitivity);

    kek_set_input_settings(&e, NULL);
    got = kek_get_input_settings(&e);
    TEST_ASSERT_EQUAL_FLOAT(def.sensitivity, got.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(def.invert_y, got.invert_y);

    TEST_ASSERT_EQUAL_UINT32(0u, kek_input_settings_version(NULL));
    TEST_ASSERT_EQUAL_FLOAT(1.f, kek_get_input_settings(NULL).sensitivity);
}

void test_input_config_round_trip(void) {
    unsigned char buf[256];
    KEK_MemoryFile file;
    KEK_MemoryAssetProvider prov;
    KEK_AssetStream stream;
    KEK_InputSettings written, parsed;

    memset(&file, 0, sizeof(file));
    file.bytes = buf;
    file.capacity = sizeof(buf);
    kek_asset_memory_init(&prov, 0, 0);
    kek_asset_memory_set_files(&prov, &file, 1);

    written.sensitivity = 2.5f;
    written.invert_y = 1;
    TEST_ASSERT_TRUE(kek_asset_open_write(&prov.base, "kek.cfg", &stream));
    TEST_ASSERT_TRUE(kek_input_settings_write(&stream, &written));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);

    parsed = kek_input_settings_default();
    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "kek.cfg", cfg_cb_, &parsed));
    TEST_ASSERT_EQUAL_FLOAT(2.5f, parsed.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(1u, parsed.invert_y);

    /* Wrong section, unknown key, and values out of range or not numbers. */
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "video", "sensitivity", "1"));
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "input", "unknown", "1"));
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "input", "sensitivity", "abc"));
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "input", "sensitivity", "0"));
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "input", "sensitivity", "99"));
    TEST_ASSERT_FALSE(kek_input_settings_read_entry(&parsed, "input", "invert_y", "maybe"));
    TEST_ASSERT_EQUAL_FLOAT(2.5f, parsed.sensitivity);
    TEST_ASSERT_EQUAL_UINT8(1u, parsed.invert_y);

    TEST_ASSERT_TRUE(kek_input_settings_read_entry(&parsed, "INPUT", "Invert_Y", "off"));
    TEST_ASSERT_EQUAL_UINT8(0u, parsed.invert_y);
    TEST_ASSERT_FALSE(kek_input_settings_write(NULL, &written));
    TEST_ASSERT_FALSE(kek_input_settings_write(&stream, NULL));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_happens_after_init);
    RUN_TEST(test_motion_accumulates_until_the_update_and_resets_after_it);
    RUN_TEST(test_motion_survives_a_set_scene);
    RUN_TEST(test_delta_accepts_null_pointers);
    RUN_TEST(test_motion_saturates_instead_of_wrapping);
    RUN_TEST(test_position_is_kept_and_clamped_to_the_frame);
    RUN_TEST(test_a_press_is_seen_by_one_update_and_the_hold_by_every_update);
    RUN_TEST(test_a_tap_within_one_frame_is_pressed_and_released_in_the_same_update);
    RUN_TEST(test_a_release_and_press_within_one_frame_reports_both_edges);
    RUN_TEST(test_repeated_downs_are_not_a_second_press);
    RUN_TEST(test_a_release_of_a_button_never_seen_down_is_not_an_edge);
    RUN_TEST(test_buttons_are_independent_and_unknown_ones_are_ignored);
    RUN_TEST(test_a_press_is_gone_by_render);
    RUN_TEST(test_a_requested_switch_does_not_hand_the_press_to_the_new_scene);
    RUN_TEST(test_set_scene_clears_pending_edges);
    RUN_TEST(test_wheel_sums_per_update_and_resets);
    RUN_TEST(test_capture_is_a_flag_the_game_sets_and_updates_do_not_touch);
    RUN_TEST(test_present_flag);
    RUN_TEST(test_null_engine_is_harmless);
    RUN_TEST(test_input_settings_defaults_and_sanitizing);
    RUN_TEST(test_input_config_round_trip);
    return UNITY_END();
}
