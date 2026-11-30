/* The in-memory KEK_AssetProvider. The parser suites stand on it, so it gets
   its own suite first: a parser test that fails because the provider misread
   a truncated file would be chasing the wrong bug. */

#include <string.h>
#include "unity.h"
#include "kek_asset.h"
#include "kek_asset_memory.h"

static const unsigned char TEN_BYTES[10] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
static const unsigned char THREE_BYTES[3] = { 0xAA, 0xBB, 0xCC };

static const KEK_MemoryAsset ASSETS[] = {
    { "ten.bin", TEN_BYTES, sizeof(TEN_BYTES) },
    { "dir/three.bin", THREE_BYTES, sizeof(THREE_BYTES) },
    { "empty.bin", 0, 0 },
    { "broken.bin", 0, 5 },
    { "ten.bin", THREE_BYTES, sizeof(THREE_BYTES) }
};

static KEK_MemoryAssetProvider provider;
static KEK_AssetProvider* assets;

void setUp(void) {
    kek_asset_memory_init(&provider, ASSETS, sizeof(ASSETS) / sizeof(ASSETS[0]));
    assets = &provider.base;
}

void tearDown(void) {
}

void test_stat_reports_the_size_of_a_known_path(void) {
    KEK_AssetInfo info;

    TEST_ASSERT_TRUE(assets->stat(assets, "dir/three.bin", &info));
    TEST_ASSERT_EQUAL_size_t(3, info.size);
    TEST_ASSERT_TRUE(assets->stat(assets, "empty.bin", &info));
    TEST_ASSERT_EQUAL_size_t(0, info.size);
}

void test_paths_match_exactly(void) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;

    TEST_ASSERT_FALSE(assets->stat(assets, "missing.bin", &info));
    TEST_ASSERT_FALSE(assets->stat(assets, "ten", &info));
    TEST_ASSERT_FALSE(assets->stat(assets, "ten.bin ", &info));
    TEST_ASSERT_FALSE(assets->stat(assets, "three.bin", &info));
    TEST_ASSERT_FALSE(assets->stat(assets, "", &info));
    TEST_ASSERT_FALSE(assets->open(assets, "missing.bin", &stream));
    TEST_ASSERT_NULL(stream.vt);
}

void test_the_first_of_two_entries_with_one_path_wins(void) {
    KEK_AssetInfo info;

    TEST_ASSERT_TRUE(assets->stat(assets, "ten.bin", &info));
    TEST_ASSERT_EQUAL_size_t(10, info.size);
}

void test_an_entry_with_a_size_but_no_bytes_is_not_served(void) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;

    TEST_ASSERT_FALSE(assets->stat(assets, "broken.bin", &info));
    TEST_ASSERT_FALSE(assets->open(assets, "broken.bin", &stream));
}

void test_null_arguments_are_refused(void) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_MemoryAssetProvider empty;

    TEST_ASSERT_FALSE(assets->stat(assets, 0, &info));
    TEST_ASSERT_FALSE(assets->stat(assets, "ten.bin", 0));
    TEST_ASSERT_FALSE(assets->open(assets, 0, &stream));
    TEST_ASSERT_FALSE(assets->open(assets, "ten.bin", 0));

    kek_asset_memory_init(&empty, 0, 5);
    TEST_ASSERT_FALSE(empty.base.stat(&empty.base, "ten.bin", &info));
    kek_asset_memory_init(0, ASSETS, 1);
}

void test_reads_in_chunks_and_stops_at_the_end(void) {
    KEK_AssetStream stream;
    unsigned char buffer[16];

    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(10, kek_asset_size(&stream));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_tell(&stream));

    memset(buffer, 0xEE, sizeof(buffer));
    TEST_ASSERT_EQUAL_size_t(4, kek_asset_read(&stream, buffer, 4));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(TEN_BYTES, buffer, 4);
    TEST_ASSERT_EQUAL_size_t(4, kek_asset_tell(&stream));

    /* A read past the end is short, not a failure, and writes no further
       than what it returns. */
    memset(buffer, 0xEE, sizeof(buffer));
    TEST_ASSERT_EQUAL_size_t(6, kek_asset_read(&stream, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(TEN_BYTES + 4, buffer, 6);
    TEST_ASSERT_EQUAL_HEX8(0xEE, buffer[6]);
    TEST_ASSERT_EQUAL_size_t(10, kek_asset_tell(&stream));

    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, buffer, 1));
    kek_asset_close(&stream);
}

void test_a_zero_size_read_reads_nothing(void) {
    KEK_AssetStream stream;
    unsigned char byte = 0xEE;

    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, &byte, 0));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, 0, 4));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_tell(&stream));
    TEST_ASSERT_EQUAL_HEX8(0xEE, byte);
    kek_asset_close(&stream);
}

