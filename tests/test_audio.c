/* Software mixer, [audio] settings, 3D spatialization, looping, voice
   stealing, and IMA-ADPCM decoding tests. */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_asset_memory.h"
#include "kek_audio.h"
#include "kek_cfg.h"
#include "test_support.h"

static KEK_engine e;
static KEK_Audio audio;

void setUp(void) {
    kek_test_init(&e);
    kek_audio_init(&audio, NULL);
}

void tearDown(void) {
    kek_audio_attach(&e, NULL);
}

static int16_t read_i16_le(const uint8_t* p) {
    uint16_t u = (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
    return (u >= 0x8000u) ? (int16_t)((int32_t)u - 65536) : (int16_t)u;
}

static KEK_Sound make_pcm16_sound(const uint8_t* bytes, uint32_t samples, uint16_t rate) {
    KEK_Sound s;
    memset(&s, 0, sizeof(s));
    strcpy(s.name, "pcm16");
    s.data = bytes;
    s.byte_size = samples * 2u;
    s.sample_count = samples;
    s.sample_rate = rate;
    s.codec = KEK_SOUND_PCM16;
    return s;
}

static void cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    KEK_AudioSettings* s = (KEK_AudioSettings*)ctx;
    (void)kek_audio_settings_read_entry(s, section, key, value);
}

static void assert_audio_settings_equal(const KEK_AudioSettings* a, const KEK_AudioSettings* b) {
    TEST_ASSERT_EQUAL_UINT8(a->enabled, b->enabled);
    TEST_ASSERT_EQUAL_UINT16(a->sample_rate, b->sample_rate);
    TEST_ASSERT_EQUAL_UINT8(a->channels, b->channels);
    TEST_ASSERT_EQUAL_UINT8(a->bits, b->bits);
    TEST_ASSERT_EQUAL_UINT8(a->max_voices, b->max_voices);
    TEST_ASSERT_EQUAL_UINT8(a->sfx_volume, b->sfx_volume);
    TEST_ASSERT_EQUAL_UINT8(a->music_volume, b->music_volume);
    TEST_ASSERT_EQUAL_STRING(a->blaster, b->blaster);
}

