/* Deterministic coverage of DOS Sound Blaster DMA ring resync accounting
   (template/platform/dos/platform_dos_sb_ring.h) and end-to-end tempo lock
   with kek_audio_skip() + kek_audio_mix(). */

#include <string.h>
#include "unity.h"
#include "kek_audio.h"
#include "kek_music.h"
#include "platform_dos_sb_ring.h"

/* Same ring sizing constants as template/platform/dos/platform_dos_sb.c. */
#define SB16_22K_RING_BYTES 32768u
#define SB16_22K_FRAME_BYTES 4u
#define SB16_22K_GUARD_BYTES (132u * 4u)
#define SB16_22K_RATE 22050u

#define SB16_11K_RING_BYTES 16384u
#define SB16_11K_FRAME_BYTES 4u
#define SB16_11K_GUARD_BYTES (66u * 4u)
#define SB16_11K_RATE 11025u

#define SBPRO_11K_RING_BYTES 4096u
#define SBPRO_11K_FRAME_BYTES 1u
#define SBPRO_11K_GUARD_BYTES 66u
#define SBPRO_11K_RATE 11025u

#define SBPRO_22K_RING_BYTES 8192u
#define SBPRO_22K_FRAME_BYTES 1u
#define SBPRO_22K_GUARD_BYTES 132u
#define SBPRO_22K_RATE 22050u

static KEK_Audio ref_audio;
static KEK_Audio dos_audio;
static KEK_Song song;
static KEK_SongCell cells[2u * KEK_SONG_ROWS * 4u];
static int8_t wave[32];
static uint8_t dma_ring[SB16_22K_RING_BYTES];
static uint8_t sentinel_copy[SB16_22K_RING_BYTES];
static uint8_t ref_stream[65536u * 4u];

void setUp(void) {
    for (uint32_t i = 0u; i < 32u; ++i) {
        wave[i] = (int8_t)(i < 16u ? 96 : -96);
    }
    memset(cells, 0, sizeof(cells));
    memset(&song, 0, sizeof(song));
    song.channels = 4u;
    song.samples_count = 1u;
    song.orders_count = 2u;
    song.patterns_count = 2u;
    song.orders[0] = 0u;
    song.orders[1] = 1u;
    song.cells = cells;
    song.samples[0].data = wave;
    song.samples[0].length = 32u;
    song.samples[0].loop_start = 0u;
    song.samples[0].loop_length = 32u;
    song.samples[0].volume = 64u;

    /* Notes and effects across rows so any tempo drift changes output bytes. */
    cells[0u].note = 13u;
    cells[0u].sample = 1u;
    cells[0u].effect = 0u;
    cells[0u].param = 0x37u;
    cells[4u + 1u].note = 17u;
    cells[4u + 1u].sample = 1u;
    cells[4u + 1u].effect = 4u;
    cells[4u + 1u].param = 0x4Fu;
    cells[8u + 2u].note = 25u;
    cells[8u + 2u].sample = 1u;
    cells[8u + 2u].effect = 0xAu;
    cells[8u + 2u].param = 0x02u;
}

void tearDown(void) {
}

