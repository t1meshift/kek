#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_asset_memory.h"
#include "kek_brush.h"
#include "kek_cfg.h"
#include "kek_level.h"
#include "kek_model.h"
#include "kek_settings.h"
#include "kek_sprite.h"
#include "kek_texture.h"
#include "test_support.h"

static KEK_engine e;
static KEK_Level level;

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
}

void tearDown(void) {
}

static void cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    KEK_GraphicsSettings* s = (KEK_GraphicsSettings*)ctx;
    (void)kek_graphics_settings_read_entry(s, section, key, value);
}

static KEK_model* flat_square(uint8_t color, uint8_t shade_byte, int with_shades) {
    static const KEK_FVec3 corners[4] = {
        { -1.f, -1.f, 0.f }, { -1.f, 1.f, 0.f }, { 1.f, 1.f, 0.f }, { 1.f, -1.f, 0.f }
    };
    unsigned flags = KEK_MODEL_FACE_COLORS | (with_shades ? KEK_MODEL_VERTEX_SHADE : 0u);
    KEK_model* m = kek_model_get(&e, kek_model_create(&e, 4, 2, 0, flags));
    TEST_ASSERT_NOT_NULL(m);
    kek_model_quantise(m, corners);
    m->faces[0] = (KEK_model_face){ 0, 1, 2 };
    m->faces[1] = (KEK_model_face){ 0, 2, 3 };
    m->face_colors[0] = m->face_colors[1] = color;
    if (with_shades) {
        m->shades[0] = m->shades[1] = m->shades[2] = m->shades[3] = shade_byte;
    }
    return m;
}

static void init_solid_sprite(KEK_SpriteSet* set, KEK_Sprite* spr, uint8_t color, uint8_t flags) {
    KEK_TextureHandle tex_h = kek_texture_create(&e, 8, 8);
    KEK_texture* tex = kek_texture_get(&e, tex_h);

    TEST_ASSERT_NOT_NULL(tex);
    memset(tex->data, color, 64);

    memset(set, 0, sizeof(*set));
    set->atlas = tex_h;
    set->atlas_width = 8;
    set->atlas_height = 8;
    set->transparent = 0;
    set->sprites_count = 1;
    set->frames_count = 1;
    strcpy(set->sprites[0].name, "box");
    set->sprites[0].pixels_per_metre = 8.f;
    set->sprites[0].flags = KEK_SPRITE_DEF_FACING;
    set->sprites[0].first_frame = 0;
    set->sprites[0].frames_count = 1;
    set->frames[0].x = 0;
    set->frames[0].y = 0;
    set->frames[0].w = 8;
    set->frames[0].h = 8;
    set->frames[0].pivot_x = 4;
    set->frames[0].pivot_y = 4;

    kek_sprite_init(spr, set, 0, (KEK_FVec3){ 0.f, 0.f, 3.f });
    spr->flags = flags;
}

static void build_sky_room(void) {
    static KEK_Brush brushes[5];
    KEK_LevelRoomDesc room;
    KEK_LevelDesc desc;

    brushes[0] = (KEK_Brush){ { { -8.f, -0.5f, -8.f }, { 8.f, 0.f, 8.f } }, 20, KEK_BRUSH_POS_Y };
    brushes[1] = (KEK_Brush){ { { -8.5f, 0.f, -8.f }, { -8.f, 4.f, 8.f } }, 7, 0 };
    brushes[2] = (KEK_Brush){ { { 8.f, 0.f, -8.f }, { 8.5f, 4.f, 8.f } }, 7, 0 };
    brushes[3] = (KEK_Brush){ { { -8.5f, 0.f, -8.5f }, { 8.5f, 4.f, -8.f } }, 7, 0 };
    brushes[4] = (KEK_Brush){ { { -8.5f, 0.f, 8.f }, { 8.5f, 4.f, 8.5f } }, 7, 0 };

    memset(&room, 0, sizeof(room));
    room.models[0].brushes = brushes;
    room.models[0].count = 5;
    room.models[0].texture = KEK_TEXTURE_HANDLE_INVALID;
    room.volume[0] = (KEK_AABB){ { -8.f, 0.f, -8.f }, { 8.f, 4.f, 8.f } };
    room.volume_count = 1;
    room.sky = 1;

    memset(&desc, 0, sizeof(desc));
    desc.rooms = &room;
    desc.rooms_count = 1;
    desc.spawn = (KEK_FVec3){ 0.f, 0.f, -6.f };
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_build(&e, &level, &desc));
}