static void test_settings_defaults_version_and_ini_round_trip(void) {
    KEK_AudioSettings def = kek_audio_settings_default();
    KEK_AudioSettings got = kek_get_audio_settings(&e);
    KEK_AudioSettings bad, custom, parsed;
    unsigned char buf[256];
    KEK_MemoryFile file;
    KEK_MemoryAssetProvider prov;
    KEK_AssetStream stream;

    TEST_ASSERT_EQUAL_UINT8(1u, def.enabled);
    TEST_ASSERT_EQUAL_UINT16(22050u, def.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(2u, def.channels);
    TEST_ASSERT_EQUAL_UINT8(16u, def.bits);
    TEST_ASSERT_EQUAL_UINT8(16u, def.max_voices);
    TEST_ASSERT_EQUAL_UINT8(80u, def.sfx_volume);
    TEST_ASSERT_EQUAL_UINT8(70u, def.music_volume);
    TEST_ASSERT_EQUAL_STRING("", def.blaster);
    assert_audio_settings_equal(&def, &got);

    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_settings_version(NULL));
    TEST_ASSERT_EQUAL_UINT32(1u, kek_audio_settings_version(&e));

    kek_audio_attach(&e, &audio);
    TEST_ASSERT_EQUAL_PTR(&audio, e.audio);

    bad.enabled = 42u;
    bad.sample_rate = 44100u;
    bad.channels = 5u;
    bad.bits = 24u;
    bad.max_voices = 99u;
    bad.sfx_volume = 150u;
    bad.music_volume = 200u;
    memset(bad.blaster, 'x', sizeof(bad.blaster)); /* no terminator */
    kek_set_audio_settings(&e, &bad);
    TEST_ASSERT_EQUAL_UINT32(2u, kek_audio_settings_version(&e));
    got = kek_get_audio_settings(&e);
    TEST_ASSERT_EQUAL_UINT8(1u, got.enabled);
    TEST_ASSERT_EQUAL_UINT16(22050u, got.sample_rate);
    TEST_ASSERT_EQUAL_UINT8(2u, got.channels);
    TEST_ASSERT_EQUAL_UINT8(16u, got.bits);
    TEST_ASSERT_EQUAL_UINT8(KEK_AUDIO_VOICES_MAX, got.max_voices);
    TEST_ASSERT_EQUAL_UINT8(100u, got.sfx_volume);
    TEST_ASSERT_EQUAL_UINT8(100u, got.music_volume);
    TEST_ASSERT_EQUAL_UINT(KEK_AUDIO_BLASTER_MAX - 1u, strlen(got.blaster));
    assert_audio_settings_equal(&got, &audio.settings);

    custom.enabled = 0u;
    custom.sample_rate = 11025u;
    custom.channels = 1u;
    custom.bits = 8u;
    custom.max_voices = 6u;
    custom.sfx_volume = 45u;
    custom.music_volume = 35u;
    memset(custom.blaster, 0, sizeof(custom.blaster));
    strcpy(custom.blaster, "A220 I5 D1 H5 T6");

    memset(&file, 0, sizeof(file));
    file.bytes = buf;
    file.capacity = sizeof(buf);
    kek_asset_memory_init(&prov, NULL, 0u);
    kek_asset_memory_set_files(&prov, &file, 1u);

    TEST_ASSERT_TRUE(kek_asset_open_write(&prov.base, "kek.cfg", &stream));
    TEST_ASSERT_TRUE(kek_audio_settings_write(&stream, &custom));
    TEST_ASSERT_TRUE(kek_asset_flush(&stream));
    kek_asset_close(&stream);

    parsed = kek_audio_settings_default();
    TEST_ASSERT_TRUE(kek_cfg_read(&prov.base, "kek.cfg", cfg_cb_, &parsed));
    assert_audio_settings_equal(&custom, &parsed);

    /* The blaster string survives a write/read, and an empty one reads back
       as empty rather than keeping the old text. */
    TEST_ASSERT_TRUE(kek_audio_settings_read_entry(&parsed, "audio", "blaster", "  A240 I7  "));
    TEST_ASSERT_EQUAL_STRING("A240 I7", parsed.blaster);
    TEST_ASSERT_TRUE(kek_audio_settings_read_entry(&parsed, "audio", "blaster", ""));
    TEST_ASSERT_EQUAL_STRING("", parsed.blaster);
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "blaster",
                                                    "0123456789012345678901234567890123456789"));
    TEST_ASSERT_EQUAL_STRING("", parsed.blaster);

    /* channels accepts numeric 1|2 and stereo|mono */
    TEST_ASSERT_TRUE(kek_audio_settings_read_entry(&parsed, "audio", "channels", "2"));
    TEST_ASSERT_EQUAL_UINT8(2u, parsed.channels);
    TEST_ASSERT_TRUE(kek_audio_settings_read_entry(&parsed, "audio", "channels", "1"));
    TEST_ASSERT_EQUAL_UINT8(1u, parsed.channels);
    TEST_ASSERT_TRUE(kek_audio_settings_read_entry(&parsed, "audio", "channels", "stereo"));
    TEST_ASSERT_EQUAL_UINT8(2u, parsed.channels);

    /* Invalid keys/sections/values leave struct untouched */
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "video", "enabled", "1"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "rate", "48000"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "bits", "24"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "channels", "quad"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "voices", "0"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "sfx_volume", "101"));
    TEST_ASSERT_FALSE(kek_audio_settings_read_entry(&parsed, "audio", "music_volume", "-1"));
}

