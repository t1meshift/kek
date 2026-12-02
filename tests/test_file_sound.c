/* The KSB sound bank loader, through the in-memory asset provider.
   Verifies valid PCM8 / PCM16 / IMA-ADPCM loading, lookup, arena mark
   auto-stop of active voices, and zero arena leaks on every failure mode. */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_audio.h"
#include "kek_file_sound.h"
#include "test_support.h"

#define KSB_HEADER_SIZE 16u
#define KSB_ENTRY_SIZE 32u

static KEK_engine e;
static KEK_Audio audio;
static KEK_TestFile file;
static KEK_MemoryAsset assets[2];
static KEK_MemoryAssetProvider provider;
static KEK_SoundBank bank;
static size_t free_bytes;

static void put_u32(KEK_TestFile* f, uint32_t v) {
    kek_test_file_u16(f, (uint16_t)(v & 0xFFFFu));
    kek_test_file_u16(f, (uint16_t)(v >> 16));
}

static void patch_u32(KEK_TestFile* f, size_t off, uint32_t v) {
    kek_test_file_patch_u16(f, off, (uint16_t)(v & 0xFFFFu));
    kek_test_file_patch_u16(f, off + 2u, (uint16_t)(v >> 16));
}

static void put_name(const char* name) {
    char padded[16];
    memset(padded, 0, sizeof(padded));
    strncpy(padded, name, sizeof(padded) - 1u);
    kek_test_file_bytes(&file, padded, sizeof(padded));
}

static void put_entry(const char* name, uint32_t offset, uint32_t bytes, uint32_t samples,
                      uint16_t rate, uint8_t codec, uint8_t flags) {
    put_name(name);
    put_u32(&file, offset);
    put_u32(&file, bytes);
    put_u32(&file, samples);
    kek_test_file_u16(&file, rate);
    kek_test_file_u8(&file, codec);
    kek_test_file_u8(&file, flags);
}

static void build_good_bank(void) {
    static const uint8_t pcm8_data[4] = { 128u, 255u, 0u, 128u };
    static const int16_t pcm16_vals[3] = { 1000, -2000, 3000 };
    /* IMA-ADPCM: 5 samples -> 4-byte header + 2 nibble bytes (4 nibbles) = 6 bytes */
    static const uint8_t adpcm_data[6] = { 0x00u, 0x10u, 10u, 0u, 0x31u, 0x92u };

    kek_test_file_clear(&file);
    kek_test_file_bytes(&file, "KSND", 4u);
    kek_test_file_u16(&file, 1u);
    kek_test_file_u16(&file, 3u);
    put_u32(&file, 4u + 6u + 6u);
    put_u32(&file, 0u);

    put_entry("p8", 0u, 4u, 4u, 11025u, KEK_SOUND_PCM8, 0u);
    put_entry("p16", 4u, 6u, 3u, 22050u, KEK_SOUND_PCM16, KEK_SOUND_FLAG_LOOP);
    put_entry("adp", 10u, 6u, 5u, 11025u, KEK_SOUND_IMA_ADPCM, 0u);

    kek_test_file_bytes(&file, pcm8_data, sizeof(pcm8_data));
    for (size_t i = 0; i < 3u; ++i) {
        kek_test_file_u16(&file, (uint16_t)pcm16_vals[i]);
    }
    kek_test_file_bytes(&file, adpcm_data, sizeof(adpcm_data));
}

static void bind_file(void) {
    assets[0].path = "bank.ksb";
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
    memset(&bank, 0, sizeof(bank));
}

void tearDown(void) {
    kek_audio_attach(&e, NULL);
}

static void test_loads_valid_bank_and_releases_with_arena_mark(void) {
    static const uint8_t static_pcm[4] = { 128u, 160u, 96u, 128u };
    KEK_Sound caller_sound;
    KEK_ArenaMark mark;
    KEK_VoiceHandle bank_voice;
    KEK_VoiceHandle static_voice;
    const KEK_Sound* s16;

    build_good_bank();
    bind_file();

    mark = kek_arena_mark(&e);
    TEST_ASSERT_EQUAL_INT(KEK_FILESOUND_OK, kek_file_sound_load(&e, "bank.ksb", &bank));
    TEST_ASSERT_EQUAL_UINT16(3u, bank.sounds_count);
    TEST_ASSERT_NOT_NULL(bank.data);
    TEST_ASSERT_TRUE(bank.arena_block != 0u);
    TEST_ASSERT_LESS_THAN_size_t(free_bytes, kek_arena_available(&e));

    TEST_ASSERT_EQUAL_INT(0, kek_sound_bank_find(&bank, "p8"));
    TEST_ASSERT_EQUAL_INT(1, kek_sound_bank_find(&bank, "p16"));
    TEST_ASSERT_EQUAL_INT(2, kek_sound_bank_find(&bank, "adp"));
    TEST_ASSERT_EQUAL_INT(-1, kek_sound_bank_find(&bank, "missing"));

    s16 = kek_sound_bank_get(&bank, 1);
    TEST_ASSERT_NOT_NULL(s16);
    TEST_ASSERT_EQUAL_UINT8(KEK_SOUND_PCM16, s16->codec);
    TEST_ASSERT_EQUAL_UINT8(KEK_SOUND_FLAG_LOOP, s16->flags);
    TEST_ASSERT_EQUAL_size_t(bank.arena_block, s16->arena_block);
    TEST_ASSERT_NULL(kek_sound_bank_get(&bank, -1));
    TEST_ASSERT_NULL(kek_sound_bank_get(&bank, 3));

    memset(&caller_sound, 0, sizeof(caller_sound));
    caller_sound.data = static_pcm;
    caller_sound.byte_size = sizeof(static_pcm);
    caller_sound.sample_count = 4u;
    caller_sound.sample_rate = 11025u;
    caller_sound.codec = KEK_SOUND_PCM8;

    bank_voice = kek_audio_play_bank(&audio, &bank, "p16", 1.f, 0.f, 1.f);
    static_voice = kek_audio_play(&audio, &caller_sound, 1.f, 0.f, 1.f, 1);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, bank_voice));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, static_voice));
    TEST_ASSERT_EQUAL_UINT32(2u, kek_audio_active_voices(&audio));

    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, bank_voice));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, static_voice));
    TEST_ASSERT_EQUAL_UINT32(1u, kek_audio_active_voices(&audio));
}

