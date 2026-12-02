#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "kek_asset_memory.h"
#include "kek_cfg.h"

#define TEST_MAX_ENTRIES 32
#define TEST_STR_CAP 64

typedef struct TestEntry {
    char section[TEST_STR_CAP];
    char key[TEST_STR_CAP];
    char value[TEST_STR_CAP];
} TestEntry;

typedef struct TestRecorder {
    TestEntry entries[TEST_MAX_ENTRIES];
    int count;
} TestRecorder;

static void copy_str_(char* dst, size_t cap, const char* src) {
    size_t len = strlen(src);
    TEST_ASSERT_TRUE(len < cap);
    memcpy(dst, src, len + 1u);
}

static void record_cb_(const char* section, const char* key, const char* value, void* ctx) {
    TestRecorder* r = (TestRecorder*)ctx;

    TEST_ASSERT_TRUE(r->count < TEST_MAX_ENTRIES);
    copy_str_(r->entries[r->count].section, TEST_STR_CAP, section);
    copy_str_(r->entries[r->count].key, TEST_STR_CAP, key);
    copy_str_(r->entries[r->count].value, TEST_STR_CAP, value);
    ++r->count;
}

void setUp(void) {
}

void tearDown(void) {
}

static void test_missing_and_empty_files(void) {
    static const KEK_MemoryAsset assets[] = {
        { "empty.cfg", "", 0 }
    };
    KEK_MemoryAssetProvider prov;
    TestRecorder rec;

    kek_asset_memory_init(&prov, assets, 1);
    memset(&rec, 0, sizeof(rec));

    TEST_ASSERT_FALSE(kek_cfg_read(&prov.base, "missing.cfg", record_cb_, &rec));
    TEST_ASSERT_EQUAL_INT(0, rec.count);

    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "empty.cfg", record_cb_, &rec));
    TEST_ASSERT_EQUAL_INT(0, rec.count);

    TEST_ASSERT_FALSE(kek_cfg_read(0, "empty.cfg", record_cb_, &rec));
    TEST_ASSERT_FALSE(kek_cfg_read(&prov.base, 0, record_cb_, &rec));
    TEST_ASSERT_FALSE(kek_cfg_read(&prov.base, "empty.cfg", 0, &rec));
    TEST_ASSERT_FALSE(kek_cfg_read_stream(0, record_cb_, &rec));
}

static void test_ini_sections_comments_crlf_and_trimming(void) {
    static const char ini_text[] =
        "  # leading comment\r\n"
        "\t; semicolon comment\n"
        "\r\n"
        "global_key = before_section\r\n"
        "  [  video  ]  \r\n"
        "\tlighting \t = \t static \t \n"
        "fog=full\r\n"
        "[audio]\n"
        "volume = 80\n"
        "empty_val =   \n"
        "last_no_newline = ok";
    static const KEK_MemoryAsset assets[] = {
        { "test.cfg", ini_text, sizeof(ini_text) - 1u }
    };
    KEK_MemoryAssetProvider prov;
    TestRecorder rec;

    kek_asset_memory_init(&prov, assets, 1);
    memset(&rec, 0, sizeof(rec));

    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "test.cfg", record_cb_, &rec));
    TEST_ASSERT_EQUAL_INT(6, rec.count);

    TEST_ASSERT_EQUAL_STRING("", rec.entries[0].section);
    TEST_ASSERT_EQUAL_STRING("global_key", rec.entries[0].key);
    TEST_ASSERT_EQUAL_STRING("before_section", rec.entries[0].value);

    TEST_ASSERT_EQUAL_STRING("video", rec.entries[1].section);
    TEST_ASSERT_EQUAL_STRING("lighting", rec.entries[1].key);
    TEST_ASSERT_EQUAL_STRING("static", rec.entries[1].value);

    TEST_ASSERT_EQUAL_STRING("video", rec.entries[2].section);
    TEST_ASSERT_EQUAL_STRING("fog", rec.entries[2].key);
    TEST_ASSERT_EQUAL_STRING("full", rec.entries[2].value);

    TEST_ASSERT_EQUAL_STRING("audio", rec.entries[3].section);
    TEST_ASSERT_EQUAL_STRING("volume", rec.entries[3].key);
    TEST_ASSERT_EQUAL_STRING("80", rec.entries[3].value);

    TEST_ASSERT_EQUAL_STRING("audio", rec.entries[4].section);
    TEST_ASSERT_EQUAL_STRING("empty_val", rec.entries[4].key);
    TEST_ASSERT_EQUAL_STRING("", rec.entries[4].value);

    TEST_ASSERT_EQUAL_STRING("audio", rec.entries[5].section);
    TEST_ASSERT_EQUAL_STRING("last_no_newline", rec.entries[5].key);
    TEST_ASSERT_EQUAL_STRING("ok", rec.entries[5].value);
}