static void test_null_safety(void) {
    uint8_t buf[16];
    KEK_camera cam = KEK_DEFAULT_CAMERA;

    kek_audio_init(NULL, NULL);
    kek_audio_configure(NULL, NULL);
    kek_audio_attach(NULL, &audio);
    kek_audio_set_listener(NULL, (KEK_FVec3){0.f, 0.f, 0.f}, (KEK_FVec3){0.f, 0.f, 1.f}, (KEK_FVec3){1.f, 0.f, 0.f});
    kek_audio_set_listener_camera(NULL, &cam);
    kek_audio_set_listener_camera(&audio, NULL);
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_play(NULL, NULL, 1.f, 0.f, 1.f, 0));
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_play_3d(&audio, NULL, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f, 16.f, 1.f, 0));
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_play_bank(&audio, NULL, "x", 1.f, 0.f, 1.f));
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_play_bank_3d(&audio, NULL, "x", (KEK_FVec3){0.f, 0.f, 0.f}, 1.f, 16.f, 1.f));
    kek_audio_stop(NULL, 1u);
    kek_audio_stop(&audio, 0u);
    kek_audio_stop_all(NULL);
    TEST_ASSERT_FALSE(kek_audio_is_playing(NULL, 1u));
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_active_voices(NULL));
    kek_audio_mix(NULL, buf, 4u);
    kek_audio_mix(&audio, NULL, 4u);
    kek_audio_mix(&audio, buf, 0u);
    kek_audio_skip(NULL, 4u);
    kek_audio_skip(&audio, 0u);
}