static void test_defaults_sanitization_and_quit(void) {
    KEK_GraphicsSettings def = kek_graphics_settings_default();
    KEK_GraphicsSettings got = kek_get_graphics_settings(&e);
    KEK_GraphicsSettings bad;

    TEST_ASSERT_NULL(e.storage);
    TEST_ASSERT_EQUAL_UINT8(KEK_LIGHT_STATIC, def.lighting);
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_SETTING_FULL, def.fog);
    TEST_ASSERT_EQUAL_UINT8(1u, def.sky);
    TEST_ASSERT_EQUAL_UINT8(1u, def.sprite_translucency);
    TEST_ASSERT_EQUAL_MEMORY(&def, &got, sizeof(def));

    bad.lighting = 99;
    bad.fog = 77;
    bad.sky = 42;
    bad.sprite_translucency = 5;
    kek_set_graphics_settings(&e, &bad);
    got = kek_get_graphics_settings(&e);
    TEST_ASSERT_EQUAL_UINT8(KEK_LIGHT_STATIC, got.lighting);
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_SETTING_FULL, got.fog);
    TEST_ASSERT_EQUAL_UINT8(1u, got.sky);
    TEST_ASSERT_EQUAL_UINT8(1u, got.sprite_translucency);

    bad.lighting = KEK_LIGHT_OFF;
    bad.fog = KEK_FOG_SETTING_COLOR;
    bad.sky = 0;
    bad.sprite_translucency = 0;
    kek_set_graphics_settings(&e, &bad);
    got = kek_get_graphics_settings(&e);
    TEST_ASSERT_EQUAL_UINT8(KEK_LIGHT_OFF, got.lighting);
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_SETTING_COLOR, got.fog);
    TEST_ASSERT_EQUAL_UINT8(0u, got.sky);
    TEST_ASSERT_EQUAL_UINT8(0u, got.sprite_translucency);

    /* NULL restores defaults */
    kek_set_graphics_settings(&e, 0);
    got = kek_get_graphics_settings(&e);
    TEST_ASSERT_EQUAL_MEMORY(&def, &got, sizeof(def));

    TEST_ASSERT_FALSE(kek_quit_requested(&e));
    TEST_ASSERT_FALSE(kek_quit_requested(0));
    kek_request_quit(0);
    kek_request_quit(&e);
    TEST_ASSERT_TRUE(kek_quit_requested(&e));
}

static void test_video_config_round_trip(void) {
    unsigned char buf[256];
    KEK_MemoryFile file;
    KEK_MemoryAssetProvider prov;
    KEK_AssetStream stream;
    KEK_GraphicsSettings written, parsed;

    memset(&file, 0, sizeof(file));
    file.bytes = buf;
    file.capacity = sizeof(buf);
    kek_asset_memory_init(&prov, 0, 0);
    kek_asset_memory_set_files(&prov, &file, 1);

    written.lighting = KEK_LIGHT_OFF;
    written.fog = KEK_FOG_SETTING_COLOR;
    written.sky = 0;
    written.sprite_translucency = 0;

    TEST_ASSERT_TRUE(kek_asset_open_write(&prov.base, "kek.cfg", &stream));
    TEST_ASSERT_TRUE(kek_graphics_settings_write(&stream, &written));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);

    parsed = kek_graphics_settings_default();
    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "kek.cfg", cfg_cb_, &parsed));
    TEST_ASSERT_EQUAL_MEMORY(&written, &parsed, sizeof(written));

    /* Unknown sections/keys and invalid values are ignored */
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "audio", "lighting", "static"));
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "video", "unknown", "1"));
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "video", "lighting", "bogus"));
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "video", "fog", "bogus"));
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "video", "sky", "maybe"));
    TEST_ASSERT_FALSE(kek_graphics_settings_read_entry(&parsed, "video", "sprite_translucency", "2"));
    TEST_ASSERT_EQUAL_MEMORY(&written, &parsed, sizeof(written));
}

static void test_lighting_off_acts_like_fullbright(void) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    KEK_model* m = flat_square(15, 0, 1);
    KEK_GraphicsSettings g = kek_graphics_settings_default();
    KEK_SpriteSet set;
    KEK_Sprite spr;
    int painted;

    kek_3d_set_light(&e, (KEK_FVec3){ 0.f, 0.f, 0.f }, 0.f);
    kek_3d_set_light_brightness(&e, 0.f);

    g.lighting = KEK_LIGHT_OFF;
    kek_set_graphics_settings(&e, &g);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 3.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    painted = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(painted > 1000);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 15));

    init_solid_sprite(&set, &spr, 14, 0);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_sprite_draw(&e, &spr, 1);
    painted = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(painted > 10);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 14));
}

