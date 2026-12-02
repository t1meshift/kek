/* The KMU song loader, through the in-memory asset provider: a good file
   round trip, every refusal, zero arena leaks on failure, and the song
   stopping when its arena block is released. The file is written byte by
   byte in the order docs/formats.md gives. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_audio.h"
#include "kek_file_music.h"
#include "test_support.h"

#define KMU_HEADER_SIZE 20u
#define KMU_SAMPLE_SIZE 40u
#define KMU_ORDERS_SIZE 128u
#define KMU_PATTERN_BYTES ((size_t)64u * 4u * 4u)

static KEK_engine e;
static KEK_Audio audio;
static KEK_TestFile file;
static KEK_MemoryAsset assets[1];
static KEK_MemoryAssetProvider provider;
static KEK_Song song;
static size_t free_bytes;

static void put_u32(KEK_TestFile* f, uint32_t v) {
    kek_test_file_u16(f, (uint16_t)(v & 0xFFFFu));
    kek_test_file_u16(f, (uint16_t)(v >> 16));
}

static void patch_u32(KEK_TestFile* f, size_t off, uint32_t v) {
    kek_test_file_patch_u16(f, off, (uint16_t)(v & 0xFFFFu));
    kek_test_file_patch_u16(f, off + 2u, (uint16_t)(v >> 16));
}

static void put_sample(const char* name, int8_t finetune, uint8_t volume, uint32_t offset, uint32_t length,
                       uint32_t loop_start, uint32_t loop_length) {
    char padded[22];
    memset(padded, 0, sizeof(padded));
    strncpy(padded, name, sizeof(padded) - 1u);
    kek_test_file_bytes(&file, padded, sizeof(padded));
    kek_test_file_u8(&file, (uint8_t)finetune);
    kek_test_file_u8(&file, volume);
    put_u32(&file, offset);
    put_u32(&file, length);
    put_u32(&file, loop_start);
    put_u32(&file, loop_length);
}

/* 4 channels, 2 samples (8 looping bytes, then 4 plain), orders 0,0, restart
   1, one pattern whose first cell is C-2 sample 1 with C 20 and whose second
   is E-2 sample 2, and 12 bytes of data. */
static void build_good_song(void) {
    static const uint8_t data[12] = { 1u, 2u, 3u, 4u, 0xFCu, 0xFDu, 0xFEu, 0xFFu, 10u, 20u, 30u, 0xE2u };
    uint8_t orders[KMU_ORDERS_SIZE];

    kek_test_file_clear(&file);
    kek_test_file_bytes(&file, "KMUS", 4u);
    kek_test_file_u16(&file, 1u);
    kek_test_file_u8(&file, 4u);
    kek_test_file_u8(&file, 2u);
    kek_test_file_u8(&file, 2u);
    kek_test_file_u8(&file, 1u);
    kek_test_file_u16(&file, 1u);
    put_u32(&file, sizeof(data));
    put_u32(&file, 0u);

    put_sample("lead", -3, 48u, 0u, 8u, 2u, 6u);
    put_sample("kick", 7, 64u, 8u, 4u, 0u, 0u);

    memset(orders, 0, sizeof(orders));
    kek_test_file_bytes(&file, orders, sizeof(orders));

    for (uint32_t i = 0u; i < 64u * 4u; ++i) {
        uint8_t cell[4] = { 0u, 0u, 0u, 0u };
        if (i == 0u) {
            cell[0] = 13u;
            cell[1] = 1u;
            cell[2] = 0xCu;
            cell[3] = 0x20u;
        } else if (i == 1u) {
            cell[0] = 17u;
            cell[1] = 2u;
        }
        kek_test_file_bytes(&file, cell, sizeof(cell));
    }
    kek_test_file_bytes(&file, data, sizeof(data));
}

static size_t patterns_at(void) {
    return KMU_HEADER_SIZE + 2u * KMU_SAMPLE_SIZE + KMU_ORDERS_SIZE;
}

static void bind_file(void) {
    assets[0].path = "song.kmu";
    assets[0].bytes = file.bytes;
    assets[0].size = file.size;
    kek_asset_memory_init(&provider, assets, 1u);
    e.assets = &provider.base;
}

void setUp(void) {
    kek_test_init(&e);
    kek_audio_init(&audio, NULL);
    kek_audio_attach(&e, &audio);
    free_bytes = kek_arena_available(&e);
    memset(&song, 0, sizeof(song));
}

void tearDown(void) {
    kek_audio_attach(&e, NULL);
}

