/* The tracker player inside the mixer (kek_music.h): timing by output frames,
   the effects, jumps and loops, transitions, pause, fade, volumes, and that
   how the platform splits its buffers changes nothing. Songs are built in
   memory; the loader has its own suite (test_file_music.c). */

#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_audio.h"
#include "kek_music.h"

/* 22050 Hz, speed 6, 125 BPM: a tick is exactly 441 frames, a row 2646. */
#define TICK 441u
#define ROW 2646u

#define NOTE_C2 13u
#define NOTE_E2 17u
#define NOTE_C3 25u

#define PATTERNS 4u

static KEK_Audio audio;
static KEK_Song song;
static KEK_SongCell cells[PATTERNS * KEK_SONG_ROWS * 4u];
static int8_t square[32];
static int8_t ramp[512];
static uint8_t buf[50000u * 4u];

void setUp(void) {
    KEK_AudioSettings s = kek_audio_settings_default();

    s.music_volume = 100u;
    s.sfx_volume = 100u;
    kek_audio_init(&audio, &s);

    for (uint32_t i = 0u; i < 32u; ++i) {
        square[i] = (int8_t)(i < 16u ? 100 : -100);
    }
    for (uint32_t i = 0u; i < sizeof(ramp); ++i) {
        ramp[i] = (int8_t)((int)(i / 4u) - 100);
    }
    memset(cells, 0, sizeof(cells));
    memset(&song, 0, sizeof(song));
    song.channels = 4u;
    song.samples_count = 2u;
    song.orders_count = 4u;
    song.patterns_count = PATTERNS;
    song.cells = cells;
    for (uint8_t i = 0u; i < 4u; ++i) {
        song.orders[i] = i;
    }
    song.samples[0].data = square;
    song.samples[0].length = 32u;
    song.samples[0].loop_start = 0u;
    song.samples[0].loop_length = 32u;
    song.samples[0].volume = 64u;
    song.samples[1].data = ramp;
    song.samples[1].length = (uint32_t)sizeof(ramp);
    song.samples[1].volume = 64u;
}

void tearDown(void) {
}

static void put(uint32_t pattern, uint32_t row, uint32_t ch, uint8_t note, uint8_t sample,
                uint8_t fx, uint8_t prm) {
    KEK_SongCell* c = &cells[(pattern * KEK_SONG_ROWS + row) * 4u + ch];
    c->note = note;
    c->sample = sample;
    c->effect = fx;
    c->param = prm;
}

/* Every pattern ends after `rows` rows, by D00 on channel 3. */
static void short_patterns(uint32_t rows) {
    for (uint32_t p = 0u; p < PATTERNS; ++p) {
        put(p, rows - 1u, 3u, 0u, 0u, 0xDu, 0x00u);
    }
}

static int32_t read_i16(const uint8_t* p) {
    uint16_t u = (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
    return u >= 0x8000u ? (int32_t)u - 65536 : (int32_t)u;
}

static int32_t out_l(uint32_t frame) {
    return read_i16(buf + (size_t)frame * 4u);
}

static int32_t out_r(uint32_t frame) {
    return read_i16(buf + (size_t)frame * 4u + 2u);
}

static void mix(uint32_t frames) {
    kek_audio_mix(&audio, buf, frames);
}

/* Frames mixed and thrown away, in chunks as a platform would. */
static void run(uint32_t frames) {
    while (frames > 0u) {
        uint32_t n = frames > 4096u ? 4096u : frames;
        kek_audio_mix(&audio, buf, n);
        frames -= n;
    }
}

static int32_t peak(uint32_t from, uint32_t to) {
    int32_t best = 0;
    for (uint32_t i = from; i < to; ++i) {
        int32_t l = out_l(i);
        int32_t r = out_r(i);
        l = l < 0 ? -l : l;
        r = r < 0 ? -r : r;
        best = l > best ? l : best;
        best = r > best ? r : best;
    }
    return best;
}

static uint32_t fnv(const uint8_t* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; ++i) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* The row being played at the first frame of each of the next n rows. */
static void rows_played(uint32_t n, int* out) {
    for (uint32_t i = 0u; i < n; ++i) {
        mix(1u);
        out[i] = kek_music_row(&audio);
        mix(ROW - 1u);
    }
}

static void test_calls_are_safe_without_audio_and_refuse_bad_songs(void) {
    KEK_Song bad = song;

    kek_music_stop(NULL);
    kek_music_pause(NULL);
    kek_music_resume(NULL);
    kek_music_set_loop(NULL, 1);
    kek_music_fade(NULL, 0u, 10u, 1);
    kek_music_cancel_queue(NULL);
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(NULL, &song, 0u, 0));
    TEST_ASSERT_EQUAL_INT(0, kek_music_queue(NULL, 0u));
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(NULL));
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_paused(NULL));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_order(NULL));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_row(NULL));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_queued(NULL));

    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, NULL, 0u, 0));
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &song, 4u, 0));
    bad.channels = 3u;
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &bad, 0u, 0));
    bad = song;
    bad.orders[2] = (uint8_t)PATTERNS;
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &bad, 0u, 0));
    bad = song;
    bad.cells = NULL;
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &bad, 0u, 0));
    bad = song;
    bad.restart_order = 4u;
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &bad, 0u, 0));
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));

    /* A refused play leaves what played playing. */
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&audio, &song, 2u, 0));
    TEST_ASSERT_EQUAL_INT(0, kek_music_play(&audio, &song, 9u, 0));
    TEST_ASSERT_EQUAL_INT(2, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_queue(&audio, 4u));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_queued(&audio));
    kek_music_stop(&audio);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_order(&audio));
}