static void test_fog_off_preserves_fog_range(void) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    KEK_model* m = flat_square(15, 255, 1);
    KEK_GraphicsSettings g = kek_graphics_settings_default();
    KEK_SpriteSet set;
    KEK_Sprite spr;
    int painted;

    kek_3d_set_fog(&e, 1.f, 5.f);
    kek_3d_set_fog_color(&e, 42);
    kek_3d_set_fog_mode(&e, KEK_FOG_COLOR);

    /* With fog FULL, z=10 is fully fogged to 42 */
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 10.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    painted = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(painted > 100);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 42));

    /* With fog OFF, fog_start/fog_end stay intact and model draws un-fogged */
    g.fog = KEK_FOG_SETTING_OFF;
    kek_set_graphics_settings(&e, &g);
    TEST_ASSERT_EQUAL_FLOAT(1.f, e.light.fog_start);
    TEST_ASSERT_EQUAL_FLOAT(5.f, e.light.fog_end);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 10.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 42));
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 15));

    /* Sprite past fog_end is drawn when fog=OFF */
    init_solid_sprite(&set, &spr, 14, 0);
    spr.position.z = 10.f;
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_sprite_draw(&e, &spr, 1);
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, 14) > 0);
}

static void test_fog_color_and_sky_off_override_dissolve(void) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    KEK_model* m = flat_square(15, 255, 1);
    KEK_GraphicsSettings g = kek_graphics_settings_default();
    KEK_TextureHandle sky_tex = kek_texture_create(&e, 16, 16);
    KEK_Sky sky;

    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, sky_tex));
    memset(kek_texture_get(&e, sky_tex)->data, 77, 256);
    for (int i = 0; i < KEK_SKY_FACES; ++i) {
        sky.faces[i] = sky_tex;
    }

    build_sky_room();
    kek_3d_set_fog(&e, 1.f, 5.f);
    kek_3d_set_fog_color(&e, 42);

    /* Default: open room picks DISSOLVE and sky draws */
    TEST_ASSERT_TRUE(kek_level_fog_room(&e, &level, 0));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_DISSOLVE, e.light.fog_mode);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 10.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_3d_draw_sky(&e, &sky);
    TEST_ASSERT_EQUAL_INT((int)(e.w * e.h), kek_test_frame_count(&e, 77));

    /* fog = COLOR: open room uses KEK_FOG_COLOR */
    g.fog = KEK_FOG_SETTING_COLOR;
    kek_set_graphics_settings(&e, &g);
    TEST_ASSERT_TRUE(kek_level_fog_room(&e, &level, 0));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 10.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, 42) > 100);

    /* sky = OFF with fog = FULL: sky skips AND open room falls back to COLOR fog */
    g.fog = KEK_FOG_SETTING_FULL;
    g.sky = 0;
    kek_set_graphics_settings(&e, &g);
    TEST_ASSERT_TRUE(kek_level_fog_room(&e, &level, 0));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_sky(&e, &sky);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){ { 0.f, 0.f, 10.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, 42) > 100);
}

static void test_sprite_translucency_off_draws_opaque_with_depth(void) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    KEK_GraphicsSettings g = kek_graphics_settings_default();
    KEK_SpriteSet set;
    KEK_Sprite spr;
    KEK_model* bg = flat_square(12, 255, 1);
    int dithered_pixels;
    int opaque_pixels;

    init_solid_sprite(&set, &spr, 14, KEK_SPRITE_DITHER_50);
    spr.scale = 4.f;

    /* Translucent ON: checkerboard (~half pixels) and depth stays 0 behind it */
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_sprite_draw(&e, &spr, 1);
    dithered_pixels = kek_test_frame_count(&e, 14);
    TEST_ASSERT_TRUE(dithered_pixels > 20);
    TEST_ASSERT_EQUAL_UINT16(0, e.db[(size_t)(e.h / 2) * e.w + (e.w / 2)]);

    /* Translucent OFF: opaque pixels (~2x dithered) and writes depth, occluding bg */
    g.sprite_translucency = 0;
    kek_set_graphics_settings(&e, &g);

    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_sprite_draw(&e, &spr, 1);
    opaque_pixels = kek_test_frame_count(&e, 14);
    TEST_ASSERT_TRUE(opaque_pixels > dithered_pixels);
    TEST_ASSERT_TRUE(e.db[(size_t)(e.h / 2) * e.w + (e.w / 2)] > 0);

    /* Draw background square further away: sprite must remain intact */
    kek_3d_draw_model(&e, bg, (KEK_Transform3D){ { 0.f, 0.f, 6.f }, { 0.f, 0.f, 0.f }, { 1.f, 1.f, 1.f } });
    TEST_ASSERT_EQUAL_INT(opaque_pixels, kek_test_frame_count(&e, 14));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_sanitization_and_quit);
    RUN_TEST(test_video_config_round_trip);
    RUN_TEST(test_lighting_off_acts_like_fullbright);
    RUN_TEST(test_fog_off_preserves_fog_range);
    RUN_TEST(test_fog_color_and_sky_off_override_dissolve);
    RUN_TEST(test_sprite_translucency_off_draws_opaque_with_depth);
    return UNITY_END();
}
