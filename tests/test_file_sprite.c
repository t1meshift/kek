/* The KSF loader, through the in-memory provider. Inputs are built here byte
   by byte from the layout in docs/formats.md; nothing is read from disk.

   Every refusal is also a leak check: a failed load must leave the texture
   pool with exactly the free handles it had and the arena with exactly the
   free bytes, the atlas it read and then refused included. */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_file_image.h"
#include "kek_file_model.h"
#include "kek_file_sprite.h"
#include "kek_model.h"
#include "kek_sprite.h"
#include "test_support.h"

#define KSF_HEADER_SIZE 16
#define KSF_SPRITE_SIZE 32
#define KSF_FRAME_SIZE 16
#define KSF_CLIP_SIZE 32
#define KSF_EVENT_SIZE 20

#define ATLAS_NAME "atlas.kif"
#define ATLAS_NAME_SIZE 10
#define ATLAS_SIDE 32

/* The good file: two sprites.
   "hero", upright, 17 frames: frame 0 is its one-view clip "idle"; "walk" is
   2 steps of 8 views, frames 1..16, whose views 5..7 mirror 3..1.
   "puff", facing, 3 frames: "puff" is 3 steps, one view, not looping, with an
   event "pop" on step 1. */
#define HERO_FRAMES 17
#define HERO_CLIPS 2
#define PUFF_FRAMES 3

#define S0 (KSF_HEADER_SIZE + ATLAS_NAME_SIZE)
#define F0 (S0 + KSF_SPRITE_SIZE)
#define C0 (F0 + HERO_FRAMES * KSF_FRAME_SIZE)
#define S1 (C0 + HERO_CLIPS * KSF_CLIP_SIZE)
#define F1 (S1 + KSF_SPRITE_SIZE)
#define C1 (F1 + PUFF_FRAMES * KSF_FRAME_SIZE)
#define E1 (C1 + KSF_CLIP_SIZE)
#define GOOD_SIZE (E1 + KSF_EVENT_SIZE)

static KEK_engine e;
static KEK_TestFile file;
static KEK_TestFile atlas_file;
static KEK_MemoryAsset assets[3];
static KEK_MemoryAssetProvider provider;
static KEK_SpriteSet set;
static int free_textures;
static size_t free_bytes;

static void put_name(const char* name) {
    char padded[16];
    memset(padded, 0, sizeof padded);
    strncpy(padded, name, sizeof padded - 1);
    kek_test_file_bytes(&file, padded, sizeof padded);
}

static void put_sprite(const char* name, float ppm, uint8_t flags, uint16_t frames, uint16_t clips, uint16_t events) {
    put_name(name);
    kek_test_file_f32(&file, ppm);
    kek_test_file_u8(&file, flags);
    kek_test_file_u8(&file, 0);
    kek_test_file_u16(&file, frames);
    kek_test_file_u16(&file, clips);
    kek_test_file_u16(&file, events);
    kek_test_file_fill(&file, 0, 4);
}

static void put_frame(uint16_t x, uint16_t y, uint16_t w, uint16_t h, int16_t px, int16_t py, uint8_t flags) {
    kek_test_file_u16(&file, x);
    kek_test_file_u16(&file, y);
    kek_test_file_u16(&file, w);
    kek_test_file_u16(&file, h);
    kek_test_file_u16(&file, (uint16_t)px);
    kek_test_file_u16(&file, (uint16_t)py);
    kek_test_file_u8(&file, flags);
    kek_test_file_fill(&file, 0, 3);
}

static void put_clip(const char* name, uint16_t first, uint16_t steps, float fps, uint8_t flags, uint8_t dirs,
                     uint16_t first_event, uint16_t events) {
    put_name(name);
    kek_test_file_u16(&file, first);
    kek_test_file_u16(&file, steps);
    kek_test_file_f32(&file, fps);
    kek_test_file_u8(&file, flags);
    kek_test_file_u8(&file, dirs);
    kek_test_file_u16(&file, first_event);
    kek_test_file_u16(&file, events);
    kek_test_file_u16(&file, 0);
}