static void test_row_advances_after_exactly_the_expected_frames(void) {
    TEST_ASSERT_EQUAL_INT(1, kek_music_play(&audio, &song, 0u, 1));
    mix(ROW - 1u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
    mix(ROW);
    TEST_ASSERT_EQUAL_INT(2, kek_music_row(&audio));
}

static void test_speed_and_tempo_commands(void) {
    /* F03: three ticks a row. */
    put(0u, 0u, 0u, 0u, 0u, 0xFu, 0x03u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(3u * TICK);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
}

static void test_tempo_is_fractional_frames(void) {
    /* 130 BPM at 22050 Hz is 424.04 frames a tick; the sixth tick, the next
       row's first, lands at frame ceil(2544.23) = 2545. */
    put(0u, 0u, 0u, 0u, 0u, 0xFu, 130u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2545u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
}

static void test_output_is_the_same_however_buffers_are_split(void) {
    static uint8_t whole[20000u * 4u];
    static const uint32_t sizes[] = { 1u, 7u, 255u, 256u, 257u, 1000u, 441u, 3u };
    uint32_t done = 0u;
    uint32_t i = 0u;

    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0x37u);
    put(0u, 1u, 1u, NOTE_E2, 1u, 4u, 0x4Fu);
    put(0u, 2u, 2u, NOTE_C3, 2u, 3u, 0x10u);
    put(0u, 3u, 3u, NOTE_C2, 1u, 0xFu, 140u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(20000u);
    memcpy(whole, buf, sizeof(whole));

    {
        KEK_AudioSettings st = audio.settings;
        kek_audio_init(&audio, &st);
    }
    kek_music_play(&audio, &song, 0u, 1);
    while (done < 20000u) {
        uint32_t n = sizes[i++ % (sizeof(sizes) / sizeof(sizes[0]))];
        if (n > 20000u - done) {
            n = 20000u - done;
        }
        kek_audio_mix(&audio, buf + (size_t)done * 4u, n);
        done += n;
    }
    TEST_ASSERT_EQUAL_UINT8_ARRAY(whole, buf, 20000u * 4u);
    TEST_ASSERT_TRUE(peak(0u, 20000u) > 1000);
}

static void test_deterministic_mix_checksum(void) {
    put(0u, 0u, 0u, NOTE_C2, 1u, 0xCu, 0x30u);
    put(0u, 0u, 1u, NOTE_E2, 1u, 0x8u, 0xC0u);
    put(0u, 1u, 0u, 0u, 0u, 0xAu, 0x02u);
    put(0u, 1u, 2u, NOTE_C3, 2u, 0u, 0u);
    put(0u, 2u, 1u, NOTE_C2, 0u, 0x1u, 0x08u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2u * ROW + 1000u);
    /* If this changes, the player's output changed: audit it, then update. */
    TEST_ASSERT_EQUAL_HEX32(0x0C9CA021u, fnv(buf, (size_t)(2u * ROW + 1000u) * 4u));
}

static void test_position_jump_and_pattern_break(void) {
    /* B03 on row 2: order 3 row 0 once row 2 is over. */
    put(0u, 2u, 0u, 0u, 0u, 0xBu, 0x03u);
    kek_music_play(&audio, &song, 0u, 1);
    run(3u * ROW);
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(2, kek_music_row(&audio));
    run(1u);
    TEST_ASSERT_EQUAL_INT(3, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));

    /* D12 on row 1 of order 1: the next order, row 12 (decimal). */
    put(1u, 1u, 0u, 0u, 0u, 0xDu, 0x12u);
    kek_music_play(&audio, &song, 1u, 1);
    run(2u * ROW + 1u);
    TEST_ASSERT_EQUAL_INT(2, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(12, kek_music_row(&audio));

    /* D with a row past 63 is row 0. */
    put(2u, 0u, 0u, 0u, 0u, 0xDu, 0x64u);
    kek_music_play(&audio, &song, 2u, 1);
    run(ROW + 1u);
    TEST_ASSERT_EQUAL_INT(3, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));

    /* B and D together: the order of B, the row of D. */
    put(3u, 0u, 0u, 0u, 0u, 0xBu, 0x01u);
    put(3u, 0u, 1u, 0u, 0u, 0xDu, 0x07u);
    kek_music_play(&audio, &song, 3u, 1);
    run(ROW + 1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(7, kek_music_row(&audio));
}

static void test_pattern_loop_e6(void) {
    static const int expected[] = { 0, 1, 2, 3, 1, 2, 3, 1, 2, 3, 4 };
    int seen[11];

    put(0u, 1u, 0u, 0u, 0u, 0xEu, 0x60u);
    put(0u, 3u, 0u, 0u, 0u, 0xEu, 0x62u);
    kek_music_play(&audio, &song, 0u, 1);
    rows_played(11u, seen);
    for (uint32_t i = 0u; i < 11u; ++i) {
        TEST_ASSERT_EQUAL_INT(expected[i], seen[i]);
    }
}

static void test_pattern_delay_ee_repeats_the_row(void) {
    put(0u, 0u, 0u, 0u, 0u, 0xEu, 0xE1u);
    kek_music_play(&audio, &song, 0u, 1);
    run(2u * ROW);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    run(2u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
}

static void test_note_delay_ed_and_note_cut_ec(void) {
    uint32_t first = 0xFFFFFFFFu;

    put(0u, 0u, 0u, NOTE_C2, 1u, 0xEu, 0xD3u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    for (uint32_t i = 0u; i < 2000u; ++i) {
        if (out_l(i) != 0 || out_r(i) != 0) {
            first = i;
            break;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(3u * TICK, first);

    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 0u, NOTE_C2, 1u, 0xEu, 0xC2u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    TEST_ASSERT_TRUE(out_l(0u) != 0);
    TEST_ASSERT_TRUE(out_l(2u * TICK - 1u) != 0);
    TEST_ASSERT_EQUAL_INT32(0, out_l(2u * TICK));
    TEST_ASSERT_EQUAL_INT32(0, out_r(2u * TICK));
    TEST_ASSERT_EQUAL_INT32(0, peak(2u * TICK, 2000u));
}

static void test_transition_lands_on_the_next_pattern_boundary(void) {
    short_patterns(4u);
    kek_music_play(&audio, &song, 0u, 1);
    run(ROW + 5u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
    TEST_ASSERT_EQUAL_INT(1, kek_music_queue(&audio, 3u));
    TEST_ASSERT_EQUAL_INT(3, kek_music_queued(&audio));
    /* Row 3 is the last: the song is still in order 0 as it starts. */
    run(3u * ROW - 5u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(3, kek_music_row(&audio));
    run(1u);
    TEST_ASSERT_EQUAL_INT(3, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    TEST_ASSERT_EQUAL_INT(-1, kek_music_queued(&audio));
    /* One transition only; afterwards the song goes on from there. */
    run(4u * ROW);
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));

    /* A transition cancelled is not taken. */
    kek_music_play(&audio, &song, 0u, 1);
    kek_music_queue(&audio, 2u);
    kek_music_cancel_queue(&audio);
    run(4u * ROW + 2u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_order(&audio));
}

static void test_transition_at_the_end_of_a_long_pattern_and_over_a_jump(void) {
    /* A 64-row pattern runs out. */
    kek_music_play(&audio, &song, 0u, 1);
    run(1000u);
    kek_music_queue(&audio, 2u);
    run(64u * ROW - 1000u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(63, kek_music_row(&audio));
    run(1u);
    TEST_ASSERT_EQUAL_INT(2, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));

    /* A calm part that loops itself by B is left at its B, not never. */
    memset(cells, 0, sizeof(cells));
    put(0u, 1u, 0u, 0u, 0u, 0xBu, 0x00u);
    kek_music_play(&audio, &song, 0u, 1);
    run(3u * ROW);
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));
    kek_music_queue(&audio, 3u);
    run(2u * ROW);
    TEST_ASSERT_EQUAL_INT(3, kek_music_order(&audio));
}

static void test_pause_is_silent_and_resumes_where_it_was(void) {
    static uint8_t reference[5000u * 4u];

    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0x37u);
    put(0u, 1u, 1u, NOTE_E2, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(5000u);
    memcpy(reference, buf, sizeof(reference));

    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference, buf, 2000u * 4u);
    kek_music_pause(&audio);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_paused(&audio));
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    mix(1000u);
    TEST_ASSERT_EQUAL_INT32(0, peak(0u, 1000u));
    kek_music_pause(&audio);
    kek_music_resume(&audio);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_paused(&audio));
    mix(3000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference + (size_t)2000u * 4u, buf, 3000u * 4u);

    /* Sound effects play through a pause. */
    {
        static const int16_t pcm[2] = { 8000, 8000 };
        KEK_Sound s;
        memset(&s, 0, sizeof(s));
        s.data = (const uint8_t*)pcm;
        s.byte_size = 4u;
        s.sample_count = 2u;
        s.sample_rate = 22050u;
        s.codec = KEK_SOUND_PCM16;
        kek_music_pause(&audio);
        TEST_ASSERT_TRUE(kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 1) != 0u);
        mix(100u);
        TEST_ASSERT_TRUE(peak(0u, 100u) > 1000);
    }
}

static void test_fade_reaches_its_target_and_can_stop(void) {
    int32_t full;

    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(100u);
    full = peak(0u, 100u);
    TEST_ASSERT_EQUAL_INT32(10000, full);

    /* 100 ms is 2205 frames. */
    kek_music_fade(&audio, 0u, 100u, 0);
    mix(1102u);
    TEST_ASSERT_TRUE(peak(0u, 1102u) <= full);
    TEST_ASSERT_TRUE(peak(1000u, 1102u) < full * 7 / 10);
    TEST_ASSERT_TRUE(peak(1000u, 1102u) > full * 4 / 10);
    mix(1103u);
    mix(200u);
    TEST_ASSERT_EQUAL_INT32(0, peak(0u, 200u));
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));

    /* Back up to half, by a ramp and at once. */
    kek_music_fade(&audio, 50u, 50u, 0);
    mix(1103u);
    mix(100u);
    TEST_ASSERT_EQUAL_INT32(full / 2, peak(0u, 100u));
    kek_music_fade(&audio, 100u, 0u, 0);
    mix(100u);
    TEST_ASSERT_EQUAL_INT32(full, peak(0u, 100u));

    /* Out, then stopped. */
    kek_music_fade(&audio, 0u, 100u, 1);
    mix(2204u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));
    mix(100u);
    TEST_ASSERT_EQUAL_INT32(0, peak(0u, 100u));

    /* play() starts at full volume again. */
    kek_music_fade(&audio, 0u, 0u, 0);
    kek_music_play(&audio, &song, 0u, 1);
    mix(100u);
    TEST_ASSERT_EQUAL_INT32(full, peak(0u, 100u));
}

