/* The KIF loader, through the in-memory provider. Inputs are built here from
   the layout in docs/formats.md; nothing is read from disk.

   Every rejection is also a leak check: a failed load must leave the texture
   pool with exactly the free handles it had before, and the arena with
   exactly the free bytes. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_file_image.h"
#include "kek_texture.h"
#include "test_support.h"

#define KIF_HEADER_SIZE 16
#define KIF_OFFSET_VERSION 4
#define KIF_OFFSET_WIDTH 6
#define KIF_OFFSET_HEIGHT 8
#define KIF_OFFSET_ENCODING 10

static KEK_engine e;
static KEK_TestFile file;
static KEK_MemoryAsset asset;
static KEK_MemoryAssetProvider provider;
static int free_textures;
static size_t free_bytes;

/* An engine with an arena of `arena` bytes, the asset provider attached, and
   the baseline every rejection is compared against. */
static void start(size_t arena) {
    kek_test_init_arena(&e, arena);
    e.assets = &provider.base;
    free_textures = kek_test_free_textures(&e);
    free_bytes = kek_arena_available(&e);
}

void setUp(void) {
    kek_test_file_clear(&file);
    asset.path = "image.kif";
    asset.bytes = file.bytes;
    asset.size = 0;
    kek_asset_memory_init(&provider, &asset, 1);
    start(KEK_TEST_ARENA);
}

void tearDown(void) {
}

static void header(uint16_t width, uint16_t height, uint8_t encoding) {
    kek_test_file_bytes(&file, "KIMG", 4);
    kek_test_file_u16(&file, 1);
    kek_test_file_u16(&file, width);
    kek_test_file_u16(&file, height);
    kek_test_file_u8(&file, encoding);
    kek_test_file_fill(&file, 0, 5);
    TEST_ASSERT_EQUAL_size_t(KIF_HEADER_SIZE, file.size);
}

static const uint8_t RAW_PIXELS[4 * 3] = {
    1, 2, 3, 4,
    5, 6, 7, 8,
    9, 10, 11, 12
};

static void raw_image(void) {
    header(4, 3, 0);
    kek_test_file_bytes(&file, RAW_PIXELS, sizeof(RAW_PIXELS));
}

/* 3x3 in four runs, two of which cross from one row into the next — the
   format allows that, and a decoder that stopped runs at row ends would
   produce a different picture. */
static const uint8_t RLE_PIXELS[3 * 3] = {
    7, 7, 9,
    9, 9, 9,
    9, 4, 5
};

static void rle_image(void) {
    header(3, 3, 1);
    kek_test_file_u8(&file, 2); kek_test_file_u8(&file, 7);
    kek_test_file_u8(&file, 5); kek_test_file_u8(&file, 9);
    kek_test_file_u8(&file, 1); kek_test_file_u8(&file, 4);
    kek_test_file_u8(&file, 1); kek_test_file_u8(&file, 5);
}

/* Serves the first `size` bytes of the file. */
static KEK_TextureHandle load_prefix(size_t size) {
    asset.size = size;
    return kek_file_image_load(&e, "image.kif");
}

static KEK_TextureHandle load(void) {
    return load_prefix(file.size);
}

static void assert_rejected_cleanly(KEK_TextureHandle handle) {
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, handle);
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_textures, kek_test_free_textures(&e), "a failed load kept a texture slot");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(free_bytes, kek_arena_available(&e), "a failed load kept arena memory");
}

static void assert_texture(KEK_TextureHandle handle, uint16_t width, uint16_t height, const uint8_t* pixels) {
    KEK_texture* texture = kek_texture_get(&e, handle);

    TEST_ASSERT_NOT_NULL(texture);
    TEST_ASSERT_EQUAL_UINT16(width, texture->width);
    TEST_ASSERT_EQUAL_UINT16(height, texture->height);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pixels, texture->data, (size_t)width * height);
}

void test_a_raw_image_round_trips(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);
    KEK_TextureHandle handle;

    raw_image();
    handle = load();
    assert_texture(handle, 4, 3, RAW_PIXELS);
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));

    kek_arena_release(&e, mark);
    TEST_ASSERT_NULL(kek_texture_get(&e, handle));
    TEST_ASSERT_EQUAL_INT(free_textures, kek_test_free_textures(&e));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

/* The second load finds the first by its path: the same handle, nothing read
   and nothing allocated. */
void test_the_same_path_loaded_twice_is_one_texture(void) {
    KEK_TextureHandle first;
    size_t after_first;

    raw_image();
    first = load();
    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, first);
    after_first = kek_arena_available(&e);

    /* Not even opened: a provider that has lost the file still finds it. */
    asset.size = 0;
    TEST_ASSERT_EQUAL_UINT32(first, kek_file_image_load(&e, "image.kif"));
    TEST_ASSERT_EQUAL_size_t(after_first, kek_arena_available(&e));
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));
}

