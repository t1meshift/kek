#ifndef KEK_MUSIC_H
#define KEK_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#ifndef KEK_AUDIO_DEFINED
#define KEK_AUDIO_DEFINED
typedef struct KEK_Audio KEK_Audio;
#endif

/*
Tracker music: a ProTracker-style player inside the audio mixer. A song is a
.kmu file (docs/formats.md) the converter scripts/mod_to_kmu.py writes from a
.mod, loaded by kek_file_music_load() (kek_file_music.h) into the engine's
arena. The mixer (kek_audio_mix) plays it:

- Timing is counted in output frames, not in game frames: a tick is
  rate * 2.5 / BPM frames, to a fraction of a frame, so a song is the same
  sample for sample on DOS, SDL3 and the browser, however the platform sizes
  its buffers and however slowly the game runs.
- Music has channels of its own (the song's 4..8), never taken by sound
  effects. Their state lives in KEK_Audio, not in the engine's memory block.
- Nearest-neighbour, integers in the sample loop, no interpolation: what a
  486 can afford. Mixed with the voices before the final clamp, scaled by
  KEK_AudioSettings.music_volume and, when the output is stereo, panned (a
  MOD's LRRL, 75 percent apart, or the song's own 8xx).
- A song whose arena block is released stops, as a voice does.

Every call is safe with a NULL audio and does nothing.
*/

#define KEK_SONG_CHANNELS_MIN 4u
#define KEK_SONG_CHANNELS_MAX 8u
#define KEK_SONG_SAMPLES_MAX 31u
#define KEK_SONG_ORDERS_MAX 128u
#define KEK_SONG_PATTERNS_MAX 64u
#define KEK_SONG_ROWS 64u
#define KEK_SONG_NOTES 36u /* 1 = C-1 .. 36 = B-3, as ProTracker's period table */

/* One cell of a pattern, a pattern being KEK_SONG_ROWS rows of `channels`
   cells. Layout is the file's (kek_file_music.h). */
typedef struct KEK_SongCell {
    uint8_t note;   /* 0 none, 1..36 */
    uint8_t sample; /* 0 none, 1..samples_count */
    uint8_t effect; /* ProTracker's command, 0..15 */
    uint8_t param;  /* its two nibbles */
} KEK_SongCell;

typedef struct KEK_SongSample {
    const int8_t* data;       /* signed 8-bit PCM; NULL when empty */
    uint32_t length;          /* bytes, 0 for an empty slot */
    uint32_t loop_start;
    uint32_t loop_length;     /* 0: plays once; else >= 2 and start + length <= length */
    int8_t finetune;          /* -8..7 */
    uint8_t volume;           /* 0..64 */
} KEK_SongSample;

/* A song loaded from a .kmu file by kek_file_music_load(), or built by hand
   (arena_block 0: it then never stops on a release). kek_music_play copies
   this struct, so it need not stay where it was; what it points to must. */
typedef struct KEK_Song {
    uint8_t channels;       /* 4..8 */
    uint8_t samples_count;  /* 1..31 */
    uint8_t orders_count;   /* 1..128 */
    uint8_t restart_order;  /* where a looping song starts again, < orders_count */
    uint16_t patterns_count;
    uint8_t orders[KEK_SONG_ORDERS_MAX];
    KEK_SongSample samples[KEK_SONG_SAMPLES_MAX];
    const KEK_SongCell* cells; /* patterns_count * KEK_SONG_ROWS * channels, pattern-major, then row, then channel */
    size_t arena_block;
} KEK_Song;

/* The player's state. Public so KEK_Audio can hold it by value and tests can
   look inside; the game uses the functions below. */
typedef struct KEK_MusicChannel {
    const int8_t* data;
    uint32_t length;
    uint32_t loop_start;
    uint32_t loop_end;   /* loop_start + loop length, 0 if the sample plays once */
    uint32_t pos_int;
    uint32_t pos_frac;   /* 16 bits */
    uint32_t step_fp;    /* 16.16 sample bytes per output frame */
    int32_t gain_l;
    int32_t gain_r;
    int16_t pan;         /* -256 (left) .. 256 (right) */
    uint16_t period;     /* what slides move */
    uint16_t out_period; /* period with this tick's vibrato or arpeggio */
    uint16_t target_period;
    uint8_t active;      /* a sample is sounding */
    uint8_t sample;      /* 1-based, 0 none yet */
    uint8_t note;
    uint8_t delay_note;  /* ED: the note that starts at the delay tick, else 0 */
    uint8_t volume;      /* 0..64 */
    uint8_t out_volume;  /* volume with this tick's tremolo */
    int8_t finetune;
    uint8_t effect;
    uint8_t param;
    uint8_t porta_speed;
    uint8_t vib_speed, vib_depth, vib_pos, vib_wave;
    uint8_t trem_speed, trem_depth, trem_pos, trem_wave;
    uint8_t sample_offset;
    uint8_t loop_row;
    uint8_t loop_count;
} KEK_MusicChannel;