static void test_loop_flag_and_restart_order(void) {
    /* One order of two rows. */
    put(0u, 1u, 3u, 0u, 0u, 0xDu, 0x00u);
    song.orders_count = 1u;
    kek_music_play(&audio, &song, 0u, 0);
    run(2u * ROW);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    run(1u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));

    kek_music_play(&audio, &song, 0u, 1);
    run(3u * ROW);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_order(&audio));
    kek_music_set_loop(&audio, 0);
    run(2u * ROW);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));

    /* Three orders, restart at 1. */
    song.orders_count = 3u;
    song.restart_order = 1u;
    short_patterns(2u);
    kek_music_play(&audio, &song, 0u, 1);
    run(6u * ROW + 1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_order(&audio));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
}

static void test_volume_slide_and_set_volume(void) {
    put(0u, 0u, 0u, NOTE_C2, 1u, 0xCu, 0x20u);
    put(0u, 1u, 0u, 0u, 0u, 0xAu, 0x04u);
    put(0u, 2u, 0u, 0u, 0u, 0xAu, 0x30u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1u);
    TEST_ASSERT_EQUAL_UINT8(32u, audio.music.ch[0].volume);
    mix(ROW);
    mix(ROW - 1u);
    /* Five ticks of -4. */
    TEST_ASSERT_EQUAL_UINT8(12u, audio.music.ch[0].volume);
    mix(ROW);
    /* Five ticks of +3, from 12. */
    TEST_ASSERT_EQUAL_UINT8(27u, audio.music.ch[0].volume);
}