static void put_event(const char* name, uint16_t frame) {
    put_name(name);
    kek_test_file_u16(&file, frame);
    kek_test_file_u16(&file, 0);
}

static void good_file(void) {
    kek_test_file_clear(&file);
    kek_test_file_bytes(&file, "KSPR", 4);
    kek_test_file_u16(&file, 1);
    kek_test_file_u16(&file, 2);
    kek_test_file_u16(&file, ATLAS_SIDE);
    kek_test_file_u16(&file, ATLAS_SIDE);
    kek_test_file_u8(&file, 255);
    kek_test_file_u8(&file, ATLAS_NAME_SIZE);
    kek_test_file_fill(&file, 0, 2);
    kek_test_file_bytes(&file, ATLAS_NAME, ATLAS_NAME_SIZE);
    TEST_ASSERT_EQUAL_size_t(S0, file.size);

    put_sprite("hero", 32.f, 0, HERO_FRAMES, HERO_CLIPS, 0);
    TEST_ASSERT_EQUAL_size_t(F0, file.size);
    /* Frame 0: 4x8 at the origin, pivot at the feet. Frames 1..16, step by
       step, view by view: 4x4 cells along the atlas, pivot at the middle of
       the bottom. */
    put_frame(0, 0, 4, 8, 2, 8, 0);
    for (int step = 0; step < 2; ++step) {
        for (int dir = 0; dir < 8; ++dir) {
            int mirrored = dir >= 5;
            int source = mirrored ? 8 - dir : dir;
            int cell = 1 + step * 5 + (source > 4 ? 4 : source);
            put_frame((uint16_t)(4 * (cell % 4)), (uint16_t)(8 + 4 * (cell / 4)), 4, 4, 2, 4,
                      (uint8_t)(mirrored ? KEK_FILESPRITE_MIRROR : 0));
        }
    }
    TEST_ASSERT_EQUAL_size_t(C0, file.size);
    put_clip("idle", 0, 1, 4.f, KEK_FILESPRITE_CLIP_LOOP, 1, 0, 0);
    put_clip("walk", 1, 2, 8.f, KEK_FILESPRITE_CLIP_LOOP, 8, 0, 0);
    TEST_ASSERT_EQUAL_size_t(S1, file.size);

    put_sprite("puff", 16.f, KEK_FILESPRITE_FACING, PUFF_FRAMES, 1, 1);
    put_frame(8, 0, 4, 4, 2, 2, 0);
    put_frame(12, 0, 4, 4, 2, 2, 0);
    put_frame(8, 4, 8, 4, 4, 2, 0);
    TEST_ASSERT_EQUAL_size_t(C1, file.size);
    put_clip("puff", 0, 3, 10.f, 0, 1, 0, 1);
    put_event("pop", 1);
    TEST_ASSERT_EQUAL_size_t(GOOD_SIZE, file.size);
}

/* A KIF of width x height, every pixel its row's number plus 1. */
static void put_kif(KEK_TestFile* f, uint16_t width, uint16_t height) {
    kek_test_file_clear(f);
    kek_test_file_bytes(f, "KIMG", 4);
    kek_test_file_u16(f, 1);
    kek_test_file_u16(f, width);
    kek_test_file_u16(f, height);
    kek_test_file_u8(f, 0);
    kek_test_file_fill(f, 0, 5);
    for (int y = 0; y < height; ++y) {
        kek_test_file_fill(f, (uint8_t)(1 + y), width);
    }
}

static void provide(size_t ksf_size, int with_atlas) {
    assets[0] = (KEK_MemoryAsset){"sprites.ksf", file.bytes, ksf_size};
    assets[1] = (KEK_MemoryAsset){"copy.ksf", file.bytes, ksf_size};
    assets[2] = (KEK_MemoryAsset){ATLAS_NAME, atlas_file.bytes, atlas_file.size};
    kek_asset_memory_init(&provider, assets, with_atlas ? 3 : 2);
}