static void test_initial_prime_never_fabricates_skip(void) {
    DosSbRing ring;
    DosSbRingPlan plan;

    /* Fast first frame: play still at 0. */
    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(0u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
    TEST_ASSERT_EQUAL_UINT32(SB16_22K_GUARD_BYTES, plan.write_offset);
    TEST_ASSERT_TRUE(plan.first_frames > 0u);
    TEST_ASSERT_EQUAL_UINT8(1u, ring.primed);

    /* Slow first frame (250 ms before first pump): play well past guard,
       still must not skip because nothing has been mixed yet. */
    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 5512u * SB16_22K_FRAME_BYTES, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(0u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
    TEST_ASSERT_EQUAL_UINT32((5512u * 4u + SB16_22K_GUARD_BYTES) & (SB16_22K_RING_BYTES - 1u), plan.write_offset);
    TEST_ASSERT_TRUE(plan.first_frames > 0u);
    TEST_ASSERT_EQUAL_UINT8(1u, ring.primed);
}

static void test_normal_frames_and_wrap_skip_nothing(void) {
    DosSbRing ring;
    DosSbRingPlan plan;
    uint32_t total_dma_frames = 0u;
    uint32_t total_mixed_frames = 0u;
    uint32_t play_frames = 0u;
    uint32_t ring_frames = SB16_22K_RING_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t guard_frames = SB16_22K_GUARD_BYTES / SB16_22K_FRAME_BYTES;
    int saw_wrap = 0;

    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
    total_mixed_frames += plan.first_frames + plan.wrap_frames;

    /* 30 frames at ~33 ms (735 frames/step), crossing multiple ring wraps. */
    for (uint32_t i = 0u; i < 30u; ++i) {
        play_frames = (play_frames + 735u) & (ring_frames - 1u);
        total_dma_frames += 735u;
        dos_sb_ring_plan(&ring, play_frames * SB16_22K_FRAME_BYTES, 33u, 1u, 30u, &plan);
        TEST_ASSERT_EQUAL_UINT8(0u, plan.underrun);
        TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
        if (plan.wrap_frames > 0u) {
            saw_wrap = 1;
            TEST_ASSERT_EQUAL_UINT32(SB16_22K_RING_BYTES,
                                     plan.write_offset + plan.first_frames * SB16_22K_FRAME_BYTES);
        }
        total_mixed_frames += plan.first_frames + plan.wrap_frames;
    }
    TEST_ASSERT_TRUE(saw_wrap);
    {
        uint32_t ahead_frames = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u))
            / SB16_22K_FRAME_BYTES;
        TEST_ASSERT_EQUAL_UINT32(total_dma_frames + ahead_frames - guard_frames, total_mixed_frames);
    }
}

static void test_single_lap_underrun_accounts_missed_plus_guard_and_wrap(void) {
    DosSbRing ring;
    DosSbRingPlan plan;
    uint32_t ring_frames = SB16_22K_RING_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t guard_frames = SB16_22K_GUARD_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t total_dma_frames = 0u;
    uint32_t total_mixer_frames = 0u;
    uint32_t play_frames = 0u;
    uint32_t underruns = 0u;

    /* Steady 4 fps (250 ms = 5512 frames/step > 4096 half-ring cap). */
    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
    total_mixer_frames += plan.skip_frames + plan.first_frames + plan.wrap_frames;

    for (uint32_t i = 0u; i < 20u; ++i) {
        uint32_t ahead_before = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u))
            / SB16_22K_FRAME_BYTES;
        play_frames = (play_frames + 5512u) & (ring_frames - 1u);
        total_dma_frames += 5512u;
        dos_sb_ring_plan(&ring, play_frames * SB16_22K_FRAME_BYTES, 250u, 1u, 30u, &plan);
        TEST_ASSERT_EQUAL_UINT8(1u, plan.underrun);
        /* Skip is strictly the unmixed gap: (5512 - already_mixed) + guard. */
        TEST_ASSERT_EQUAL_UINT32((5512u - ahead_before) + guard_frames, plan.skip_frames);
        TEST_ASSERT_EQUAL_UINT32(((play_frames + guard_frames) & (ring_frames - 1u)) * SB16_22K_FRAME_BYTES,
                                 plan.write_offset);
        total_mixer_frames += plan.skip_frames + plan.first_frames + plan.wrap_frames;
        ++underruns;
    }
    TEST_ASSERT_EQUAL_UINT32(20u, underruns);
    {
        uint32_t ahead_frames = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u))
            / SB16_22K_FRAME_BYTES;
        /* Exact zero-drift invariant across 20 consecutive underruns and wraps. */
        TEST_ASSERT_EQUAL_UINT32(total_dma_frames + ahead_frames - guard_frames, total_mixer_frames);
    }
}