static void test_fine_volume_and_fine_portamento_at_the_first_tick(void) {
    put(0u, 0u, 0u, NOTE_C2, 1u, 0xCu, 0x20u);
    put(0u, 1u, 0u, 0u, 0u, 0xEu, 0xA5u);
    put(0u, 2u, 0u, 0u, 0u, 0xEu, 0xB2u);
    put(0u, 3u, 0u, 0u, 0u, 0xEu, 0x13u);
    put(0u, 4u, 0u, 0u, 0u, 0xEu, 0x22u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(ROW + 1u);
    TEST_ASSERT_EQUAL_UINT8(37u, audio.music.ch[0].volume);
    mix(ROW);
    TEST_ASSERT_EQUAL_UINT8(35u, audio.music.ch[0].volume);
    mix(ROW);
    TEST_ASSERT_EQUAL_UINT16(425u, audio.music.ch[0].period);
    mix(ROW);
    TEST_ASSERT_EQUAL_UINT16(427u, audio.music.ch[0].period);
}

static void test_portamento_up_down_and_tone_portamento(void) {
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    put(0u, 1u, 0u, 0u, 0u, 1u, 0x04u);
    put(0u, 2u, 0u, 0u, 0u, 2u, 0x10u);
    put(0u, 3u, 0u, NOTE_E2, 0u, 3u, 0x20u);
    put(0u, 4u, 0u, 0u, 0u, 3u, 0x00u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1u);
    TEST_ASSERT_EQUAL_UINT16(428u, audio.music.ch[0].period);
    mix(2u * ROW - 1u);
    /* Five ticks of -4. */
    TEST_ASSERT_EQUAL_UINT16(408u, audio.music.ch[0].period);
    mix(ROW);
    /* Five ticks of +16. */
    TEST_ASSERT_EQUAL_UINT16(488u, audio.music.ch[0].period);
    mix(ROW);
    /* Slides towards E-2 (339) by 32 and stops there; the note did not restart. */
    TEST_ASSERT_EQUAL_UINT16(339u, audio.music.ch[0].period);
    TEST_ASSERT_EQUAL_UINT16(339u, audio.music.ch[0].target_period);
    TEST_ASSERT_TRUE(audio.music.ch[0].active);
    mix(ROW);
    TEST_ASSERT_EQUAL_UINT16(339u, audio.music.ch[0].period);
}

static void test_vibrato_arpeggio_and_retrigger(void) {
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    put(0u, 1u, 0u, 0u, 0u, 4u, 0x4Fu);
    put(0u, 2u, 0u, 0u, 0u, 0u, 0x37u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(ROW + 2u * TICK + 1u);
    /* Tick 1 at position 0 is no offset, tick 2 at position 4 is
       sine[4] * 15 / 128 = 11 up. The period itself is not touched. */
    TEST_ASSERT_EQUAL_UINT16(428u, audio.music.ch[0].period);
    TEST_ASSERT_EQUAL_UINT16(439u, audio.music.ch[0].out_period);
    mix(ROW - 2u * TICK);
    /* Row 2, tick 0: the note itself; tick 1, three semitones up; tick 2, seven. */
    TEST_ASSERT_EQUAL_UINT16(428u, audio.music.ch[0].out_period);
    mix(TICK);
    TEST_ASSERT_EQUAL_UINT16(360u, audio.music.ch[0].out_period);
    mix(TICK);
    TEST_ASSERT_EQUAL_UINT16(285u, audio.music.ch[0].out_period);
    mix(TICK);
    TEST_ASSERT_EQUAL_UINT16(428u, audio.music.ch[0].out_period);

    /* The ramp, looped, so the position wraps and a retrigger shows. */
    memset(cells, 0, sizeof(cells));
    song.samples[1].loop_start = 0u;
    song.samples[1].loop_length = (uint32_t)sizeof(ramp);
    put(0u, 0u, 0u, NOTE_C2, 2u, 0u, 0u);
    put(0u, 1u, 0u, 0u, 0u, 0xEu, 0x93u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(ROW + 3u * TICK - 1u);
    TEST_ASSERT_TRUE(audio.music.ch[0].pos_int > 100u);
    mix(2u);
    TEST_ASSERT_TRUE(audio.music.ch[0].pos_int <= 3u);
}

/* Finetuned notes take ProTracker's own table, not a formula from the
   finetune-0 row: the two differ by a unit here and there, and that unit
   drifted a long sample audibly against libopenmpt. The values are three
   that a 2^(-ft/96) row gets wrong. */
static void test_finetune_uses_protracker_tables(void) {
    song.samples[0].finetune = -2;
    put(0u, 0u, 0u, 3u /* D-1 */, 1u, 0u, 0u);
    song.samples[1].finetune = 1;
    put(0u, 0u, 1u, 5u /* E-1 */, 2u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1u);
    TEST_ASSERT_EQUAL_UINT16(774u, audio.music.ch[0].period);
    TEST_ASSERT_EQUAL_UINT16(674u, audio.music.ch[1].period);

    /* B-3 at finetune +7 is below the slides' 113 and still plays there. */
    memset(cells, 0, sizeof(cells));
    song.samples[0].finetune = 7;
    put(0u, 0u, 0u, 36u /* B-3 */, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1u);
    TEST_ASSERT_EQUAL_UINT16(108u, audio.music.ch[0].out_period);
}

/* An arpeggio past B-3 wraps round to C-1, as libopenmpt plays it; holding
   B-3 sounded two octaves above the reference. */
static void test_arpeggio_past_the_table_wraps(void) {
    put(0u, 0u, 0u, NOTE_C3, 1u, 0u, 0xCCu);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1u);
    TEST_ASSERT_EQUAL_UINT16(214u, audio.music.ch[0].out_period);
    mix(TICK);
    TEST_ASSERT_EQUAL_UINT16(856u, audio.music.ch[0].out_period);
}

static void test_sample_offset(void) {
    put(0u, 0u, 0u, NOTE_C2, 2u, 9u, 0x01u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(4u);
    /* ramp[256] = 64 - 100 = -36, at 64 * 100 * 256 * 256 / 1024 of gain. */
    TEST_ASSERT_EQUAL_INT32(-3600, out_l(0u));
    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 0u, NOTE_C2, 2u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(4u);
    TEST_ASSERT_EQUAL_INT32(-10000, out_l(0u));
    /* An offset past the end plays nothing. */
    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 0u, NOTE_C2, 2u, 9u, 0x03u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(100u);
    TEST_ASSERT_EQUAL_INT32(0, peak(0u, 100u));
}

static void test_a_sample_that_does_not_loop_ends(void) {
    put(0u, 0u, 0u, NOTE_C2, 2u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(1000u);
    TEST_ASSERT_TRUE(audio.music.ch[0].active);
    TEST_ASSERT_TRUE(peak(0u, 1000u) > 1000);
    /* 512 bytes at 0.3758 bytes a frame is 1362 frames. */
    mix(500u);
    TEST_ASSERT_FALSE(audio.music.ch[0].active);
    TEST_ASSERT_EQUAL_INT32(0, out_l(499u));
}

static void test_looped_sample_with_a_start_loops_inside(void) {
    /* 64 bytes, looping the last 16. */
    static int8_t data[64];
    for (uint32_t i = 0u; i < 64u; ++i) {
        data[i] = (int8_t)(i < 48u ? 10 : 90);
    }
    song.samples[0].data = data;
    song.samples[0].length = 64u;
    song.samples[0].loop_start = 48u;
    song.samples[0].loop_length = 16u;
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    TEST_ASSERT_TRUE(audio.music.ch[0].active);
    TEST_ASSERT_TRUE(audio.music.ch[0].pos_int >= 48u && audio.music.ch[0].pos_int < 64u);
    TEST_ASSERT_EQUAL_INT32(1000, out_l(0u));
    TEST_ASSERT_EQUAL_INT32(9000, out_l(1999u));
}

static void test_panning_command_and_default_lrrl(void) {
    /* Channel 0 is left by default; 8 00 is hard left, 8 FF nearly hard right. */
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    TEST_ASSERT_EQUAL_INT32(10000, out_l(0u));
    TEST_ASSERT_EQUAL_INT32(2500, out_r(0u));

    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 0u, NOTE_C2, 1u, 8u, 0x00u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    TEST_ASSERT_EQUAL_INT32(10000, out_l(0u));
    TEST_ASSERT_EQUAL_INT32(0, out_r(0u));

    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 1u, NOTE_C2, 1u, 8u, 0xFFu);
    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    TEST_ASSERT_TRUE(out_r(0u) == 10000);
    TEST_ASSERT_TRUE(out_l(0u) * 40 < out_r(0u));

    /* Channel 1 is right by default. */
    memset(cells, 0, sizeof(cells));
    put(0u, 0u, 1u, NOTE_C2, 1u, 0u, 0u);
    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    TEST_ASSERT_EQUAL_INT32(10000, out_r(0u));
    TEST_ASSERT_EQUAL_INT32(2500, out_l(0u));
}

static void test_mono_8_bit_output_and_pan_ignored(void) {
    KEK_AudioSettings s = kek_audio_settings_default();
    uint8_t out[16];

    s.music_volume = 100u;
    s.channels = 1u;
    s.bits = 8u;
    kek_audio_init(&audio, &s);
    put(0u, 0u, 0u, NOTE_C2, 1u, 8u, 0x00u);
    kek_music_play(&audio, &song, 0u, 1);
    kek_audio_mix(&audio, out, 16u);
    /* 100 * (64 * 100 * 256 * 160 / 1024) / 4096 = 6250 of 32768: 128 + 24. */
    TEST_ASSERT_EQUAL_UINT8(152u, out[0]);
    TEST_ASSERT_EQUAL_UINT8(152u, out[15]);
}

static void test_music_volume_scales_and_zero_silences_music_only(void) {
    static const int16_t pcm[2] = { 8000, 8000 };
    static uint8_t with_music[100u * 4u];
    static uint8_t sfx_only[100u * 4u];
    KEK_Sound s;
    KEK_AudioSettings st = audio.settings;

    memset(&s, 0, sizeof(s));
    s.data = (const uint8_t*)pcm;
    s.byte_size = 4u;
    s.sample_count = 2u;
    s.sample_rate = 22050u;
    s.codec = KEK_SOUND_PCM16;
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);

    st.music_volume = 50u;
    kek_audio_configure(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    mix(10u);
    TEST_ASSERT_EQUAL_INT32(5000, out_l(0u));

    st.music_volume = 0u;
    kek_audio_configure(&audio, &st);
    kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 1);
    mix(100u);
    memcpy(with_music, buf, sizeof(with_music));
    TEST_ASSERT_TRUE(peak(0u, 100u) > 1000);

    kek_audio_init(&audio, &st);
    kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 1);
    mix(100u);
    memcpy(sfx_only, buf, sizeof(sfx_only));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(sfx_only, with_music, sizeof(sfx_only));
}

static void test_music_and_voices_sum_before_the_clamp(void) {
    static const int16_t pcm[2] = { 8000, 8000 };
    static int32_t music_l[8];
    static int32_t sfx_l[8];
    KEK_AudioSettings st = audio.settings;
    KEK_Sound s;

    memset(&s, 0, sizeof(s));
    s.data = (const uint8_t*)pcm;
    s.byte_size = 4u;
    s.sample_count = 2u;
    s.sample_rate = 22050u;
    s.codec = KEK_SOUND_PCM16;
    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);

    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    for (uint32_t i = 0u; i < 8u; ++i) {
        music_l[i] = out_l(i);
    }
    kek_audio_init(&audio, &st);
    kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 1);
    mix(8u);
    for (uint32_t i = 0u; i < 8u; ++i) {
        sfx_l[i] = out_l(i);
    }
    kek_audio_init(&audio, &st);
    kek_audio_play(&audio, &s, 1.f, 0.f, 1.f, 1);
    kek_music_play(&audio, &song, 0u, 1);
    mix(8u);
    for (uint32_t i = 0u; i < 8u; ++i) {
        TEST_ASSERT_EQUAL_INT32(music_l[i] + sfx_l[i], out_l(i));
    }
}