static void assert_refused_cleanly(KEK_FileSoundError expected) {
    /* Poison bank first so we also prove failed load clears *bank. */
    bank.sounds_count = 9u;
    TEST_ASSERT_EQUAL_INT(expected, kek_file_sound_load(&e, "bank.ksb", &bank));
    TEST_ASSERT_EQUAL_UINT16(0u, bank.sounds_count);
    TEST_ASSERT_NULL(bank.data);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

static void test_refuses_bad_headers_without_leaking(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILESOUND_NO_FILE, kek_file_sound_load(&e, "bank.ksb", NULL));
    TEST_ASSERT_EQUAL_INT(KEK_FILESOUND_NO_FILE, kek_file_sound_load(NULL, "bank.ksb", &bank));
    TEST_ASSERT_EQUAL_INT(KEK_FILESOUND_NO_FILE, kek_file_sound_load(&e, NULL, &bank));
    TEST_ASSERT_EQUAL_INT(KEK_FILESOUND_NO_FILE, kek_file_sound_load(&e, "missing.ksb", &bank));

    build_good_bank();
    file.size = 8u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_TRUNCATED);

    build_good_bank();
    file.bytes[0] = 'X';
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);

    build_good_bank();
    kek_test_file_patch_u16(&file, 4u, 2u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);

    build_good_bank();
    kek_test_file_patch_u16(&file, 6u, 0u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);

    build_good_bank();
    kek_test_file_patch_u16(&file, 6u, KEK_SOUND_BANK_MAX + 1u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);

    build_good_bank();
    patch_u32(&file, 8u, 0u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);

    build_good_bank();
    patch_u32(&file, 12u, 1u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_HEADER);
}

static void test_refuses_bad_entries_truncation_and_oom(void) {
    /* Truncated inside entry table */
    build_good_bank();
    file.size = KSB_HEADER_SIZE + KSB_ENTRY_SIZE;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_TRUNCATED);

    /* Empty name */
    build_good_bank();
    file.bytes[KSB_HEADER_SIZE] = '\0';
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Unterminated name */
    build_good_bank();
    memset(file.bytes + KSB_HEADER_SIZE, 'a', 16u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Duplicate name */
    build_good_bank();
    memcpy(file.bytes + KSB_HEADER_SIZE + KSB_ENTRY_SIZE, file.bytes + KSB_HEADER_SIZE, 16u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Zero sample_count */
    build_good_bank();
    patch_u32(&file, KSB_HEADER_SIZE + 24u, 0u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Sample rate out of 4000..48000 */
    build_good_bank();
    kek_test_file_patch_u16(&file, KSB_HEADER_SIZE + 28u, 3999u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    build_good_bank();
    kek_test_file_patch_u16(&file, KSB_HEADER_SIZE + 28u, 48001u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Invalid codec */
    build_good_bank();
    file.bytes[KSB_HEADER_SIZE + 30u] = 3u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Invalid flags */
    build_good_bank();
    file.bytes[KSB_HEADER_SIZE + 31u] = 2u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* PCM8 byte_size mismatch */
    build_good_bank();
    patch_u32(&file, KSB_HEADER_SIZE + 20u, 3u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* PCM16 overflow / mismatch */
    build_good_bank();
    patch_u32(&file, KSB_HEADER_SIZE + KSB_ENTRY_SIZE + 24u, 0x80000001u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* ADPCM byte_size mismatch */
    build_good_bank();
    patch_u32(&file, KSB_HEADER_SIZE + 2u * KSB_ENTRY_SIZE + 20u, 7u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Out-of-bounds offset + size */
    build_good_bank();
    patch_u32(&file, KSB_HEADER_SIZE + 16u, 15u);
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Truncated payload */
    build_good_bank();
    file.size -= 1u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_TRUNCATED);

    /* Bad ADPCM header after arena alloc must free block cleanly */
    build_good_bank();
    file.bytes[KSB_HEADER_SIZE + 3u * KSB_ENTRY_SIZE + 10u + 2u] = 89u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    build_good_bank();
    file.bytes[KSB_HEADER_SIZE + 3u * KSB_ENTRY_SIZE + 10u + 3u] = 1u;
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_BAD_ENTRY);

    /* Insufficient arena */
    kek_test_init_arena(&e, 4u);
    free_bytes = kek_arena_available(&e);
    build_good_bank();
    bind_file();
    assert_refused_cleanly(KEK_FILESOUND_NO_MEMORY);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_loads_valid_bank_and_releases_with_arena_mark);
    RUN_TEST(test_refuses_bad_headers_without_leaking);
    RUN_TEST(test_refuses_bad_entries_truncation_and_oom);
    return UNITY_END();
}