/* Byte for byte: another spelling of the same file is another texture. */
void test_another_path_is_another_texture(void) {
    static KEK_MemoryAsset two[2];
    KEK_TextureHandle a;
    KEK_TextureHandle b;

    raw_image();
    two[0] = (KEK_MemoryAsset){ "image.kif", file.bytes, file.size };
    two[1] = (KEK_MemoryAsset){ "./image.kif", file.bytes, file.size };
    kek_asset_memory_init(&provider, two, 2);
    a = kek_file_image_load(&e, "image.kif");
    b = kek_file_image_load(&e, "./image.kif");
    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, a);
    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, b);
    TEST_ASSERT_NOT_EQUAL(a, b);
    TEST_ASSERT_EQUAL_INT(free_textures - 2, kek_test_free_textures(&e));
}

/* Whoever else loaded the path holds the handle too, so destroying it by
   handle would pull it out from under them. */
void test_a_texture_loaded_by_name_is_not_destroyed_by_handle(void) {
    KEK_TextureHandle handle;
    size_t after;

    raw_image();
    handle = load();
    after = kek_arena_available(&e);
    kek_texture_destroy(&e, handle);
    assert_texture(handle, 4, 3, RAW_PIXELS);
    TEST_ASSERT_EQUAL_size_t(after, kek_arena_available(&e));
    TEST_ASSERT_EQUAL_UINT32(handle, load());
}

/* A release to a mark below the texture takes it, name and all: the next
   load reads the file again into a new texture. */
void test_a_release_below_a_loaded_texture_takes_it(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);
    KEK_TextureHandle first;
    KEK_TextureHandle second;

    raw_image();
    first = load();
    kek_arena_release(&e, mark);
    TEST_ASSERT_NULL(kek_texture_get(&e, first));

    second = load();
    TEST_ASSERT_NOT_EQUAL(first, second);
    assert_texture(second, 4, 3, RAW_PIXELS);
    TEST_ASSERT_NULL(kek_texture_get(&e, first));
}

/* Found after a mark, loaded before it: the release leaves it, the way a
   level's release leaves a texture a global model brought in. */
void test_a_texture_loaded_before_a_mark_survives_a_release_to_it(void) {
    KEK_TextureHandle before;
    KEK_ArenaMark mark;
    size_t at_mark;

    raw_image();
    before = load();
    mark = kek_arena_mark(&e);
    at_mark = kek_arena_available(&e);
    TEST_ASSERT_EQUAL_UINT32(before, load());
    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, kek_texture_create(&e, 8, 8));

    kek_arena_release(&e, mark);
    assert_texture(before, 4, 3, RAW_PIXELS);
    TEST_ASSERT_EQUAL_size_t(at_mark, kek_arena_available(&e));
    TEST_ASSERT_EQUAL_UINT32(before, load());
}

/* A failed load leaves no name behind for the next one to find. */
void test_a_failed_load_is_not_found_by_the_next(void) {
    raw_image();
    assert_rejected_cleanly(load_prefix(file.size - 1));
    assert_texture(load(), 4, 3, RAW_PIXELS);
}

/* Textures made by hand have no name, and destroy as they always did. */
void test_an_unnamed_texture_is_destroyed_by_handle(void) {
    KEK_TextureHandle handle = kek_texture_create(&e, 4, 3);

    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, handle));
    kek_texture_destroy(&e, handle);
    TEST_ASSERT_NULL(kek_texture_get(&e, handle));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

void test_an_rle_image_round_trips_with_runs_across_rows(void) {
    rle_image();
    assert_texture(load(), 3, 3, RLE_PIXELS);
}

/* The largest a texture used to be allowed, before the arena. */
void test_a_256_by_256_image_loads(void) {
    header(256, 256, 0);
    kek_test_file_fill(&file, 42, KEK_TEST_IMAGE_PIXELS_MAX);

    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, load());
}

void test_every_truncation_of_a_raw_image_is_rejected(void) {
    size_t size;

    raw_image();
    for (size = 0; size < file.size; ++size) {
        assert_rejected_cleanly(load_prefix(size));
    }
}

void test_every_truncation_of_an_rle_image_is_rejected(void) {
    size_t size;

    rle_image();
    for (size = 0; size < file.size; ++size) {
        assert_rejected_cleanly(load_prefix(size));
    }
}

void test_a_bad_magic_is_rejected(void) {
    size_t i;

    for (i = 0; i < 4; ++i) {
        kek_test_file_clear(&file);
        raw_image();
        file.bytes[i] ^= 0x20;
        assert_rejected_cleanly(load());
    }

    kek_test_file_clear(&file);
    raw_image();
    memcpy(file.bytes, "KMDL", 4);
    assert_rejected_cleanly(load());
}