static void test_sudden_hitch_from_fast_fps_and_multi_lap_stalls(void) {
    DosSbRing ring;
    DosSbRingPlan plan;
    uint32_t ring_frames = SB16_22K_RING_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t guard_frames = SB16_22K_GUARD_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t play_frames = 0u;
    uint32_t total_dma = 0u;
    uint32_t total_mixer = 0u;
    uint32_t ahead_before;

    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
    total_mixer += plan.first_frames + plan.wrap_frames;

    /* Sudden 300 ms hitch (6615 frames) while lead is only ~72 ms (1587 frames):
       naive (write_pos - play) & mask aliases <= half, but tracking last_play catches it. */
    ahead_before = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u)) / SB16_22K_FRAME_BYTES;
    play_frames = (play_frames + 6615u) & (ring_frames - 1u);
    total_dma += 6615u;
    dos_sb_ring_plan(&ring, play_frames * SB16_22K_FRAME_BYTES, 300u, 1u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(1u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32((6615u - ahead_before) + guard_frames, plan.skip_frames);
    total_mixer += plan.skip_frames + plan.first_frames + plan.wrap_frames;

    /* Exact 1.000 ring lap stall (8192 frames = ~372 ms): play returns to last_play! */
    ahead_before = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u)) / SB16_22K_FRAME_BYTES;
    total_dma += ring_frames;
    dos_sb_ring_plan(&ring, play_frames * SB16_22K_FRAME_BYTES, 372u, 1u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(1u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32((ring_frames - ahead_before) + guard_frames, plan.skip_frames);
    total_mixer += plan.skip_frames + plan.first_frames + plan.wrap_frames;

    /* Multi-lap 1000 ms stall (22050 frames = 2 laps + 5666) with +15 ms timer skew:
       elapsed_ms only picks the integer lap count (2), never fabricates extra frames. */
    ahead_before = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u)) / SB16_22K_FRAME_BYTES;
    play_frames = (play_frames + 22050u) & (ring_frames - 1u);
    total_dma += 22050u;
    dos_sb_ring_plan(&ring, play_frames * SB16_22K_FRAME_BYTES, 1015u, 1u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(1u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32((22050u - ahead_before) + guard_frames, plan.skip_frames);
    total_mixer += plan.skip_frames + plan.first_frames + plan.wrap_frames;

    {
        uint32_t ahead_frames = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u))
            / SB16_22K_FRAME_BYTES;
        TEST_ASSERT_EQUAL_UINT32(total_dma + ahead_frames - guard_frames, total_mixer);
    }
}