static void test_codecs_formats_panning_resampling_and_mute(void) {
    /* PCM8: [128, 255, 0, 128] -> [0, 32512, -32768, 0] */
    static const uint8_t pcm8_bytes[4] = { 128u, 255u, 0u, 128u };
    /* PCM16: [0, 16384, -16384, 8192] */
    static const uint8_t pcm16_bytes[8] = {
        0x00u, 0x00u, 0x00u, 0x40u, 0x00u, 0xC0u, 0x00u, 0x20u
    };
    /* IMA-ADPCM: 4 samples -> initial_pred=1000, step_idx=20, reserved=0, nibbles 0x7, 0x1, 0xA */
    static const uint8_t adpcm_bytes[6] = { 0xE8u, 0x03u, 20u, 0u, 0x17u, 0x0Au };

    KEK_Sound s8, s16, sadp;
    KEK_AudioSettings cfg = kek_audio_settings_default();
    uint8_t out[64];
    KEK_VoiceHandle h;

    cfg.sfx_volume = 100u;
    cfg.sample_rate = 22050u;
    cfg.channels = 2u;
    cfg.bits = 16u;
    kek_audio_init(&audio, &cfg);

    memset(&s8, 0, sizeof(s8));
    s8.data = pcm8_bytes;
    s8.byte_size = sizeof(pcm8_bytes);
    s8.sample_count = 4u;
    s8.sample_rate = 22050u;
    s8.codec = KEK_SOUND_PCM8;

    /* Hard right pan (+1.0): left == 0, right == decoded PCM8 */
    h = kek_audio_play(&audio, &s8, 1.f, 1.f, 1.f, 0);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h));
    kek_audio_mix(&audio, out, 4u);
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, h));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 0));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 2));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 4));
    TEST_ASSERT_EQUAL_INT16(32512, read_i16_le(out + 6));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 8));
    TEST_ASSERT_EQUAL_INT16(-32768, read_i16_le(out + 10));

    /* Stereo 8-bit unsigned output with hard left pan (-1.0) on PCM16 */
    cfg.bits = 8u;
    kek_audio_configure(&audio, &cfg);
    s16 = make_pcm16_sound(pcm16_bytes, 4u, 22050u);
    (void)kek_audio_play(&audio, &s16, 1.f, -1.f, 1.f, 0);
    kek_audio_mix(&audio, out, 4u);
    /* Sample 1: L=+16384 -> (16384+32768)>>8 = 192, R=0 -> 128 */
    TEST_ASSERT_EQUAL_UINT8(128u, out[0]);
    TEST_ASSERT_EQUAL_UINT8(128u, out[1]);
    TEST_ASSERT_EQUAL_UINT8(192u, out[2]);
    TEST_ASSERT_EQUAL_UINT8(128u, out[3]);
    /* Sample 2: L=-16384 -> (16384)>>8 = 64 */
    TEST_ASSERT_EQUAL_UINT8(64u, out[4]);
    TEST_ASSERT_EQUAL_UINT8(128u, out[5]);

    /* Mono 8-bit & Mono 16-bit */
    cfg.channels = 1u;
    kek_audio_configure(&audio, &cfg);
    (void)kek_audio_play(&audio, &s16, 1.f, 1.f, 1.f, 0);
    kek_audio_mix(&audio, out, 4u);
    TEST_ASSERT_EQUAL_UINT8(192u, out[1]);
    TEST_ASSERT_EQUAL_UINT8(64u, out[2]);

    cfg.bits = 16u;
    kek_audio_configure(&audio, &cfg);
    /* Resampling: 11025 Hz into 22050 Hz output duplicates each sample */
    s16.sample_rate = 11025u;
    (void)kek_audio_play(&audio, &s16, 1.f, 0.f, 1.f, 0);
    kek_audio_mix(&audio, out, 8u);
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 0));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 2));
    TEST_ASSERT_EQUAL_INT16(16384, read_i16_le(out + 4));
    TEST_ASSERT_EQUAL_INT16(16384, read_i16_le(out + 6));
    TEST_ASSERT_EQUAL_INT16(-16384, read_i16_le(out + 8));
    TEST_ASSERT_EQUAL_INT16(-16384, read_i16_le(out + 10));

    /* Pitch = 2.0 on 22050 Hz sound skips every other sample */
    s16.sample_rate = 22050u;
    (void)kek_audio_play(&audio, &s16, 1.f, 0.f, 2.f, 0);
    kek_audio_mix(&audio, out, 2u);
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 0));
    TEST_ASSERT_EQUAL_INT16(-16384, read_i16_le(out + 2));
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_active_voices(&audio));

    /* IMA-ADPCM decoding & looping wrap */
    memset(&sadp, 0, sizeof(sadp));
    sadp.data = adpcm_bytes;
    sadp.byte_size = sizeof(adpcm_bytes);
    sadp.sample_count = 4u;
    sadp.sample_rate = 22050u;
    sadp.codec = KEK_SOUND_IMA_ADPCM;
    h = kek_audio_play(&audio, &sadp, 1.f, 0.f, 1.f, 1);
    kek_audio_mix(&audio, out, 8u);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h));
    /* Sample 0 and sample 4 (wrapped) must both match initial_predictor == 1000 */
    TEST_ASSERT_EQUAL_INT16(1000, read_i16_le(out + 0));
    TEST_ASSERT_EQUAL_INT16(1000, read_i16_le(out + 8));
    /* Samples 1..3 must repeat identically on second loop */
    TEST_ASSERT_EQUAL_INT16(read_i16_le(out + 2), read_i16_le(out + 10));
    TEST_ASSERT_EQUAL_INT16(read_i16_le(out + 4), read_i16_le(out + 12));
    TEST_ASSERT_EQUAL_INT16(read_i16_le(out + 6), read_i16_le(out + 14));
    kek_audio_stop(&audio, h);

    /* Disabled audio fills exact silence and still expires non-looping voices */
    cfg.enabled = 0u;
    cfg.channels = 2u;
    cfg.bits = 16u;
    kek_audio_configure(&audio, &cfg);
    h = kek_audio_play(&audio, &s16, 1.f, 0.f, 1.f, 0);
    memset(out, 0x55, 16u);
    kek_audio_mix(&audio, out, 4u);
    for (size_t i = 0; i < 16u; ++i) {
        TEST_ASSERT_EQUAL_UINT8(0u, out[i]);
    }
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, h));

    cfg.bits = 8u;
    kek_audio_configure(&audio, &cfg);
    kek_audio_mix(&audio, out, 4u);
    for (size_t i = 0; i < 8u; ++i) {
        TEST_ASSERT_EQUAL_UINT8(128u, out[i]);
    }
}