void setUp(void) {
    kek_test_init(&e);
    e.assets = &provider.base;
    good_file();
    put_kif(&atlas_file, ATLAS_SIDE, ATLAS_SIDE);
    provide(file.size, 1);
    free_textures = kek_test_free_textures(&e);
    free_bytes = kek_arena_available(&e);
    memset(&set, 0xAB, sizeof set);
}

void tearDown(void) {
}

static KEK_FileSpriteError load(void) {
    return kek_file_sprite_load(&e, "sprites.ksf", &set);
}

static void assert_refused(KEK_FileSpriteError want) {
    KEK_FileSpriteError got = load();

    TEST_ASSERT_EQUAL_INT(want, got);
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, set.atlas);
    TEST_ASSERT_EQUAL_UINT16(0, set.sprites_count);
    TEST_ASSERT_EQUAL_UINT16(0, set.frames_count);
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_textures, kek_test_free_textures(&e), "a refused load kept a texture slot");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(free_bytes, kek_arena_available(&e), "a refused load kept arena memory");
}

static void patch_u8(size_t at, uint8_t v) {
    file.bytes[at] = v;
}

static void patch_u16(size_t at, uint16_t v) {
    kek_test_file_patch_u16(&file, at, v);
}

static void patch_f32(size_t at, float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    patch_u16(at, (uint16_t)(bits & 0xFFFFu));
    patch_u16(at + 2, (uint16_t)(bits >> 16));
}

/* ---- A good file ---- */