static void append_str_(unsigned char* buf, size_t* pos, const char* s) {
    size_t len = strlen(s);
    memcpy(buf + *pos, s, len + 1u);
    *pos += len;
}

static void test_malformed_and_overlong_lines_are_skipped_safely(void) {
    unsigned char buf[1024];
    size_t pos = 0;
    const char* part1 =
        "[good]\n"
        "no_equals_here\n"
        "[unclosed\n"
        "[]\n"
        "[nested[x]]\n"
        "[bad] trailing\n"
        " = missing_key\n";
    const char* part2 = "\nafter_long = survived\n";
    KEK_MemoryAsset assets[1];
    KEK_MemoryAssetProvider prov;
    TestRecorder rec;

    append_str_(buf, &pos, part1);
    /* Overlong line > KEK_CFG_LINE_MAX */
    append_str_(buf, &pos, "too_long = ");
    memset(buf + pos, 'x', 320);
    pos += 320;
    append_str_(buf, &pos, part2);

    assets[0].path = "bad.cfg";
    assets[0].bytes = buf;
    assets[0].size = pos;
    kek_asset_memory_init(&prov, assets, 1);
    memset(&rec, 0, sizeof(rec));

    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "bad.cfg", record_cb_, &rec));
    TEST_ASSERT_EQUAL_INT(1, rec.count);
    TEST_ASSERT_EQUAL_STRING("good", rec.entries[0].section);
    TEST_ASSERT_EQUAL_STRING("after_long", rec.entries[0].key);
    TEST_ASSERT_EQUAL_STRING("survived", rec.entries[0].value);
}