static void test_muted_mixer_keeps_the_song_clock(void) {
    KEK_AudioSettings st = audio.settings;

    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0u);
    st.enabled = 0u;
    kek_audio_configure(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    mix(ROW);
    TEST_ASSERT_EQUAL_INT32(0, peak(0u, 100u));
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
    TEST_ASSERT_TRUE(audio.music.ch[0].active);
    st.enabled = 1u;
    kek_audio_configure(&audio, &st);
    mix(100u);
    TEST_ASSERT_TRUE(peak(0u, 100u) > 1000);
}

static void test_output_rate_change_keeps_timing_in_frames(void) {
    KEK_AudioSettings st = audio.settings;

    st.sample_rate = 11025u;
    kek_audio_configure(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    /* At 11025 Hz a tick is 220.5 frames: row 1 starts at frame 1323. */
    mix(1323u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_row(&audio));
    mix(1u);
    TEST_ASSERT_EQUAL_INT(1, kek_music_row(&audio));
}

static void test_f00_stops_the_song(void) {
    put(0u, 2u, 0u, 0u, 0u, 0xFu, 0x00u);
    kek_music_play(&audio, &song, 0u, 1);
    run(2u * ROW);
    TEST_ASSERT_EQUAL_INT(1, kek_music_is_playing(&audio));
    run(2u);
    TEST_ASSERT_EQUAL_INT(0, kek_music_is_playing(&audio));
}

static void test_skip_matches_mix_across_effects_fade_and_pause(void) {
    static uint8_t reference[20000u * 4u];
    static uint8_t resumed[6000u * 4u];
    static const int16_t sfx_pcm[4] = { 4000, 8000, -4000, -8000 };
    KEK_AudioSettings st = audio.settings;
    KEK_Sound sfx;
    KEK_VoiceHandle hv;

    put(0u, 0u, 0u, NOTE_C2, 1u, 0u, 0x37u);
    put(0u, 1u, 1u, NOTE_E2, 1u, 4u, 0x4Fu);
    put(0u, 2u, 2u, NOTE_C3, 2u, 3u, 0x10u);
    put(0u, 3u, 3u, NOTE_C2, 1u, 0xFu, 140u);
    put(0u, 4u, 0u, 0u, 0u, 0xAu, 0x03u);

    /* Continuous reference: 20,000 frames with a fade starting at frame 2000. */
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    memcpy(reference, buf, (size_t)2000u * 4u);
    kek_music_fade(&audio, 50u, 400u, 0);
    mix(18000u);
    memcpy(reference + (size_t)2000u * 4u, buf, (size_t)18000u * 4u);

    /* Mix 2000, skip 12000 in uneven splits, then mix the remaining 6000:
       the resumed audio must match the reference stream byte-for-byte. */
    kek_audio_init(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference, buf, 2000u * 4u);
    kek_music_fade(&audio, 50u, 400u, 0);
    kek_audio_skip(&audio, 137u);
    kek_audio_skip(&audio, 4863u);
    kek_audio_skip(&audio, 7000u);
    kek_audio_mix(&audio, resumed, 6000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference + (size_t)14000u * 4u, resumed, sizeof(resumed));

    /* Muted kek_audio_skip advances identically and does not lose song clock. */
    kek_audio_init(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    kek_music_fade(&audio, 50u, 400u, 0);
    st.enabled = 0u;
    kek_audio_configure(&audio, &st);
    kek_audio_skip(&audio, 12000u);
    st.enabled = 1u;
    kek_audio_configure(&audio, &st);
    kek_audio_mix(&audio, resumed, 6000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference + (size_t)14000u * 4u, resumed, sizeof(resumed));

    /* Paused music stays frozen during kek_audio_skip while SFX voices still advance. */
    memset(&sfx, 0, sizeof(sfx));
    sfx.data = (const uint8_t*)sfx_pcm;
    sfx.byte_size = sizeof(sfx_pcm);
    sfx.sample_count = 4u;
    sfx.sample_rate = 22050u;
    sfx.codec = KEK_SOUND_PCM16;

    kek_audio_init(&audio, &st);
    kek_music_play(&audio, &song, 0u, 1);
    mix(2000u);
    kek_music_pause(&audio);
    hv = kek_audio_play(&audio, &sfx, 1.f, 0.f, 1.f, 0);
    TEST_ASSERT_TRUE(kek_audio_is_playing(&audio, hv));
    kek_audio_skip(&audio, 5000u);
    TEST_ASSERT_FALSE(kek_audio_is_playing(&audio, hv));
    kek_music_resume(&audio);
    kek_music_fade(&audio, 50u, 400u, 0);
    kek_audio_mix(&audio, resumed, 6000u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(reference + (size_t)2000u * 4u, resumed, sizeof(resumed));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_calls_are_safe_without_audio_and_refuse_bad_songs);
    RUN_TEST(test_row_advances_after_exactly_the_expected_frames);
    RUN_TEST(test_speed_and_tempo_commands);
    RUN_TEST(test_tempo_is_fractional_frames);
    RUN_TEST(test_output_is_the_same_however_buffers_are_split);
    RUN_TEST(test_deterministic_mix_checksum);
    RUN_TEST(test_position_jump_and_pattern_break);
    RUN_TEST(test_pattern_loop_e6);
    RUN_TEST(test_pattern_delay_ee_repeats_the_row);
    RUN_TEST(test_note_delay_ed_and_note_cut_ec);
    RUN_TEST(test_transition_lands_on_the_next_pattern_boundary);
    RUN_TEST(test_transition_at_the_end_of_a_long_pattern_and_over_a_jump);
    RUN_TEST(test_pause_is_silent_and_resumes_where_it_was);
    RUN_TEST(test_fade_reaches_its_target_and_can_stop);
    RUN_TEST(test_loop_flag_and_restart_order);
    RUN_TEST(test_volume_slide_and_set_volume);
    RUN_TEST(test_fine_volume_and_fine_portamento_at_the_first_tick);
    RUN_TEST(test_portamento_up_down_and_tone_portamento);
    RUN_TEST(test_vibrato_arpeggio_and_retrigger);
    RUN_TEST(test_finetune_uses_protracker_tables);
    RUN_TEST(test_arpeggio_past_the_table_wraps);
    RUN_TEST(test_sample_offset);
    RUN_TEST(test_a_sample_that_does_not_loop_ends);
    RUN_TEST(test_looped_sample_with_a_start_loops_inside);
    RUN_TEST(test_panning_command_and_default_lrrl);
    RUN_TEST(test_mono_8_bit_output_and_pan_ignored);
    RUN_TEST(test_music_volume_scales_and_zero_silences_music_only);
    RUN_TEST(test_music_and_voices_sum_before_the_clamp);
    RUN_TEST(test_muted_mixer_keeps_the_song_clock);
    RUN_TEST(test_output_rate_change_keeps_timing_in_frames);
    RUN_TEST(test_f00_stops_the_song);
    RUN_TEST(test_skip_matches_mix_across_effects_fade_and_pause);
    return UNITY_END();
}