void test_a_version_other_than_one_is_rejected(void) {
    const uint16_t versions[] = { 0, 2, 0x0100, 0xFFFF };
    size_t i;

    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        kek_test_file_clear(&file);
        raw_image();
        kek_test_file_patch_u16(&file, KIF_OFFSET_VERSION, versions[i]);
        assert_rejected_cleanly(load());
    }
}

void test_a_zero_dimension_is_rejected(void) {
    raw_image();
    kek_test_file_patch_u16(&file, KIF_OFFSET_WIDTH, 0);
    assert_rejected_cleanly(load());

    kek_test_file_clear(&file);
    raw_image();
    kek_test_file_patch_u16(&file, KIF_OFFSET_HEIGHT, 0);
    assert_rejected_cleanly(load());
}

/* The same whole file loads with room for it and is refused without, so only
   the arena can be what refuses it. */
void test_an_image_larger_than_the_arena_is_rejected(void) {
    header(64, 64, 0);
    kek_test_file_fill(&file, 42, (size_t)64 * 64);
    TEST_ASSERT_NOT_EQUAL(KEK_TEXTURE_HANDLE_INVALID, load());

    start(1024);
    TEST_ASSERT_LESS_THAN_size_t((size_t)64 * 64, kek_arena_available(&e));
    assert_rejected_cleanly(load());
}

void test_an_unknown_encoding_is_rejected(void) {
    raw_image();
    file.bytes[KIF_OFFSET_ENCODING] = 2;
    assert_rejected_cleanly(load());

    file.bytes[KIF_OFFSET_ENCODING] = 0xFF;
    assert_rejected_cleanly(load());
}

void test_an_rle_run_of_zero_is_rejected(void) {
    header(2, 2, 1);
    kek_test_file_u8(&file, 2); kek_test_file_u8(&file, 1);
    kek_test_file_u8(&file, 0); kek_test_file_u8(&file, 1);
    kek_test_file_u8(&file, 2); kek_test_file_u8(&file, 1);
    assert_rejected_cleanly(load());
}

/* Refused rather than truncated: a run that would carry the image past
   width * height would write past the pixels the header promised. */
void test_an_rle_run_past_the_last_pixel_is_rejected(void) {
    header(2, 2, 1);
    kek_test_file_u8(&file, 3); kek_test_file_u8(&file, 1);
    kek_test_file_u8(&file, 2); kek_test_file_u8(&file, 1);
    assert_rejected_cleanly(load());
}

void test_a_missing_file_is_rejected(void) {
    raw_image();
    asset.size = file.size;
    assert_rejected_cleanly(kek_file_image_load(&e, "other.kif"));
}

void test_null_arguments_are_rejected(void) {
    raw_image();
    asset.size = file.size;
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, kek_file_image_load(0, "image.kif"));
    assert_rejected_cleanly(kek_file_image_load(&e, 0));

    e.assets = 0;
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, kek_file_image_load(&e, "image.kif"));
}

void test_a_full_texture_pool_is_a_clean_failure(void) {
    raw_image();
    while (kek_texture_create(&e, 1, 1) != KEK_TEXTURE_HANDLE_INVALID) {
    }
    free_textures = 0;
    free_bytes = kek_arena_available(&e);
    assert_rejected_cleanly(load());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_raw_image_round_trips);
    RUN_TEST(test_the_same_path_loaded_twice_is_one_texture);
    RUN_TEST(test_another_path_is_another_texture);
    RUN_TEST(test_a_texture_loaded_by_name_is_not_destroyed_by_handle);
    RUN_TEST(test_a_release_below_a_loaded_texture_takes_it);
    RUN_TEST(test_a_texture_loaded_before_a_mark_survives_a_release_to_it);
    RUN_TEST(test_a_failed_load_is_not_found_by_the_next);
    RUN_TEST(test_an_unnamed_texture_is_destroyed_by_handle);
    RUN_TEST(test_an_rle_image_round_trips_with_runs_across_rows);
    RUN_TEST(test_a_256_by_256_image_loads);
    RUN_TEST(test_every_truncation_of_a_raw_image_is_rejected);
    RUN_TEST(test_every_truncation_of_an_rle_image_is_rejected);
    RUN_TEST(test_a_bad_magic_is_rejected);
    RUN_TEST(test_a_version_other_than_one_is_rejected);
    RUN_TEST(test_a_zero_dimension_is_rejected);
    RUN_TEST(test_an_image_larger_than_the_arena_is_rejected);
    RUN_TEST(test_an_unknown_encoding_is_rejected);
    RUN_TEST(test_an_rle_run_of_zero_is_rejected);
    RUN_TEST(test_an_rle_run_past_the_last_pixel_is_rejected);
    RUN_TEST(test_a_missing_file_is_rejected);
    RUN_TEST(test_null_arguments_are_rejected);
    RUN_TEST(test_a_full_texture_pool_is_a_clean_failure);
    return UNITY_END();
}