static void test_3d_spatialization_rolloff_and_listener_turn(void) {
    static const uint8_t dc_bytes[8] = {
        0x00u, 0x40u, 0x00u, 0x40u, 0x00u, 0x40u, 0x00u, 0x40u
    };
    KEK_Sound s = make_pcm16_sound(dc_bytes, 4u, 22050u);
    KEK_AudioSettings cfg = kek_audio_settings_default();
    KEK_camera cam = KEK_DEFAULT_CAMERA;
    uint8_t out[16];
    KEK_VoiceHandle h;
    int16_t l, r;

    cfg.sfx_volume = 100u;
    kek_audio_init(&audio, &cfg);
    kek_audio_set_listener_camera(&audio, &cam);

    /* +X at yaw 0 pans to the RIGHT channel */
    h = kek_audio_play_3d(&audio, &s, (KEK_FVec3){ 4.f, 0.f, 0.f }, 1.f, 16.f, 1.f, 0);
    TEST_ASSERT_NOT_EQUAL(0u, h);
    kek_audio_mix(&audio, out, 1u);
    l = read_i16_le(out + 0);
    r = read_i16_le(out + 2);
    TEST_ASSERT_EQUAL_INT16(0, l);
    TEST_ASSERT_EQUAL_INT16(12288, r); /* 16384 * (1 - 4/16) = 12288 */
    kek_audio_stop_all(&audio);

    /* -X at yaw 0 pans to the LEFT channel */
    (void)kek_audio_play_3d(&audio, &s, (KEK_FVec3){ -4.f, 0.f, 0.f }, 1.f, 16.f, 1.f, 0);
    kek_audio_mix(&audio, out, 1u);
    l = read_i16_le(out + 0);
    r = read_i16_le(out + 2);
    TEST_ASSERT_EQUAL_INT16(12288, l);
    TEST_ASSERT_EQUAL_INT16(0, r);
    kek_audio_stop_all(&audio);

    /* Smooth pan attenuation within 0.5 units of listener */
    (void)kek_audio_play_3d(&audio, &s, (KEK_FVec3){ 0.25f, 0.f, 0.f }, 1.f, 0.f, 1.f, 0);
    kek_audio_mix(&audio, out, 1u);
    l = read_i16_le(out + 0);
    r = read_i16_le(out + 2);
    TEST_ASSERT_TRUE(l > 0);
    TEST_ASSERT_TRUE(r > l);
    kek_audio_stop_all(&audio);

    /* Non-looping 3D beyond max_dist takes no voice */
    h = kek_audio_play_3d(&audio, &s, (KEK_FVec3){ 20.f, 0.f, 0.f }, 1.f, 16.f, 1.f, 0);
    TEST_ASSERT_EQUAL_UINT32(0u, h);
    TEST_ASSERT_EQUAL_UINT32(0u, kek_audio_active_voices(&audio));

    /* Looping 3D beyond max_dist stays active at 0 gain and recomputes when listener approaches */
    h = kek_audio_play_3d(&audio, &s, (KEK_FVec3){ 20.f, 0.f, 0.f }, 1.f, 16.f, 1.f, 1);
    TEST_ASSERT_NOT_EQUAL(0u, h);
    kek_audio_mix(&audio, out, 1u);
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 0));
    TEST_ASSERT_EQUAL_INT16(0, read_i16_le(out + 2));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h));

    /* Move listener to (16, 0, 0) and turn 180 deg around Y (now +X in world is -right, i.e. LEFT!) */
    cam.position = (KEK_FVec3){ 16.f, 0.f, 0.f };
    cam.rotation = (KEK_FVec3){ 0.f, 3.14159265f, 0.f };
    kek_audio_set_listener_camera(&audio, &cam);
    kek_audio_mix(&audio, out, 1u);
    l = read_i16_le(out + 0);
    r = read_i16_le(out + 2);
    TEST_ASSERT_TRUE(l > 10000);
    TEST_ASSERT_LESS_THAN_INT16(64, r);
}