typedef struct KEK_MusicPlayer {
    KEK_Song song;
    KEK_MusicChannel ch[KEK_SONG_CHANNELS_MAX];
    uint8_t playing;
    uint8_t paused;
    uint8_t loop;
    uint8_t order;
    uint8_t row;
    uint8_t tick;
    uint8_t speed;
    uint8_t bpm;
    uint8_t repeat_row;   /* EE: this pass over the row is a repeat, no new notes */
    uint8_t delay;        /* EE: repeats still to play */
    uint8_t jump_flag, jump_order;
    uint8_t break_flag, break_row;
    uint8_t loop_flag, loop_row;
    uint8_t queued_valid, queued_order;
    uint8_t fade_stop;
    int32_t tick_rem;     /* 16.16 frames until the next tick */
    int32_t tick_len;     /* 16.16 frames in a tick */
    uint32_t step_num;    /* Paula clock << 16 over the output rate */
    int32_t fade_cur;     /* 16.16, 65536 = full */
    int32_t fade_target;
    int32_t fade_step;    /* per frame */
    uint32_t fade_frames; /* left of the fade; 0 = none running */
} KEK_MusicPlayer;

/* Starts song from order position `order` (an index into its order list, not
   a pattern number), replacing whatever played. With loop non-zero, running
   off the end of the order list starts again at the song's restart order;
   otherwise the music stops there. A B (position jump) that loops the song
   on itself never reaches the end. Volume is back to full and speed 6,
   125 BPM, as a MOD begins. Returns 0, leaving the music as it was, for a
   NULL audio or song, a song that is not valid or an order out of range. */
int kek_music_play(KEK_Audio* audio, const KEK_Song* song, uint32_t order, int loop);

/* Silences the music and forgets the song. */
void kek_music_stop(KEK_Audio* audio);

/* While paused the music neither sounds nor advances, and picks up where it
   was on resume. Sound effects go on. Idempotent. */
void kek_music_pause(KEK_Audio* audio);
void kek_music_resume(KEK_Audio* audio);

/* 1 while a song is loaded and not stopped (paused included). */
int kek_music_is_playing(const KEK_Audio* audio);
int kek_music_is_paused(const KEK_Audio* audio);

/* What is playing: the order position and the row of it, which change at the
   frame the row's first tick sounds. -1 when no song plays. */
int kek_music_order(const KEK_Audio* audio);
int kek_music_row(const KEK_Audio* audio);

/* Whether the song starts over when its orders run out; settable while it plays. */
void kek_music_set_loop(KEK_Audio* audio, int loop);

/* Ramps the music's own volume to `percent` (0..100, of full) over `ms`
   milliseconds of output, linearly, on top of music_volume. 0 ms is at once.
   With stop_when_done and a target of 0 the song stops when the ramp ends.
   A later fade replaces one running; kek_music_play resets it to full. */
void kek_music_fade(KEK_Audio* audio, uint32_t percent, uint32_t ms, int stop_when_done);

/* Queues a transition: at the next pattern boundary, the moment the song
   would move on to another order position (its last row, a B or a D, not an
   E6 loop or an EE repeat), it moves to `order`, row 0, instead. Everything
   sounding goes on, so a calm part and a combat part of one song switch
   without a seam; only the notes of the new position begin. Speed and tempo
   stay as they are until the new position's own F commands. One transition
   is queued at a time, a later call replaces it. Returns 0 for no song or
   an order out of range. */
int kek_music_queue(KEK_Audio* audio, uint32_t order);
void kek_music_cancel_queue(KEK_Audio* audio);
/* The queued order, or -1. */
int kek_music_queued(const KEK_Audio* audio);

#ifdef __cplusplus
}
#endif

#endif // KEK_MUSIC_H