void test_a_good_file_loads_as_the_file_says(void) {
    const KEK_SpriteDef* hero;
    const KEK_SpriteDef* puff;

    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    TEST_ASSERT_EQUAL_UINT16(2, set.sprites_count);
    TEST_ASSERT_EQUAL_UINT16(HERO_FRAMES + PUFF_FRAMES, set.frames_count);
    TEST_ASSERT_EQUAL_UINT16(3, set.clips_count);
    TEST_ASSERT_EQUAL_UINT16(1, set.events_count);
    TEST_ASSERT_EQUAL_UINT16(ATLAS_SIDE, set.atlas_width);
    TEST_ASSERT_EQUAL_UINT16(ATLAS_SIDE, set.atlas_height);
    TEST_ASSERT_EQUAL_UINT8(255, set.transparent);
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, set.atlas));
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));

    TEST_ASSERT_EQUAL_INT(0, kek_sprite_set_find(&set, "hero"));
    TEST_ASSERT_EQUAL_INT(1, kek_sprite_set_find(&set, "puff"));
    TEST_ASSERT_EQUAL_INT(-1, kek_sprite_set_find(&set, "nobody"));
    hero = &set.sprites[0];
    puff = &set.sprites[1];
    TEST_ASSERT_EQUAL_STRING("hero", hero->name);
    TEST_ASSERT_EQUAL_FLOAT(32.f, hero->pixels_per_metre);
    TEST_ASSERT_EQUAL_UINT8(0, hero->flags);
    TEST_ASSERT_EQUAL_UINT16(0, hero->first_frame);
    TEST_ASSERT_EQUAL_UINT16(HERO_FRAMES, hero->frames_count);
    TEST_ASSERT_EQUAL_UINT16(0, hero->first_clip);
    TEST_ASSERT_EQUAL_UINT16(2, hero->clips_count);
    TEST_ASSERT_EQUAL_UINT8(KEK_SPRITE_DEF_FACING, puff->flags);
    TEST_ASSERT_EQUAL_UINT16(HERO_FRAMES, puff->first_frame);
    TEST_ASSERT_EQUAL_UINT16(2, puff->first_clip);
    TEST_ASSERT_EQUAL_UINT16(0, puff->first_event);
    TEST_ASSERT_EQUAL_UINT16(1, puff->events_count);

    /* A frame, with its mirror flag where the file put it. */
    TEST_ASSERT_EQUAL_UINT16(4, set.frames[0].w);
    TEST_ASSERT_EQUAL_UINT16(8, set.frames[0].h);
    TEST_ASSERT_EQUAL_INT16(2, set.frames[0].pivot_x);
    TEST_ASSERT_EQUAL_INT16(8, set.frames[0].pivot_y);
    TEST_ASSERT_EQUAL_UINT8(0, set.frames[1 + 3].flags);
    TEST_ASSERT_EQUAL_UINT8(KEK_SPRITE_FRAME_MIRROR, set.frames[1 + 5].flags);
    TEST_ASSERT_EQUAL_UINT16(set.frames[1 + 3].x, set.frames[1 + 5].x);
    TEST_ASSERT_EQUAL_UINT16(set.frames[1 + 3].y, set.frames[1 + 5].y);
    TEST_ASSERT_EQUAL_UINT16(8, set.frames[HERO_FRAMES].x);
    TEST_ASSERT_EQUAL_UINT16(8, set.frames[HERO_FRAMES + 2].w);

    /* The clips as the animation code plays them: a table per sprite. */
    TEST_ASSERT_EQUAL_STRING("walk", set.clips[1].name);
    TEST_ASSERT_EQUAL_UINT16(1, set.clips[1].first_frame);
    TEST_ASSERT_EQUAL_UINT16(2, set.clips[1].frames_count);
    TEST_ASSERT_EQUAL_FLOAT(8.f, set.clips[1].fps);
    TEST_ASSERT_EQUAL_UINT8(KEK_ANIM_CLIP_LOOP, set.clips[1].flags);
    TEST_ASSERT_EQUAL_UINT8(1, set.directions[0]);
    TEST_ASSERT_EQUAL_UINT8(8, set.directions[1]);
    TEST_ASSERT_EQUAL_UINT8(0, set.clips[2].flags);
    TEST_ASSERT_EQUAL_STRING("pop", set.events[0].name);
    TEST_ASSERT_EQUAL_UINT16(1, set.events[0].frame);
    {
        KEK_AnimTable table = kek_sprite_table(&set, 1);
        TEST_ASSERT_EQUAL_INT(0, kek_anim_table_find_clip(&table, "puff"));
        TEST_ASSERT_EQUAL_INT(-1, kek_anim_table_find_clip(&table, "walk"));
    }
}

/* The atlas is a KIF loaded by name: one texture however many name it. */
void test_the_atlas_is_shared_by_name(void) {
    KEK_SpriteSet other;
    KEK_TextureHandle direct;
    size_t after_first;

    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    after_first = kek_arena_available(&e);
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, kek_file_sprite_load(&e, "copy.ksf", &other));
    TEST_ASSERT_EQUAL_UINT32(set.atlas, other.atlas);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(after_first, kek_arena_available(&e), "a second set read the atlas again");
    direct = kek_file_image_load(&e, ATLAS_NAME);
    TEST_ASSERT_EQUAL_UINT32(set.atlas, direct);
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));
}

/* A model naming the same KIF holds the same texture as the set does, in
   whichever order they load. */