static void test_backward_dma_wobble_and_timer_fallback(void) {
    DosSbRing ring;
    DosSbRingPlan plan;
    uint32_t ring_frames = SB16_22K_RING_BYTES / SB16_22K_FRAME_BYTES;
    uint32_t guard_frames = SB16_22K_GUARD_BYTES / SB16_22K_FRAME_BYTES;

    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 1000u * 4u, 0u, 0u, 30u, &plan);
    /* Advance to cap lead at half ring. */
    dos_sb_ring_plan(&ring, 2000u * 4u, 150u, 1u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(0u, plan.underrun);

    /* Backward readback wobble of 2 frames in 1 ms must not trigger underrun or skip. */
    dos_sb_ring_plan(&ring, 1998u * 4u, 1u, 1u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT8(0u, plan.underrun);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
    TEST_ASSERT_EQUAL_UINT32(2000u * 4u, ring.last_play);

    /* Timer unavailable (has_elapsed == 0): single-lap underrun still resyncs accurately. */
    {
        uint32_t ahead_before = ((ring.write_pos - ring.last_play) & (SB16_22K_RING_BYTES - 1u))
            / SB16_22K_FRAME_BYTES;
        uint32_t next_play = (2000u + ahead_before + 500u) & (ring_frames - 1u);
        dos_sb_ring_plan(&ring, next_play * 4u, 0u, 0u, 30u, &plan);
        TEST_ASSERT_EQUAL_UINT8(1u, plan.underrun);
        TEST_ASSERT_EQUAL_UINT32(500u + guard_frames, plan.skip_frames);
    }
}

static void run_end_to_end_tempo_check_(uint16_t rate, uint8_t bits, uint8_t channels,
                                        uint32_t ring_bytes, uint32_t guard_bytes) {
    /* Mix of fast frames, slow 4-fps frames, and multi-lap stalls (in ms). */
    static const uint32_t frame_ms[] = { 33u, 220u, 260u, 33u, 450u, 190u, 33u, 700u, 240u, 50u };
    static const uint8_t sfx_pcm8[4000] = { 200u };
    KEK_AudioSettings st = kek_audio_settings_default();
    KEK_Sound sfx;
    KEK_VoiceHandle h_ref, h_dos;
    DosSbRing ring;
    uint32_t frame_bytes = (uint32_t)channels * (bits == 8u ? 1u : 2u);
    uint32_t ring_frames = ring_bytes / frame_bytes;
    uint32_t guard_frames = guard_bytes / frame_bytes;
    uint32_t play_frames = 0u;
    uint32_t stream_pos = 0u; /* frame index in ref_stream corresponding to ring write_pos */
    uint32_t total_dma_frames = 0u;
    uint32_t i;

    st.sample_rate = rate;
    st.bits = bits;
    st.channels = channels;
    st.music_volume = 100u;
    st.sfx_volume = 100u;
    kek_audio_init(&ref_audio, &st);
    kek_audio_init(&dos_audio, &st);

    memset(&sfx, 0, sizeof(sfx));
    sfx.data = sfx_pcm8;
    sfx.byte_size = sizeof(sfx_pcm8);
    sfx.sample_count = sizeof(sfx_pcm8);
    sfx.sample_rate = rate;
    sfx.codec = KEK_SOUND_PCM8;

    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&ref_audio, &song, 0u, 1));
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&dos_audio, &song, 0u, 1));
    h_ref = kek_audio_play(&ref_audio, &sfx, 0.5f, 0.f, 1.f, 0);
    h_dos = kek_audio_play(&dos_audio, &sfx, 0.5f, 0.f, 1.f, 0);
    TEST_ASSERT_NOT_EQUAL(0u, h_ref);
    TEST_ASSERT_NOT_EQUAL(0u, h_dos);

    /* Pre-render continuous reference stream (65,536 frames). */
    kek_audio_mix(&ref_audio, ref_stream, 65536u);

    memset(dma_ring, 0xA5, ring_bytes);
    dos_sb_ring_init(&ring, ring_bytes, frame_bytes, guard_bytes, rate);

    /* Initial pump. */
    {
        DosSbRingPlan plan;
        dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
        TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
        kek_audio_mix(&dos_audio, dma_ring + plan.write_offset, plan.first_frames);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_stream, dma_ring + plan.write_offset,
                                      (size_t)plan.first_frames * frame_bytes);
        stream_pos += plan.first_frames;
        if (plan.wrap_frames > 0u) {
            kek_audio_mix(&dos_audio, dma_ring, plan.wrap_frames);
            TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_stream + (size_t)stream_pos * frame_bytes,
                                          dma_ring, (size_t)plan.wrap_frames * frame_bytes);
            stream_pos += plan.wrap_frames;
        }
    }

    for (i = 0u; i < sizeof(frame_ms) / sizeof(frame_ms[0]); ++i) {
        DosSbRingPlan plan;
        uint32_t dt_ms = frame_ms[i];
        uint32_t adv_frames = (uint32_t)(((uint64_t)dt_ms * (uint64_t)rate) / 1000u);

        play_frames = (play_frames + adv_frames) & (ring_frames - 1u);
        total_dma_frames += adv_frames;

        dos_sb_ring_plan(&ring, play_frames * frame_bytes, dt_ms, 1u, 30u, &plan);
        if (plan.skip_frames > 0u) {
            /* Verify kek_audio_skip writes zero bytes to the DMA ring. */
            memcpy(sentinel_copy, dma_ring, ring_bytes);
            kek_audio_skip(&dos_audio, plan.skip_frames);
            TEST_ASSERT_EQUAL_UINT8_ARRAY(sentinel_copy, dma_ring, ring_bytes);
            stream_pos += plan.skip_frames;
        }
        if (plan.first_frames > 0u) {
            kek_audio_mix(&dos_audio, dma_ring + plan.write_offset, plan.first_frames);
            TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_stream + (size_t)stream_pos * frame_bytes,
                                          dma_ring + plan.write_offset,
                                          (size_t)plan.first_frames * frame_bytes);
            stream_pos += plan.first_frames;
            if (plan.wrap_frames > 0u) {
                kek_audio_mix(&dos_audio, dma_ring, plan.wrap_frames);
                TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_stream + (size_t)stream_pos * frame_bytes,
                                              dma_ring, (size_t)plan.wrap_frames * frame_bytes);
                stream_pos += plan.wrap_frames;
            }
        }
    }

    /* Non-looping SFX expired on schedule and total timeline has zero drift. */
    TEST_ASSERT_FALSE(kek_audio_is_playing(&dos_audio, h_dos));
    {
        uint32_t ahead_frames = ((ring.write_pos - ring.last_play) & (ring_bytes - 1u)) / frame_bytes;
        TEST_ASSERT_EQUAL_UINT32(total_dma_frames + ahead_frames - guard_frames, stream_pos);
    }
}