static void assert_refused_cleanly(KEK_FileMusicError expected) {
    /* A poisoned song, to show a failed load clears it. */
    song.channels = 9u;
    song.cells = (const KEK_SongCell*)&song;
    TEST_ASSERT_EQUAL_INT(expected, kek_file_music_load(&e, "song.kmu", &song));
    TEST_ASSERT_EQUAL_UINT8(0u, song.channels);
    TEST_ASSERT_NULL(song.cells);
    TEST_ASSERT_EQUAL_size_t(0u, song.arena_block);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

static void test_round_trip_of_a_small_song(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);

    build_good_song();
    bind_file();
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_OK, kek_file_music_load(&e, "song.kmu", &song));
    TEST_ASSERT_EQUAL_UINT8(4u, song.channels);
    TEST_ASSERT_EQUAL_UINT8(2u, song.samples_count);
    TEST_ASSERT_EQUAL_UINT8(2u, song.orders_count);
    TEST_ASSERT_EQUAL_UINT8(1u, song.restart_order);
    TEST_ASSERT_EQUAL_UINT16(1u, song.patterns_count);
    TEST_ASSERT_EQUAL_UINT8(0u, song.orders[0]);
    TEST_ASSERT_TRUE(song.arena_block != 0u);
    TEST_ASSERT_LESS_THAN_size_t(free_bytes, kek_arena_available(&e));

    TEST_ASSERT_EQUAL_UINT8(13u, song.cells[0].note);
    TEST_ASSERT_EQUAL_UINT8(1u, song.cells[0].sample);
    TEST_ASSERT_EQUAL_UINT8(0xCu, song.cells[0].effect);
    TEST_ASSERT_EQUAL_UINT8(0x20u, song.cells[0].param);
    TEST_ASSERT_EQUAL_UINT8(17u, song.cells[1].note);
    TEST_ASSERT_EQUAL_UINT8(2u, song.cells[1].sample);
    TEST_ASSERT_EQUAL_UINT8(0u, song.cells[2].note);

    TEST_ASSERT_EQUAL_UINT32(8u, song.samples[0].length);
    TEST_ASSERT_EQUAL_UINT32(2u, song.samples[0].loop_start);
    TEST_ASSERT_EQUAL_UINT32(6u, song.samples[0].loop_length);
    TEST_ASSERT_EQUAL_INT8(-3, song.samples[0].finetune);
    TEST_ASSERT_EQUAL_UINT8(48u, song.samples[0].volume);
    TEST_ASSERT_EQUAL_INT8(1, song.samples[0].data[0]);
    TEST_ASSERT_EQUAL_INT8(-1, song.samples[0].data[7]);
    TEST_ASSERT_EQUAL_UINT32(4u, song.samples[1].length);
    TEST_ASSERT_EQUAL_UINT32(0u, song.samples[1].loop_length);
    TEST_ASSERT_EQUAL_INT8(7, song.samples[1].finetune);
    TEST_ASSERT_EQUAL_INT8(10, song.samples[1].data[0]);
    TEST_ASSERT_EQUAL_INT8((int8_t)0xE2, song.samples[1].data[3]);

    /* It plays: C-2 of sample 1, volume 32, at the loop. */
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&audio, &song, 0u, 1));
    {
        uint8_t out[64 * 4];
        kek_audio_mix(&audio, out, 4u);
        TEST_ASSERT_TRUE(audio.music.ch[0].active);
        TEST_ASSERT_EQUAL_UINT8(32u, audio.music.ch[0].volume);
        TEST_ASSERT_EQUAL_INT8(-3, audio.music.ch[0].finetune);
        TEST_ASSERT_TRUE(audio.music.ch[1].active);
    }

    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

static void test_releasing_the_arena_stops_the_song(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);
    static const int8_t own_data[4] = { 1, 2, 3, 4 };
    static const KEK_SongCell own_cells[KEK_SONG_ROWS * 4u];
    KEK_Song own;

    build_good_song();
    bind_file();
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_OK, kek_file_music_load(&e, "song.kmu", &song));
    kek_music_play(&audio, &song, 0u, 1);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));
    {
        uint8_t out[16 * 4];
        kek_audio_mix(&audio, out, 16u);
        for (uint32_t i = 0u; i < sizeof(out); ++i) {
            TEST_ASSERT_EQUAL_UINT8(0u, out[i]);
        }
    }

    /* A song of the caller's own, not in the arena, is left alone. */
    memset(&own, 0, sizeof(own));
    own.channels = 4u;
    own.samples_count = 1u;
    own.orders_count = 1u;
    own.patterns_count = 1u;
    own.cells = own_cells;
    own.samples[0].data = own_data;
    own.samples[0].length = 4u;
    own.samples[0].volume = 64u;
    mark = kek_arena_mark(&e);
    kek_music_play(&audio, &own, 0u, 1);
    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));

    /* A song loaded before the mark survives a release to that mark. */
    kek_music_stop(&audio);
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_OK, kek_file_music_load(&e, "song.kmu", &song));
    mark = kek_arena_mark(&e);
    kek_music_play(&audio, &song, 0u, 1);
    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
}

