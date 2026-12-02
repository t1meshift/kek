/* The KPF (KPAL) palette loader, through the in-memory provider. Inputs are
   built here byte by byte from docs/formats.md; every rejection verifies that
   caller buffers and engine palette/shading state remain untouched. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_config.h"
#include "kek_file_palette.h"
#include "kek_palette.h"
#include "test_support.h"

#define KPF_HEADER_SIZE 12u
#define KPF_PALETTE_SIZE 768u
#define KPF_OFFSET_VERSION 4u
#define KPF_OFFSET_SHADING_LEVELS 6u
#define KPF_OFFSET_BODY 12u

static KEK_engine e;
static KEK_TestFile file;
static KEK_MemoryAsset asset;
static KEK_MemoryAssetProvider provider;

void setUp(void) {
    kek_test_init(&e);
    kek_test_file_clear(&file);
    asset.path = "palette.kpf";
    asset.bytes = file.bytes;
    asset.size = 0;
    kek_asset_memory_init(&provider, &asset, 1);
    e.assets = &provider.base;
}

void tearDown(void) {
}

static void kpf_header(uint16_t shading_levels) {
    kek_test_file_bytes(&file, "KPAL", 4);
    kek_test_file_u16(&file, 1u);
    kek_test_file_u16(&file, shading_levels);
    kek_test_file_u16(&file, 0u);
    kek_test_file_u16(&file, 0u);
    TEST_ASSERT_EQUAL_size_t(KPF_HEADER_SIZE, file.size);
}

static void build_test_palette(KEK_palette_item out[256]) {
    for (unsigned i = 0; i < 256u; ++i) {
        out[i].r = (uint8_t)((i * 3u) & 63u);
        out[i].g = (uint8_t)((63u - (i & 63u)) & 63u);
        out[i].b = (uint8_t)((i >> 2u) & 63u);
    }
}

static void write_palette_body(const KEK_palette_item pal[256]) {
    for (int i = 0; i < 256; ++i) {
        kek_test_file_u8(&file, pal[i].r);
        kek_test_file_u8(&file, pal[i].g);
        kek_test_file_u8(&file, pal[i].b);
    }
}

static void write_custom_shading(uint16_t levels) {
    for (uint16_t lvl = 0; lvl < levels; ++lvl) {
        for (int i = 0; i < 256; ++i) {
            kek_test_file_u8(&file, (uint8_t)((i + lvl * 17u) & 255u));
        }
    }
}

static int load_prefix(size_t size) {
    asset.size = size;
    return kek_file_palette_load(&e, "palette.kpf");
}

static int load_full(void) {
    return load_prefix(file.size);
}

static void assert_load_rejected_cleanly(size_t prefix_size) {
    KEK_palette_item before_pal[256];
    uint8_t before_shade[256u * KEK_PALETTE_SHADING_LEVELS];

    memcpy(before_pal, e.palette, sizeof(before_pal));
    memcpy(before_shade, e.shading_palette, sizeof(before_shade));

    TEST_ASSERT_EQUAL_INT(0, load_prefix(prefix_size));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(before_pal, e.palette, sizeof(before_pal));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(before_shade, e.shading_palette, sizeof(before_shade));
}

static void assert_read_rejected_cleanly(size_t prefix_size) {
    KEK_palette_item out_pal[256];
    KEK_palette_item expected_pal[256];
    uint8_t out_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 42;

    memset(out_pal, 0xAA, sizeof(out_pal));
    memset(expected_pal, 0xAA, sizeof(expected_pal));
    memset(out_shade, 0x55, sizeof(out_shade));
    asset.size = prefix_size;

    TEST_ASSERT_EQUAL_INT(
        0, kek_file_palette_read(&provider.base, "palette.kpf", out_pal, out_shade,
                                 (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_pal, out_pal, sizeof(expected_pal));
    for (size_t i = 0; i < sizeof(out_shade); ++i) {
        TEST_ASSERT_EQUAL_HEX8(0x55, out_shade[i]);
    }
    TEST_ASSERT_EQUAL_INT(42, has_shading);
}

void test_round_trip_without_shading_computes_engine_shading(void) {
    KEK_palette_item pal[256];
    uint8_t expected_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    KEK_palette_item read_pal[256];
    uint8_t read_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 1;

    build_test_palette(pal);
    kek_palette_calculate_shading(expected_shade, pal);

    kpf_header(0u);
    write_palette_body(pal);
    asset.size = file.size;

    memset(read_shade, 0x77, sizeof(read_shade));
    TEST_ASSERT_EQUAL_INT(
        1, kek_file_palette_read(&provider.base, "palette.kpf", read_pal, read_shade,
                                 (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, has_shading);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, read_pal, sizeof(pal));

    TEST_ASSERT_EQUAL_UINT32(1u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_INT(1, load_full());
    TEST_ASSERT_EQUAL_UINT32(2u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, e.palette, sizeof(pal));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_shade, e.shading_palette, sizeof(expected_shade));
}

void test_round_trip_with_embedded_shading_uses_stored_table_verbatim(void) {
    KEK_palette_item pal[256];
    uint8_t expected_custom[256u * KEK_PALETTE_SHADING_LEVELS];
    uint8_t computed[256u * KEK_PALETTE_SHADING_LEVELS];

    build_test_palette(pal);
    for (uint16_t lvl = 0; lvl < KEK_PALETTE_SHADING_LEVELS; ++lvl) {
        for (int i = 0; i < 256; ++i) {
            expected_custom[(size_t)lvl * 256u + (size_t)i] = (uint8_t)((i + lvl * 17u) & 255u);
        }
    }
    kek_palette_calculate_shading(computed, pal);
    /* Sanity check: custom table actually differs from automatic calculation. */
    TEST_ASSERT_NOT_EQUAL(0, memcmp(expected_custom, computed, sizeof(expected_custom)));

    kpf_header((uint16_t)KEK_PALETTE_SHADING_LEVELS);
    write_palette_body(pal);
    write_custom_shading((uint16_t)KEK_PALETTE_SHADING_LEVELS);

    TEST_ASSERT_EQUAL_UINT32(1u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_INT(1, load_full());
    TEST_ASSERT_EQUAL_UINT32(2u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, e.palette, sizeof(pal));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_custom, e.shading_palette, sizeof(expected_custom));
}