static void test_handles_stealing_and_clamping(void) {
    static const uint8_t max_pos_bytes[8] = {
        0xFFu, 0x7Fu, 0xFFu, 0x7Fu, 0xFFu, 0x7Fu, 0xFFu, 0x7Fu
    };
    KEK_Sound s = make_pcm16_sound(max_pos_bytes, 4u, 22050u);
    KEK_AudioSettings cfg = kek_audio_settings_default();
    KEK_VoiceHandle h1, h2, h3, h_loop;
    uint8_t out[16];

    cfg.sfx_volume = 100u;
    cfg.max_voices = 2u;
    cfg.channels = 1u;
    cfg.bits = 16u;
    kek_audio_init(&audio, &cfg);

    /* Stale handle safety after slot reuse */
    h1 = kek_audio_play(&audio, &s, 0.8f, 0.f, 1.f, 0);
    kek_audio_stop(&audio, h1);
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, h1));
    h2 = kek_audio_play(&audio, &s, 0.8f, 0.f, 1.f, 0);
    kek_audio_stop(&audio, h1); /* expired handle must NOT stop h2 */
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h2));
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, h2 | 0x01000000u));
    kek_audio_stop(&audio, h2 | 0x01000000u);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h2));
    kek_audio_stop_all(&audio);

    /* Voice stealing prefers lowest-audibility non-looping over looping */
    h_loop = kek_audio_play(&audio, &s, 0.1f, 0.f, 1.f, 1);
    h1 = kek_audio_play(&audio, &s, 0.3f, 0.f, 1.f, 0);
    h3 = kek_audio_play(&audio, &s, 0.9f, 0.f, 1.f, 0);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h_loop));
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, h1));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, h3));
    TEST_ASSERT_EQUAL_UINT32(2u, kek_audio_active_voices(&audio));
    kek_audio_stop_all(&audio);

    /* Accumulator saturation / clamping in 16-bit and 8-bit */
    (void)kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 0);
    (void)kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 0);
    kek_audio_mix(&audio, out, 1u);
    TEST_ASSERT_EQUAL_INT16(32767, read_i16_le(out));

    cfg.bits = 8u;
    kek_audio_configure(&audio, &cfg);
    (void)kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 0);
    (void)kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 0);
    kek_audio_mix(&audio, out, 1u);
    TEST_ASSERT_EQUAL_UINT8(255u, out[0]);
}