void test_an_empty_asset_opens_and_reads_nothing(void) {
    KEK_AssetStream stream;
    unsigned char byte = 0;

    TEST_ASSERT_TRUE(assets->open(assets, "empty.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_size(&stream));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, &byte, 1));
    kek_asset_close(&stream);
}

void test_seek_moves_within_the_asset_and_refuses_past_its_end(void) {
    KEK_AssetStream stream;
    unsigned char byte = 0;

    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &stream));

    TEST_ASSERT_TRUE(kek_asset_seek(&stream, 7));
    TEST_ASSERT_EQUAL_size_t(7, kek_asset_tell(&stream));
    TEST_ASSERT_EQUAL_size_t(1, kek_asset_read(&stream, &byte, 1));
    TEST_ASSERT_EQUAL_UINT8(7, byte);

    TEST_ASSERT_TRUE(kek_asset_seek(&stream, 10));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, &byte, 1));

    TEST_ASSERT_FALSE(kek_asset_seek(&stream, 11));
    TEST_ASSERT_EQUAL_size_t(10, kek_asset_tell(&stream));

    TEST_ASSERT_TRUE(kek_asset_seek(&stream, 0));
    TEST_ASSERT_EQUAL_size_t(1, kek_asset_read(&stream, &byte, 1));
    TEST_ASSERT_EQUAL_UINT8(0, byte);
    kek_asset_close(&stream);
}

void test_two_streams_on_one_asset_are_independent(void) {
    KEK_AssetStream a, b;
    unsigned char byte = 0;

    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &a));
    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &b));
    TEST_ASSERT_TRUE(kek_asset_seek(&a, 5));

    TEST_ASSERT_EQUAL_size_t(1, kek_asset_read(&b, &byte, 1));
    TEST_ASSERT_EQUAL_UINT8(0, byte);
    TEST_ASSERT_EQUAL_size_t(1, kek_asset_read(&a, &byte, 1));
    TEST_ASSERT_EQUAL_UINT8(5, byte);

    kek_asset_close(&a);
    kek_asset_close(&b);
}

void test_a_closed_stream_reads_nothing(void) {
    KEK_AssetStream stream;
    unsigned char byte = 0;

    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &stream));
    kek_asset_close(&stream);
    TEST_ASSERT_NULL(stream.vt);
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&stream, &byte, 1));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_size(&stream));
}

/* Writing. Two files of 16 bytes, fresh for each test. */
static unsigned char file_bytes[2][16];
static KEK_MemoryFile files[2];

static void give_files_(void) {
    memset(file_bytes, 0, sizeof(file_bytes));
    memset(files, 0, sizeof(files));
    files[0].bytes = file_bytes[0];
    files[0].capacity = sizeof(file_bytes[0]);
    files[1].bytes = file_bytes[1];
    files[1].capacity = sizeof(file_bytes[1]);
    kek_asset_memory_set_files(&provider, files, 2);
}

static void write_all_(const char* path, const void* bytes, size_t size) {
    KEK_AssetStream stream;

    TEST_ASSERT_TRUE(kek_asset_open_write(assets, path, &stream));
    TEST_ASSERT_EQUAL_size_t(size, kek_asset_write(&stream, bytes, size));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);
}

void test_a_provider_without_files_does_not_write(void) {
    KEK_AssetStream stream;

    TEST_ASSERT_NULL(assets->open_write);
    TEST_ASSERT_FALSE(kek_asset_open_write(assets, "save.bin", &stream));
    give_files_();
    TEST_ASSERT_NOT_NULL(assets->open_write);
    kek_asset_memory_set_files(&provider, 0, 0);
    TEST_ASSERT_NULL(assets->open_write);
}