void test_mismatched_shading_levels_falls_back_to_computed_shading(void) {
    KEK_palette_item pal[256];
    uint8_t expected_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    KEK_palette_item read_pal[256];
    uint8_t read_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 1;
    uint16_t file_levels = (uint16_t)(KEK_PALETTE_SHADING_LEVELS + 4u);

    build_test_palette(pal);
    kek_palette_calculate_shading(expected_shade, pal);

    kpf_header(file_levels);
    write_palette_body(pal);
    write_custom_shading(file_levels);
    asset.size = file.size;

    memset(read_shade, 0x33, sizeof(read_shade));
    TEST_ASSERT_EQUAL_INT(
        1, kek_file_palette_read(&provider.base, "palette.kpf", read_pal, read_shade,
                                 (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, has_shading);
    for (size_t i = 0; i < sizeof(read_shade); ++i) {
        TEST_ASSERT_EQUAL_HEX8(0x33, read_shade[i]);
    }

    TEST_ASSERT_EQUAL_UINT32(1u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_INT(1, load_full());
    TEST_ASSERT_EQUAL_UINT32(2u, kek_palette_version(&e));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, e.palette, sizeof(pal));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_shade, e.shading_palette, sizeof(expected_shade));
}

void test_read_with_null_out_shading_and_null_out_has_shading(void) {
    KEK_palette_item pal[256];
    KEK_palette_item read_pal[256];
    int has_shading = 1;

    build_test_palette(pal);
    kpf_header((uint16_t)KEK_PALETTE_SHADING_LEVELS);
    write_palette_body(pal);
    write_custom_shading((uint16_t)KEK_PALETTE_SHADING_LEVELS);
    asset.size = file.size;

    TEST_ASSERT_EQUAL_INT(1, kek_file_palette_read(&provider.base, "palette.kpf", read_pal, NULL,
                                                   (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, has_shading);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, read_pal, sizeof(pal));

    memset(read_pal, 0, sizeof(read_pal));
    TEST_ASSERT_EQUAL_INT(1, kek_file_palette_read(&provider.base, "palette.kpf", read_pal, NULL, 0u, NULL));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pal, read_pal, sizeof(pal));
}

void test_every_truncation_is_rejected(void) {
    KEK_palette_item pal[256];

    build_test_palette(pal);
    kpf_header((uint16_t)KEK_PALETTE_SHADING_LEVELS);
    write_palette_body(pal);
    write_custom_shading((uint16_t)KEK_PALETTE_SHADING_LEVELS);

    for (size_t s = 0; s < file.size; ++s) {
        assert_load_rejected_cleanly(s);
        assert_read_rejected_cleanly(s);
    }
}

void test_trailing_bytes_are_rejected(void) {
    KEK_palette_item pal[256];

    build_test_palette(pal);
    kpf_header(0u);
    write_palette_body(pal);
    kek_test_file_u8(&file, 0u);
    assert_load_rejected_cleanly(file.size);
    assert_read_rejected_cleanly(file.size);

    kek_test_file_clear(&file);
    kpf_header(2u);
    write_palette_body(pal);
    write_custom_shading(2u);
    kek_test_file_u8(&file, 0u);
    assert_load_rejected_cleanly(file.size);
    assert_read_rejected_cleanly(file.size);
}

void test_bad_magic_is_rejected(void) {
    KEK_palette_item pal[256];

    build_test_palette(pal);
    for (size_t i = 0; i < 4; ++i) {
        kek_test_file_clear(&file);
        kpf_header(0u);
        write_palette_body(pal);
        file.bytes[i] ^= 0x20u;
        assert_load_rejected_cleanly(file.size);
        assert_read_rejected_cleanly(file.size);
    }
}

void test_bad_version_is_rejected(void) {
    const uint16_t bad_versions[] = { 0u, 2u, 0x0100u, 0xFFFFu };
    KEK_palette_item pal[256];

    build_test_palette(pal);
    for (size_t i = 0; i < sizeof(bad_versions) / sizeof(bad_versions[0]); ++i) {
        kek_test_file_clear(&file);
        kpf_header(0u);
        write_palette_body(pal);
        kek_test_file_patch_u16(&file, KPF_OFFSET_VERSION, bad_versions[i]);
        assert_load_rejected_cleanly(file.size);
        assert_read_rejected_cleanly(file.size);
    }
}

void test_absurd_shading_levels_is_rejected(void) {
    const uint16_t bad_levels[] = { 65u, 128u, 0xFFFFu };
    KEK_palette_item pal[256];

    build_test_palette(pal);
    for (size_t i = 0; i < sizeof(bad_levels) / sizeof(bad_levels[0]); ++i) {
        kek_test_file_clear(&file);
        kpf_header(0u);
        write_palette_body(pal);
        kek_test_file_patch_u16(&file, KPF_OFFSET_SHADING_LEVELS, bad_levels[i]);
        assert_load_rejected_cleanly(file.size);
        assert_read_rejected_cleanly(file.size);
    }
}

void test_channel_over_63_is_rejected(void) {
    KEK_palette_item pal[256];
    const size_t offsets[] = {
        KPF_OFFSET_BODY + 0u,
        KPF_OFFSET_BODY + 1u,
        KPF_OFFSET_BODY + 2u,
        KPF_OFFSET_BODY + KPF_PALETTE_SIZE - 3u,
        KPF_OFFSET_BODY + KPF_PALETTE_SIZE - 2u,
        KPF_OFFSET_BODY + KPF_PALETTE_SIZE - 1u
    };

    build_test_palette(pal);
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        kek_test_file_clear(&file);
        kpf_header((uint16_t)KEK_PALETTE_SHADING_LEVELS);
        write_palette_body(pal);
        write_custom_shading((uint16_t)KEK_PALETTE_SHADING_LEVELS);
        file.bytes[offsets[i]] = 64u;
        assert_load_rejected_cleanly(file.size);
        assert_read_rejected_cleanly(file.size);
    }
}