static void test_skip_advances_voices_identically_to_mix(void) {
    static const uint8_t pcm8_bytes[8] = { 128u, 160u, 200u, 250u, 100u, 40u, 10u, 128u };
    static const uint8_t pcm16_bytes[16] = {
        0x00u, 0x10u, 0x00u, 0x20u, 0x00u, 0x30u, 0x00u, 0x40u,
        0x00u, 0xD0u, 0x00u, 0xE0u, 0x00u, 0xF0u, 0x00u, 0x08u
    };
    /* IMA-ADPCM: 8 samples -> initial_pred=500, step_idx=15, reserved=0, 4 nibble bytes */
    static const uint8_t adpcm_bytes[8] = {
        0xF4u, 0x01u, 15u, 0u, 0x37u, 0xA2u, 0x5Cu, 0x18u
    };
    static KEK_Audio ref_audio;
    static KEK_Audio skip_audio;
    static uint8_t ref_discard[600u * 4u];
    static uint8_t ref_tail[64u * 4u];
    static uint8_t skip_tail[64u * 4u];
    KEK_Sound s8, s16, sadp;
    KEK_AudioSettings cfg = kek_audio_settings_default();
    KEK_VoiceHandle h_ref_oneshot, h_skip_oneshot;
    KEK_VoiceHandle h_ref_loop, h_skip_loop;
    KEK_VoiceHandle h_ref_adp, h_skip_adp;

    cfg.sfx_volume = 100u;
    cfg.sample_rate = 22050u;
    cfg.channels = 2u;
    cfg.bits = 16u;
    kek_audio_init(&ref_audio, &cfg);
    kek_audio_init(&skip_audio, &cfg);

    memset(&s8, 0, sizeof(s8));
    s8.data = pcm8_bytes;
    s8.byte_size = sizeof(pcm8_bytes);
    s8.sample_count = 8u;
    s8.sample_rate = 22050u;
    s8.codec = KEK_SOUND_PCM8;

    s16 = make_pcm16_sound(pcm16_bytes, 8u, 11025u);

    memset(&sadp, 0, sizeof(sadp));
    sadp.data = adpcm_bytes;
    sadp.byte_size = sizeof(adpcm_bytes);
    sadp.sample_count = 8u;
    sadp.sample_rate = 22050u;
    sadp.codec = KEK_SOUND_IMA_ADPCM;

    /* Non-looping PCM8 (expires during skip), looping resampled PCM16, looping ADPCM */
    h_ref_oneshot = kek_audio_play(&ref_audio, &s8, 0.8f, -0.5f, 1.f, 0);
    h_skip_oneshot = kek_audio_play(&skip_audio, &s8, 0.8f, -0.5f, 1.f, 0);
    h_ref_loop = kek_audio_play(&ref_audio, &s16, 0.6f, 0.4f, 1.3f, 1);
    h_skip_loop = kek_audio_play(&skip_audio, &s16, 0.6f, 0.4f, 1.3f, 1);
    h_ref_adp = kek_audio_play(&ref_audio, &sadp, 0.7f, 0.f, 1.f, 1);
    h_skip_adp = kek_audio_play(&skip_audio, &sadp, 0.7f, 0.f, 1.f, 1);

    /* Advance 3 frames in common, then skip 517 frames (crossing chunk and loop wraps). */
    kek_audio_mix(&ref_audio, ref_discard, 3u);
    kek_audio_mix(&skip_audio, ref_discard, 3u);

    kek_audio_mix(&ref_audio, ref_discard, 517u);
    kek_audio_skip(&skip_audio, 200u);
    kek_audio_skip(&skip_audio, 317u);

    TEST_ASSERT_FALSE(kek_audio_is_playing(&ref_audio, h_ref_oneshot));
    TEST_ASSERT_FALSE(kek_audio_is_playing(&skip_audio, h_skip_oneshot));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&ref_audio, h_ref_loop));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&skip_audio, h_skip_loop));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&ref_audio, h_ref_adp));
    TEST_ASSERT_TRUE(kek_audio_is_playing(&skip_audio, h_skip_adp));

    kek_audio_mix(&ref_audio, ref_tail, 64u);
    kek_audio_mix(&skip_audio, skip_tail, 64u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_tail, skip_tail, sizeof(ref_tail));

    /* Skipping while muted advances identically to unmuted skipping. */
    cfg.enabled = 0u;
    kek_audio_configure(&skip_audio, &cfg);
    kek_audio_mix(&ref_audio, ref_discard, 100u);
    kek_audio_skip(&skip_audio, 100u);
    cfg.enabled = 1u;
    kek_audio_configure(&skip_audio, &cfg);
    kek_audio_mix(&ref_audio, ref_tail, 64u);
    kek_audio_mix(&skip_audio, skip_tail, 64u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_tail, skip_tail, sizeof(ref_tail));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_settings_defaults_version_and_ini_round_trip);
    RUN_TEST(test_null_safety);
    RUN_TEST(test_codecs_formats_panning_resampling_and_mute);
    RUN_TEST(test_3d_spatialization_rolloff_and_listener_turn);
    RUN_TEST(test_handles_stealing_and_clamping);
    RUN_TEST(test_skip_advances_voices_identically_to_mix);
    return UNITY_END();
}