void test_a_model_and_a_set_naming_one_atlas_share_it(void) {
    static const KEK_FVec3 vertices[3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}};
    static KEK_TestFile kmf;
    KEK_MemoryAsset more[4];
    KEK_ModelHandle model;
    KEK_model* m;
    size_t after_model;

    kek_test_file_clear(&kmf);
    kek_test_file_bytes(&kmf, "KMDL", 4);
    kek_test_file_u16(&kmf, 1);
    kek_test_file_u16(&kmf, KEK_FILEMODEL_HAS_TEXTURE);
    kek_test_file_u16(&kmf, 3);
    kek_test_file_u16(&kmf, 1);
    kek_test_file_u16(&kmf, 0);
    kek_test_file_u16(&kmf, 3);
    kek_test_file_u16(&kmf, 0);
    kek_test_file_u8(&kmf, ATLAS_NAME_SIZE);
    kek_test_file_u8(&kmf, 0);
    kek_test_file_bytes(&kmf, ATLAS_NAME, ATLAS_NAME_SIZE);
    for (int i = 0; i < 3; ++i) {
        kek_test_file_f32(&kmf, vertices[i].x);
        kek_test_file_f32(&kmf, vertices[i].y);
        kek_test_file_f32(&kmf, vertices[i].z);
    }
    for (int i = 0; i < 3; ++i) {
        kek_test_file_f32(&kmf, (float)(i == 1));
        kek_test_file_f32(&kmf, (float)(i == 2));
    }
    for (int i = 0; i < 3; ++i) {
        kek_test_file_u16(&kmf, (uint16_t)i);
        kek_test_file_u16(&kmf, 0xFFFF);
        kek_test_file_u16(&kmf, (uint16_t)i);
    }
    more[0] = assets[0];
    more[1] = assets[1];
    more[2] = assets[2];
    more[3] = (KEK_MemoryAsset){"thing.kmf", kmf.bytes, kmf.size};
    kek_asset_memory_init(&provider, more, 4);

    model = kek_file_model_load(&e, "thing.kmf");
    m = kek_model_get(&e, model);
    TEST_ASSERT_NOT_NULL(m);
    after_model = kek_arena_available(&e);
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    TEST_ASSERT_EQUAL_UINT32(m->texture, set.atlas);
    TEST_ASSERT_EQUAL_size_t(after_model, kek_arena_available(&e));
}

/* A release to the mark before the load takes the atlas, and the set is
   left holding a handle that no longer resolves. */
void test_a_release_takes_the_atlas(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);

    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    kek_arena_release(&e, mark);
    TEST_ASSERT_NULL(kek_texture_get(&e, set.atlas));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    TEST_ASSERT_EQUAL_INT(free_textures, kek_test_free_textures(&e));
}

/* An atlas found, not loaded, by the set is not the set's to give back. */
void test_a_release_leaves_an_atlas_loaded_before_the_mark(void) {
    KEK_TextureHandle atlas = kek_file_image_load(&e, ATLAS_NAME);
    KEK_ArenaMark mark = kek_arena_mark(&e);

    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    TEST_ASSERT_EQUAL_UINT32(atlas, set.atlas);
    kek_arena_release(&e, mark);
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, set.atlas));
}

/* ---- Refusals ---- */

void test_no_file_no_provider_or_no_set_is_no_file(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_NO_FILE, kek_file_sprite_load(&e, "missing.ksf", &set));
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_NO_FILE, kek_file_sprite_load(&e, 0, &set));
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_NO_FILE, kek_file_sprite_load(0, "sprites.ksf", &set));
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_NO_FILE, kek_file_sprite_load(&e, "sprites.ksf", 0));
    e.assets = 0;
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_NO_FILE, load());
}

void test_a_file_that_ends_early_is_truncated_wherever_it_ends(void) {
    for (size_t size = 0; size < GOOD_SIZE; ++size) {
        provide(size, 1);
        assert_refused(KEK_FILESPRITE_TRUNCATED);
    }
}

void test_the_header_is_checked(void) {
    patch_u8(0, 'X');
    provide(file.size, 1);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(4, 2);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(6, 0);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(6, KEK_SPRITE_SPRITES_MAX + 1);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);
}

void test_an_atlas_that_is_not_a_power_of_two_is_refused(void) {
    patch_u16(8, 24);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(10, 2);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(8, 2048);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u16(10, 0);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);
}

void test_an_atlas_path_must_end_in_its_nul(void) {
    patch_u8(S0 - 1, 'x');
    assert_refused(KEK_FILESPRITE_BAD_HEADER);

    good_file();
    patch_u8(13, 1);
    assert_refused(KEK_FILESPRITE_BAD_HEADER);
}