void test_missing_file_and_null_arguments_are_rejected(void) {
    KEK_palette_item pal[256];
    KEK_palette_item before_pal[256];
    uint8_t before_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    KEK_palette_item out_pal[256];
    KEK_palette_item expected_pal[256];
    uint8_t out_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 99;

    build_test_palette(pal);
    kpf_header(0u);
    write_palette_body(pal);
    asset.size = file.size;

    memcpy(before_pal, e.palette, sizeof(before_pal));
    memcpy(before_shade, e.shading_palette, sizeof(before_shade));

    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_load(&e, "missing.kpf"));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_load(NULL, "palette.kpf"));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_load(&e, NULL));

    e.assets = NULL;
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_load(&e, "palette.kpf"));
    e.assets = &provider.base;

    TEST_ASSERT_EQUAL_UINT8_ARRAY(before_pal, e.palette, sizeof(before_pal));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(before_shade, e.shading_palette, sizeof(before_shade));

    memset(out_pal, 0xCC, sizeof(out_pal));
    memset(expected_pal, 0xCC, sizeof(expected_pal));
    memset(out_shade, 0xDD, sizeof(out_shade));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_read(NULL, "palette.kpf", out_pal, out_shade, 4u, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_read(&provider.base, NULL, out_pal, out_shade, 4u, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_read(&provider.base, "palette.kpf", NULL, out_shade, 4u, &has_shading));
    TEST_ASSERT_EQUAL_INT(0, kek_file_palette_read(&provider.base, "missing.kpf", out_pal, out_shade, 4u, &has_shading));
    TEST_ASSERT_EQUAL_INT(99, has_shading);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_pal, out_pal, sizeof(expected_pal));
    for (size_t i = 0; i < sizeof(out_shade); ++i) {
        TEST_ASSERT_EQUAL_HEX8(0xDD, out_shade[i]);
    }
}