void test_a_written_file_reads_back(void) {
    KEK_AssetStream stream;
    KEK_AssetInfo info;
    unsigned char back[3] = { 0, 0, 0 };

    give_files_();
    write_all_("save.bin", THREE_BYTES, sizeof(THREE_BYTES));
    TEST_ASSERT_TRUE(assets->stat(assets, "save.bin", &info));
    TEST_ASSERT_EQUAL_size_t(3, info.size);
    TEST_ASSERT_TRUE(assets->open(assets, "save.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(3, kek_asset_read(&stream, back, sizeof(back)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(THREE_BYTES, back, 3);
    kek_asset_close(&stream);
}

void test_a_written_file_shadows_the_table(void) {
    KEK_AssetInfo info;

    give_files_();
    write_all_("ten.bin", THREE_BYTES, sizeof(THREE_BYTES));
    TEST_ASSERT_TRUE(assets->stat(assets, "ten.bin", &info));
    TEST_ASSERT_EQUAL_size_t(3, info.size);
}

void test_writing_again_replaces_and_reuses_the_file(void) {
    KEK_AssetInfo info;

    give_files_();
    write_all_("save.bin", TEN_BYTES, sizeof(TEN_BYTES));
    write_all_("save.bin", THREE_BYTES, sizeof(THREE_BYTES));
    TEST_ASSERT_TRUE(assets->stat(assets, "save.bin", &info));
    TEST_ASSERT_EQUAL_size_t(3, info.size);
    /* The second file is still free. */
    TEST_ASSERT_EQUAL_CHAR('\0', files[1].path[0]);
}

void test_seek_goes_back_to_fill_in_a_header(void) {
    KEK_AssetStream stream;
    const unsigned char placeholder[2] = { 0, 0 };
    const unsigned char header[2] = { 0x12, 0x34 };

    give_files_();
    TEST_ASSERT_TRUE(kek_asset_open_write(assets, "h.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(2, kek_asset_write(&stream, placeholder, 2));
    TEST_ASSERT_EQUAL_size_t(3, kek_asset_write(&stream, THREE_BYTES, 3));
    TEST_ASSERT_FALSE(kek_asset_seek(&stream, 6));
    TEST_ASSERT_TRUE(kek_asset_seek(&stream, 0));
    TEST_ASSERT_EQUAL_size_t(2, kek_asset_write(&stream, header, 2));
    TEST_ASSERT_EQUAL_size_t(2, kek_asset_tell(&stream));
    TEST_ASSERT_EQUAL_size_t(5, kek_asset_size(&stream));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);
    TEST_ASSERT_EQUAL_UINT8(0x12, file_bytes[0][0]);
    TEST_ASSERT_EQUAL_UINT8(0x34, file_bytes[0][1]);
    TEST_ASSERT_EQUAL_UINT8(0xAA, file_bytes[0][2]);
    TEST_ASSERT_EQUAL_size_t(5, files[0].size);
}

void test_a_write_past_capacity_is_short_and_flush_says_so(void) {
    KEK_AssetStream stream;
    unsigned char twenty[20];

    memset(twenty, 7, sizeof(twenty));
    give_files_();
    TEST_ASSERT_TRUE(kek_asset_open_write(assets, "big.bin", &stream));
    TEST_ASSERT_EQUAL_size_t(16, kek_asset_write(&stream, twenty, sizeof(twenty)));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_write(&stream, twenty, 1));
    TEST_ASSERT_FALSE(kek_asset_flush(&stream));
    kek_asset_close(&stream);
    TEST_ASSERT_EQUAL_size_t(16, files[0].size);
}

void test_reading_and_writing_streams_refuse_each_other(void) {
    KEK_AssetStream reading, writing;
    unsigned char byte = 0;

    give_files_();
    TEST_ASSERT_TRUE(assets->open(assets, "ten.bin", &reading));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_write(&reading, &byte, 1));
    TEST_ASSERT_FALSE(kek_asset_flush(&reading));
    kek_asset_close(&reading);

    TEST_ASSERT_TRUE(kek_asset_open_write(assets, "w.bin", &writing));
    TEST_ASSERT_EQUAL_size_t(1, kek_asset_write(&writing, &byte, 1));
    TEST_ASSERT_TRUE(kek_asset_seek(&writing, 0));
    TEST_ASSERT_EQUAL_size_t(0, kek_asset_read(&writing, &byte, 1));
    kek_asset_close(&writing);
}

void test_open_write_refuses_when_full_or_the_path_does_not_fit(void) {
    KEK_AssetStream stream;
    char long_path[KEK_MEMORY_FILE_PATH_MAX + 1];

    give_files_();
    write_all_("a.bin", THREE_BYTES, 3);
    write_all_("b.bin", THREE_BYTES, 3);
    TEST_ASSERT_FALSE(kek_asset_open_write(assets, "c.bin", &stream));
    TEST_ASSERT_NULL(stream.vt);

    files[1].path[0] = '\0';
    memset(long_path, 'x', sizeof(long_path));
    long_path[KEK_MEMORY_FILE_PATH_MAX] = '\0';
    TEST_ASSERT_FALSE(kek_asset_open_write(assets, long_path, &stream));
    long_path[KEK_MEMORY_FILE_PATH_MAX - 1] = '\0';
    TEST_ASSERT_TRUE(kek_asset_open_write(assets, long_path, &stream));
    kek_asset_close(&stream);
    TEST_ASSERT_FALSE(kek_asset_open_write(assets, "", &stream));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_provider_without_files_does_not_write);
    RUN_TEST(test_a_written_file_reads_back);
    RUN_TEST(test_a_written_file_shadows_the_table);
    RUN_TEST(test_writing_again_replaces_and_reuses_the_file);
    RUN_TEST(test_seek_goes_back_to_fill_in_a_header);
    RUN_TEST(test_a_write_past_capacity_is_short_and_flush_says_so);
    RUN_TEST(test_reading_and_writing_streams_refuse_each_other);
    RUN_TEST(test_open_write_refuses_when_full_or_the_path_does_not_fit);
    RUN_TEST(test_stat_reports_the_size_of_a_known_path);
    RUN_TEST(test_paths_match_exactly);
    RUN_TEST(test_the_first_of_two_entries_with_one_path_wins);
    RUN_TEST(test_an_entry_with_a_size_but_no_bytes_is_not_served);
    RUN_TEST(test_null_arguments_are_refused);
    RUN_TEST(test_reads_in_chunks_and_stops_at_the_end);
    RUN_TEST(test_a_zero_size_read_reads_nothing);
    RUN_TEST(test_an_empty_asset_opens_and_reads_nothing);
    RUN_TEST(test_seek_moves_within_the_asset_and_refuses_past_its_end);
    RUN_TEST(test_two_streams_on_one_asset_are_independent);
    RUN_TEST(test_a_closed_stream_reads_nothing);
    return UNITY_END();
}