static void test_alignment_null_and_muted_resync(void) {
    DosSbRing ring;
    DosSbRingPlan plan;
    KEK_AudioSettings st = kek_audio_settings_default();

    /* Null/invalid safety. */
    dos_sb_ring_init(NULL, SB16_22K_RING_BYTES, 4u, 528u, 22050u);
    dos_sb_ring_plan(NULL, 0u, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.skip_frames);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.first_frames);
    dos_sb_ring_init(&ring, 3000u /* not pow2 */, 4u, 528u, 22050u);
    dos_sb_ring_plan(&ring, 0u, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.first_frames);

    /* Unaligned play_raw on 4-byte stereo frames rounds down to frame boundary. */
    dos_sb_ring_init(&ring, SB16_22K_RING_BYTES, SB16_22K_FRAME_BYTES, SB16_22K_GUARD_BYTES, SB16_22K_RATE);
    dos_sb_ring_plan(&ring, 103u, 0u, 0u, 30u, &plan);
    TEST_ASSERT_EQUAL_UINT32(100u, ring.last_play);
    TEST_ASSERT_EQUAL_UINT32(0u, plan.write_offset % SB16_22K_FRAME_BYTES);
    TEST_ASSERT_EQUAL_UINT32(0u, ring.write_pos % SB16_22K_FRAME_BYTES);

    /* Muted mixer still keeps exact song clock across underrun skip + muted mix. */
    st.sample_rate = SB16_22K_RATE;
    st.bits = 16u;
    st.channels = 2u;
    st.music_volume = 100u;
    kek_audio_init(&ref_audio, &st);
    st.enabled = 0u;
    kek_audio_init(&dos_audio, &st);
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&ref_audio, &song, 0u, 1));
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&dos_audio, &song, 0u, 1));

    kek_audio_mix(&ref_audio, ref_stream, 20000u);
    kek_audio_skip(&dos_audio, 6000u);
    kek_audio_mix(&dos_audio, dma_ring, 4000u);
    for (size_t j = 0u; j < (size_t)4000u * 4u; ++j) {
        TEST_ASSERT_EQUAL_UINT8(0u, dma_ring[j]);
    }
    st.enabled = 1u;
    kek_audio_configure(&dos_audio, &st);
    kek_audio_mix(&dos_audio, dma_ring, 2000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ref_stream + (size_t)10000u * 4u, dma_ring, 2000u * 4u);
}

static void test_end_to_end_sb16_and_sbpro_tempo_lock(void) {
    /* SB16 16-bit stereo 22050 Hz (4 bytes/frame) */
    run_end_to_end_tempo_check_(SB16_22K_RATE, 16u, 2u, SB16_22K_RING_BYTES, SB16_22K_GUARD_BYTES);
    /* SB16 16-bit stereo 11025 Hz (4 bytes/frame) */
    run_end_to_end_tempo_check_(SB16_11K_RATE, 16u, 2u, SB16_11K_RING_BYTES, SB16_11K_GUARD_BYTES);
    /* SB Pro / 2.0 8-bit mono 22050 Hz (1 byte/frame) */
    run_end_to_end_tempo_check_(SBPRO_22K_RATE, 8u, 1u, SBPRO_22K_RING_BYTES, SBPRO_22K_GUARD_BYTES);
    /* SB Pro / 2.0 8-bit mono 11025 Hz (1 byte/frame) */
    run_end_to_end_tempo_check_(SBPRO_11K_RATE, 8u, 1u, SBPRO_11K_RING_BYTES, SBPRO_11K_GUARD_BYTES);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_initial_prime_never_fabricates_skip);
    RUN_TEST(test_normal_frames_and_wrap_skip_nothing);
    RUN_TEST(test_single_lap_underrun_accounts_missed_plus_guard_and_wrap);
    RUN_TEST(test_sudden_hitch_from_fast_fps_and_multi_lap_stalls);
    RUN_TEST(test_backward_dma_wobble_and_timer_fallback);
    RUN_TEST(test_alignment_null_and_muted_resync);
    RUN_TEST(test_end_to_end_sb16_and_sbpro_tempo_lock);
    return UNITY_END();
}