/* Mock provider whose stat() reports the full expected size while read()
   returns short during the shading payload: verifies out_palette and
   out_shading stay untouched even on an I/O read failure mid-payload. */
typedef struct ShortReadProvider {
    KEK_AssetProvider base;
    size_t reported_size;
    size_t actual_size;
} ShortReadProvider;

typedef struct ShortReadStream {
    size_t pos;
    size_t actual_size;
} ShortReadStream;

static size_t short_read_(KEK_AssetStream* stream, void* dst, size_t size) {
    ShortReadStream* s = (ShortReadStream*)stream->impl;
    size_t avail = s->pos < s->actual_size ? s->actual_size - s->pos : 0u;
    size_t take = size < avail ? size : avail;
    if (take > 0u) {
        memcpy(dst, file.bytes + s->pos, take);
        s->pos += take;
    }
    return take;
}

static void short_close_(KEK_AssetStream* stream) {
    memset(stream, 0, sizeof(*stream));
}

static const KEK_AssetStreamVTable SHORT_STREAM_VT = {
    short_read_, NULL, NULL, NULL, short_close_, NULL, NULL
};

static int short_stat_(KEK_AssetProvider* p, const char* path, KEK_AssetInfo* out_info) {
    ShortReadProvider* sp = (ShortReadProvider*)p;
    (void)path;
    out_info->size = sp->reported_size;
    return 1;
}

static int short_open_(KEK_AssetProvider* p, const char* path, KEK_AssetStream* out_stream) {
    ShortReadProvider* sp = (ShortReadProvider*)p;
    ShortReadStream* s = (ShortReadStream*)out_stream->impl;
    (void)path;
    memset(out_stream, 0, sizeof(*out_stream));
    out_stream->vt = &SHORT_STREAM_VT;
    s->pos = 0u;
    s->actual_size = sp->actual_size;
    return 1;
}

void test_short_read_mid_shading_leaves_outputs_untouched(void) {
    KEK_palette_item pal[256];
    KEK_palette_item out_pal[256];
    KEK_palette_item expected_pal[256];
    uint8_t out_shade[256u * KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 7;
    ShortReadProvider sp;

    build_test_palette(pal);
    kpf_header((uint16_t)KEK_PALETTE_SHADING_LEVELS);
    write_palette_body(pal);
    write_custom_shading((uint16_t)KEK_PALETTE_SHADING_LEVELS);

    sp.base.stat = short_stat_;
    sp.base.open = short_open_;
    sp.base.open_write = NULL;
    sp.reported_size = file.size;
    sp.actual_size = file.size - 10u;

    memset(out_pal, 0x11, sizeof(out_pal));
    memset(expected_pal, 0x11, sizeof(expected_pal));
    memset(out_shade, 0x22, sizeof(out_shade));
    TEST_ASSERT_EQUAL_INT(
        0, kek_file_palette_read(&sp.base, "palette.kpf", out_pal, out_shade,
                                 (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading));
    TEST_ASSERT_EQUAL_INT(7, has_shading);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_pal, out_pal, sizeof(expected_pal));
    for (size_t i = 0; i < sizeof(out_shade); ++i) {
        TEST_ASSERT_EQUAL_HEX8(0x22, out_shade[i]);
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_round_trip_without_shading_computes_engine_shading);
    RUN_TEST(test_round_trip_with_embedded_shading_uses_stored_table_verbatim);
    RUN_TEST(test_mismatched_shading_levels_falls_back_to_computed_shading);
    RUN_TEST(test_read_with_null_out_shading_and_null_out_has_shading);
    RUN_TEST(test_every_truncation_is_rejected);
    RUN_TEST(test_trailing_bytes_are_rejected);
    RUN_TEST(test_bad_magic_is_rejected);
    RUN_TEST(test_bad_version_is_rejected);
    RUN_TEST(test_absurd_shading_levels_is_rejected);
    RUN_TEST(test_channel_over_63_is_rejected);
    RUN_TEST(test_missing_file_and_null_arguments_are_rejected);
    RUN_TEST(test_short_read_mid_shading_leaves_outputs_untouched);
    return UNITY_END();
}