static void test_refuses_missing_files_and_bad_headers(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_NO_FILE, kek_file_music_load(&e, "song.kmu", NULL));
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_NO_FILE, kek_file_music_load(NULL, "song.kmu", &song));
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_NO_FILE, kek_file_music_load(&e, NULL, &song));
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_NO_FILE, kek_file_music_load(&e, "missing.kmu", &song));

    build_good_song();
    file.size = 8u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_TRUNCATED);

    build_good_song();
    file.bytes[0] = 'X';
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);

    build_good_song();
    kek_test_file_patch_u16(&file, 4u, 2u);
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);

    /* Counts out of range: channels, samples, orders, patterns. */
    build_good_song();
    file.bytes[6] = 3u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[6] = 9u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[7] = 0u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[7] = 32u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[8] = 0u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[8] = 129u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    file.bytes[9] = 2u; /* restart is not an order */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    kek_test_file_patch_u16(&file, 10u, 0u);
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    kek_test_file_patch_u16(&file, 10u, 65u);
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
    build_good_song();
    patch_u32(&file, 16u, 1u);
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_HEADER);
}

static void test_refuses_bad_samples_orders_patterns_and_truncation(void) {
    const size_t s0 = KMU_HEADER_SIZE;
    const size_t s1 = KMU_HEADER_SIZE + KMU_SAMPLE_SIZE;
    const size_t orders = KMU_HEADER_SIZE + 2u * KMU_SAMPLE_SIZE;

    build_good_song();
    file.bytes[s0 + 22u] = (uint8_t)(int8_t)8; /* finetune */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    file.bytes[s0 + 22u] = (uint8_t)(int8_t)-9;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    file.bytes[s0 + 23u] = 65u; /* volume */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s1 + 24u, 9u); /* data_offset + length past data_size */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s0 + 28u, 13u); /* length past data_size */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s0 + 36u, 7u); /* loop 2..9 of 8 */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s0 + 36u, 1u); /* a loop of one byte is not a loop */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s0 + 32u, 0xFFFFFFFFu); /* a start that would wrap */
    patch_u32(&file, s0 + 36u, 4u);
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);
    build_good_song();
    patch_u32(&file, s1 + 32u, 1u); /* a start without a loop */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_SAMPLE);

    build_good_song();
    file.bytes[orders + 1u] = 1u; /* a pattern the file does not have */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_ORDERS);

    build_good_song();
    file.bytes[patterns_at() + 0u] = 37u; /* note */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_PATTERN);
    build_good_song();
    file.bytes[patterns_at() + 1u] = 3u; /* sample 3 of 2 */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_PATTERN);
    build_good_song();
    file.bytes[patterns_at() + (size_t)4u * 100u + 2u] = 16u; /* effect */
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_BAD_PATTERN);

    /* Truncated inside the sample table, the orders, the patterns, the data. */
    build_good_song();
    file.size = KMU_HEADER_SIZE + 50u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_TRUNCATED);
    build_good_song();
    file.size = orders + 50u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_TRUNCATED);
    build_good_song();
    file.size = patterns_at() + KMU_PATTERN_BYTES - 1u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_TRUNCATED);
    build_good_song();
    file.size = file.size - 1u;
    bind_file();
    assert_refused_cleanly(KEK_FILEMUSIC_TRUNCATED);
}

static void test_refuses_when_the_arena_is_too_small(void) {
    kek_audio_attach(&e, NULL);
    kek_test_init_arena(&e, 512u);
    build_good_song();
    bind_file();
    free_bytes = kek_arena_available(&e);
    TEST_ASSERT_EQUAL_INT(KEK_FILEMUSIC_NO_MEMORY, kek_file_music_load(&e, "song.kmu", &song));
    TEST_ASSERT_NULL(song.cells);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_round_trip_of_a_small_song);
    RUN_TEST(test_releasing_the_arena_stops_the_song);
    RUN_TEST(test_refuses_missing_files_and_bad_headers);
    RUN_TEST(test_refuses_bad_samples_orders_patterns_and_truncation);
    RUN_TEST(test_refuses_when_the_arena_is_too_small);
    return UNITY_END();
}