void test_a_sprite_is_checked(void) {
    patch_u8(S0, 0);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    memset(file.bytes + S0, 'a', 16);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    memcpy(file.bytes + S1, "hero", 4);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    patch_f32(S0 + 16, 0.f);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    patch_f32(S0 + 16, -1.f);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    patch_f32(S0 + 16, NAN);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    patch_f32(S0 + 16, 5000.f);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);

    good_file();
    patch_u16(S0 + 22, 0);
    assert_refused(KEK_FILESPRITE_BAD_SPRITE);
}

void test_more_than_the_set_has_room_for_is_refused(void) {
    patch_u16(S0 + 22, KEK_SPRITE_FRAMES_MAX + 1);
    assert_refused(KEK_FILESPRITE_TOO_MANY);

    good_file();
    patch_u16(S0 + 24, KEK_SPRITE_CLIPS_MAX + 1);
    assert_refused(KEK_FILESPRITE_TOO_MANY);

    good_file();
    patch_u16(S0 + 26, KEK_SPRITE_EVENTS_MAX + 1);
    assert_refused(KEK_FILESPRITE_TOO_MANY);

    /* Together, across sprites: the second one is what does not fit. */
    good_file();
    patch_u16(S1 + 22, KEK_SPRITE_FRAMES_MAX - HERO_FRAMES + 1);
    assert_refused(KEK_FILESPRITE_TOO_MANY);
}

void test_a_frame_is_checked(void) {
    /* Off the 4-pixel grid, each of the four. */
    for (int field = 0; field < 4; ++field) {
        good_file();
        patch_u16(F0 + (size_t)field * 2, (uint16_t)(field < 2 ? 2 : 6));
        assert_refused(KEK_FILESPRITE_BAD_FRAME);
    }
    good_file();
    patch_u16(F0 + 4, 0);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    good_file();
    patch_u16(F0 + 6, 0);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    /* Past the atlas: by x + w, by y + h. */
    good_file();
    patch_u16(F0, ATLAS_SIDE);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    good_file();
    patch_u16(F0 + 2, ATLAS_SIDE - 4);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    /* A pivot outside its rectangle, every way. */
    good_file();
    patch_u16(F0 + 8, 5);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    good_file();
    patch_u16(F0 + 10, 9);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    good_file();
    patch_u16(F0 + 8, 0xFFFF);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);

    good_file();
    patch_u16(F0 + 10, 0xFFFF);
    assert_refused(KEK_FILESPRITE_BAD_FRAME);
}

/* The edges that are allowed: a pivot on the far edge, a frame touching the
   atlas's last row and column. */
void test_a_pivot_on_the_far_edge_and_a_frame_on_the_border_are_good(void) {
    patch_u16(F0 + 8, 4);
    patch_u16(F0 + 10, 8);
    patch_u16(F0, ATLAS_SIDE - 4);
    patch_u16(F0 + 2, ATLAS_SIDE - 8);
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
}

void test_a_clip_is_checked(void) {
    const size_t walk = C0 + KSF_CLIP_SIZE;

    memset(file.bytes + walk, 'w', 16);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_u16(walk + 18, 0);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    /* Views other than 1 or 8. */
    good_file();
    patch_u8(walk + 25, 4);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_u8(walk + 25, 0);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    /* Frames past the sprite's: by the first, and by steps times views. */
    good_file();
    patch_u16(walk + 16, 2);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_u16(walk + 18, 3);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_u16(C0 + 16, HERO_FRAMES);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    /* fps not in (0, 1000]. */
    good_file();
    patch_f32(walk + 20, 0.f);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_f32(walk + 20, 1000.5f);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_f32(walk + 20, NAN);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_f32(walk + 20, -4.f);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    /* Events past the sprite's. */
    good_file();
    patch_u16(walk + 28, 1);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);

    good_file();
    patch_u16(C1 + 26, 1);
    assert_refused(KEK_FILESPRITE_BAD_CLIP);
}