static void test_parse_int(void) {
    int32_t out = 777;

    TEST_ASSERT_TRUE(kek_cfg_parse_int("0", &out));
    TEST_ASSERT_EQUAL_INT32(0, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_int("  42\t", &out));
    TEST_ASSERT_EQUAL_INT32(42, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_int("-17", &out));
    TEST_ASSERT_EQUAL_INT32(-17, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_int("+9", &out));
    TEST_ASSERT_EQUAL_INT32(9, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_int("2147483647", &out));
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_int("-2147483648", &out));
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, out);

    out = 999;
    TEST_ASSERT_FALSE(kek_cfg_parse_int(0, &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("0", 0));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("   ", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("+", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("-", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("12abc", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("12.5", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("2147483648", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_int("-2147483649", &out));
    TEST_ASSERT_EQUAL_INT32(999, out);
}

static void test_parse_float(void) {
    float out = 12.25f;

    TEST_ASSERT_TRUE(kek_cfg_parse_float("0", &out));
    TEST_ASSERT_EQUAL_FLOAT(0.f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float("  -3.25\t", &out));
    TEST_ASSERT_EQUAL_FLOAT(-3.25f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float("+0.5", &out));
    TEST_ASSERT_EQUAL_FLOAT(0.5f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float(".5", &out));
    TEST_ASSERT_EQUAL_FLOAT(0.5f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float("5.", &out));
    TEST_ASSERT_EQUAL_FLOAT(5.f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float("1.5e2", &out));
    TEST_ASSERT_EQUAL_FLOAT(150.f, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_float("25E-2", &out));
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.25f, out);

    out = 12.25f;
    TEST_ASSERT_FALSE(kek_cfg_parse_float(0, &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("1", 0));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float(".", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("-.", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("1.2.3", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("1e", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("1e+", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("1e50", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("nan", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_float("inf", &out));
    TEST_ASSERT_EQUAL_FLOAT(12.25f, out);
}

static void test_parse_bool(void) {
    int out = 5;

    TEST_ASSERT_TRUE(kek_cfg_parse_bool("1", &out));
    TEST_ASSERT_EQUAL_INT(1, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("0", &out));
    TEST_ASSERT_EQUAL_INT(0, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool(" True ", &out));
    TEST_ASSERT_EQUAL_INT(1, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("FALSE", &out));
    TEST_ASSERT_EQUAL_INT(0, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("on", &out));
    TEST_ASSERT_EQUAL_INT(1, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("OfF", &out));
    TEST_ASSERT_EQUAL_INT(0, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("YeS", &out));
    TEST_ASSERT_EQUAL_INT(1, out);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool("no", &out));
    TEST_ASSERT_EQUAL_INT(0, out);

    out = 5;
    TEST_ASSERT_FALSE(kek_cfg_parse_bool(0, &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_bool("1", 0));
    TEST_ASSERT_FALSE(kek_cfg_parse_bool("", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_bool("2", &out));
    TEST_ASSERT_FALSE(kek_cfg_parse_bool("maybe", &out));
    TEST_ASSERT_EQUAL_INT(5, out);
}

static void test_write_and_round_trip(void) {
    unsigned char buf[256];
    unsigned char small[8];
    KEK_MemoryFile files[2];
    KEK_MemoryAssetProvider prov;
    KEK_AssetStream stream;
    TestRecorder rec;
    int32_t iv = 0;
    float fv = 0.f;
    int bv = 0;

    memset(files, 0, sizeof(files));
    files[0].bytes = buf;
    files[0].capacity = sizeof(buf);
    files[1].bytes = small;
    files[1].capacity = sizeof(small);

    kek_asset_memory_init(&prov, 0, 0);
    kek_asset_memory_set_files(&prov, files, 2);

    TEST_ASSERT_TRUE(kek_asset_open_write(&prov.base, "out.cfg", &stream));
    TEST_ASSERT_TRUE(kek_cfg_write_section(&stream, "video"));
    TEST_ASSERT_TRUE(kek_cfg_write_str(&stream, "mode", "static"));
    TEST_ASSERT_TRUE(kek_cfg_write_int(&stream, "width", 320));
    TEST_ASSERT_TRUE(kek_cfg_write_int(&stream, "min", INT32_MIN));
    TEST_ASSERT_TRUE(kek_cfg_write_float(&stream, "gamma", 1.25f));
    TEST_ASSERT_TRUE(kek_cfg_write_float(&stream, "tiny", 0.0000125f));
    TEST_ASSERT_TRUE(kek_cfg_write_bool(&stream, "sky", 1));
    TEST_ASSERT_TRUE(kek_cfg_write_bool(&stream, "vsync", 0));
    TEST_ASSERT_FALSE(kek_cfg_write_float(&stream, "bad", NAN));
    TEST_ASSERT_FALSE(kek_cfg_write_section(&stream, ""));
    TEST_ASSERT_FALSE(kek_cfg_write_section(&stream, "a]b"));
    TEST_ASSERT_FALSE(kek_cfg_write_str(&stream, "a=b", "c"));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);

    memset(&rec, 0, sizeof(rec));
    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "out.cfg", record_cb_, &rec));
    TEST_ASSERT_EQUAL_INT(7, rec.count);
    TEST_ASSERT_EQUAL_STRING("video", rec.entries[0].section);
    TEST_ASSERT_EQUAL_STRING("mode", rec.entries[0].key);
    TEST_ASSERT_EQUAL_STRING("static", rec.entries[0].value);

    TEST_ASSERT_TRUE(kek_cfg_parse_int(rec.entries[1].value, &iv));
    TEST_ASSERT_EQUAL_INT32(320, iv);
    TEST_ASSERT_TRUE(kek_cfg_parse_int(rec.entries[2].value, &iv));
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, iv);
    TEST_ASSERT_TRUE(kek_cfg_parse_float(rec.entries[3].value, &fv));
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.25f, fv);
    TEST_ASSERT_TRUE(kek_cfg_parse_float(rec.entries[4].value, &fv));
    TEST_ASSERT_FLOAT_WITHIN(1e-7f, 0.0000125f, fv);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool(rec.entries[5].value, &bv));
    TEST_ASSERT_EQUAL_INT(1, bv);
    TEST_ASSERT_TRUE(kek_cfg_parse_bool(rec.entries[6].value, &bv));
    TEST_ASSERT_EQUAL_INT(0, bv);

    /* Short write returns 0 */
    TEST_ASSERT_TRUE(kek_asset_open_write(&prov.base, "small.cfg", &stream));
    TEST_ASSERT_FALSE(kek_cfg_write_str(&stream, "long_key", "long_value"));
    TEST_ASSERT_FALSE(kek_asset_flush(&stream));
    kek_asset_close(&stream);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_missing_and_empty_files);
    RUN_TEST(test_ini_sections_comments_crlf_and_trimming);
    RUN_TEST(test_malformed_and_overlong_lines_are_skipped_safely);
    RUN_TEST(test_parse_int);
    RUN_TEST(test_parse_float);
    RUN_TEST(test_parse_bool);
    RUN_TEST(test_write_and_round_trip);
    return UNITY_END();
}