void test_the_last_frames_of_a_sprite_may_be_used_exactly(void) {
    /* walk covers 1 + 2 * 8 = 17: exactly the sprite's frames. */
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
    TEST_ASSERT_EQUAL_UINT16(2, set.clips[1].frames_count);
}

void test_an_event_is_checked(void) {
    memset(file.bytes + E1, 'e', 16);
    assert_refused(KEK_FILESPRITE_BAD_EVENT);

    /* On a step its clip does not have. */
    good_file();
    patch_u16(E1 + 16, 3);
    assert_refused(KEK_FILESPRITE_BAD_EVENT);
}

void test_the_atlas_must_load_and_be_the_size_the_file_was_laid_out_for(void) {
    provide(file.size, 0);
    assert_refused(KEK_FILESPRITE_NO_ATLAS);

    /* A file of that name that is not a KIF. */
    atlas_file.bytes[0] = 'X';
    provide(file.size, 1);
    assert_refused(KEK_FILESPRITE_NO_ATLAS);

    good_file();
    put_kif(&atlas_file, 8, 8);
    provide(file.size, 1);
    assert_refused(KEK_FILESPRITE_ATLAS_SIZE);

    put_kif(&atlas_file, ATLAS_SIDE, 16);
    provide(file.size, 1);
    assert_refused(KEK_FILESPRITE_ATLAS_SIZE);

    put_kif(&atlas_file, 64, 64);
    provide(file.size, 1);
    assert_refused(KEK_FILESPRITE_ATLAS_SIZE);

    /* The atlas, as the refusal found it, is not left loaded: the right
       size loads next. */
    put_kif(&atlas_file, ATLAS_SIDE, ATLAS_SIDE);
    provide(file.size, 1);
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_OK, load());
}

void test_a_wrong_sized_atlas_that_was_already_loaded_stays_loaded(void) {
    KEK_TextureHandle atlas;

    put_kif(&atlas_file, 8, 8);
    provide(file.size, 1);
    atlas = kek_file_image_load(&e, ATLAS_NAME);
    TEST_ASSERT_NOT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, atlas);
    TEST_ASSERT_EQUAL_INT(KEK_FILESPRITE_ATLAS_SIZE, load());
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, atlas));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_good_file_loads_as_the_file_says);
    RUN_TEST(test_the_atlas_is_shared_by_name);
    RUN_TEST(test_a_model_and_a_set_naming_one_atlas_share_it);
    RUN_TEST(test_a_release_takes_the_atlas);
    RUN_TEST(test_a_release_leaves_an_atlas_loaded_before_the_mark);
    RUN_TEST(test_no_file_no_provider_or_no_set_is_no_file);
    RUN_TEST(test_a_file_that_ends_early_is_truncated_wherever_it_ends);
    RUN_TEST(test_the_header_is_checked);
    RUN_TEST(test_an_atlas_that_is_not_a_power_of_two_is_refused);
    RUN_TEST(test_an_atlas_path_must_end_in_its_nul);
    RUN_TEST(test_a_sprite_is_checked);
    RUN_TEST(test_more_than_the_set_has_room_for_is_refused);
    RUN_TEST(test_a_frame_is_checked);
    RUN_TEST(test_a_pivot_on_the_far_edge_and_a_frame_on_the_border_are_good);
    RUN_TEST(test_a_clip_is_checked);
    RUN_TEST(test_the_last_frames_of_a_sprite_may_be_used_exactly);
    RUN_TEST(test_an_event_is_checked);
    RUN_TEST(test_the_atlas_must_load_and_be_the_size_the_file_was_laid_out_for);
    RUN_TEST(test_a_wrong_sized_atlas_that_was_already_loaded_stays_loaded);
    return UNITY_END();
}
