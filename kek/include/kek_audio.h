#ifndef KEK_AUDIO_H
#define KEK_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek_asset.h"
#include "kek_math.h"
#include "kek_music.h"

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

#ifndef KEK_AUDIO_DEFINED
#define KEK_AUDIO_DEFINED
typedef struct KEK_Audio KEK_Audio;
#endif

#ifndef KEK_CAMERA_DEFINED
#define KEK_CAMERA_DEFINED
typedef struct KEK_camera KEK_camera;
#endif

#define KEK_AUDIO_VOICES_MAX 16u
#define KEK_SOUND_NAME_MAX 16u
#define KEK_SOUND_BANK_MAX 64u
#define KEK_SOUND_FLAG_LOOP 1u
#define KEK_AUDIO_BLASTER_MAX 32u

typedef enum KEK_SoundCodec {
    KEK_SOUND_PCM8 = 0,
    KEK_SOUND_PCM16 = 1,
    KEK_SOUND_IMA_ADPCM = 2
} KEK_SoundCodec;

/*
Runtime audio settings consumed by KEK_Audio and the platform audio backend.
Initialized to kek_audio_settings_default() in kek_init() and updated live
via kek_set_audio_settings().
*/
typedef struct KEK_AudioSettings {
    uint8_t enabled;      /* 0 = muted, 1 = active */
    uint16_t sample_rate; /* 11025 or 22050 Hz */
    uint8_t channels;     /* 1 = mono, 2 = stereo */
    uint8_t bits;         /* 8 = unsigned 8-bit, 16 = signed 16-bit */
    uint8_t max_voices;   /* 1..KEK_AUDIO_VOICES_MAX */
    uint8_t sfx_volume;   /* 0..100 */
    uint8_t music_volume; /* 0..100, scales tracker music (kek_music.h) */
    /* Sound card hardware string for the DOS platform layer, in the syntax of
       the BLASTER environment variable ("A220 I5 D1 H5 T6"); [audio] blaster.
       kek never interprets it, it only carries and persists it so a game that
       rewrites kek.cfg from its menu does not lose it. NUL-terminated, at
       most KEK_AUDIO_BLASTER_MAX - 1 printable ASCII characters, empty by
       default (the platform then falls back to the environment). */
    char blaster[KEK_AUDIO_BLASTER_MAX];
} KEK_AudioSettings;

/* One sound sample buffer, either caller-owned static data (arena_block == 0)
   or part of a loaded .ksb bank in the engine's arena. */
typedef struct KEK_Sound {
    char name[KEK_SOUND_NAME_MAX];
    const uint8_t* data;
    uint32_t byte_size;
    uint32_t sample_count;
    uint16_t sample_rate;
    uint8_t codec;
    uint8_t flags;
    size_t arena_block;
} KEK_Sound;

/* A bank of named sounds loaded from a .ksb file via kek_file_sound_load(). */
typedef struct KEK_SoundBank {
    KEK_Sound sounds[KEK_SOUND_BANK_MAX];
    uint16_t sounds_count;
    const uint8_t* data;
    uint32_t data_size;
    size_t arena_block;
} KEK_SoundBank;

/* Opaque voice handle (0 is invalid). Packs slot index and generation so
   stopping or querying an expired handle never affects a reused slot. */
typedef uint32_t KEK_VoiceHandle;

typedef struct KEK_AudioVoice {
    const uint8_t* data;
    uint32_t byte_size;
    uint32_t sample_count;
    uint16_t sample_rate;
    uint8_t codec;
    uint8_t active;
    uint8_t looping;
    uint8_t is_3d;
    size_t arena_block;
    uint16_t generation;
    uint32_t age;

    float volume;
    float pan;
    float pitch;
    KEK_FVec3 pos;
    float max_dist;

    uint32_t pos_int;
    uint32_t pos_frac;
    uint32_t step_fp;

    uint32_t adpcm_pos;
    int32_t adpcm_sample;
    int32_t adpcm_step_idx;

    int32_t gain_l;
    int32_t gain_r;
    int32_t audibility;
} KEK_AudioVoice;

/* Software push-mixer owned by the caller or platform layer. Attached to an
   engine via kek_audio_attach() so settings changes and arena releases keep
   it synchronized without adding audio state to KEK_MEMORY_SIZE. The music
   player's state makes it a few KB larger than the voices alone. */
struct KEK_Audio {
    KEK_AudioSettings settings;
    KEK_AudioVoice voices[KEK_AUDIO_VOICES_MAX];
    KEK_FVec3 listener_pos;
    KEK_FVec3 listener_forward;
    KEK_FVec3 listener_right;
    uint32_t play_counter;
    /* The tracker player (kek_music.h): channels of its own beside the voices. */
    KEK_MusicPlayer music;
};

/* Default settings: enabled, 22050 Hz, stereo, 16-bit, 16 voices, sfx 80, music 70. */
KEK_AudioSettings kek_audio_settings_default(void);

/* Applies settings to the engine, sanitizing out-of-range values, increments
   audio_settings_version, and configures e->audio if attached. Passing NULL
   restores defaults. */
void kek_set_audio_settings(KEK_engine* e, const KEK_AudioSettings* settings);
KEK_AudioSettings kek_get_audio_settings(const KEK_engine* e);

/* Monotonic counter initialized to 1 in kek_init() and incremented whenever
   kek_set_audio_settings() runs (returns 0 if e is NULL). */
uint32_t kek_audio_settings_version(const KEK_engine* e);

/* Applies one [audio] entry from an INI callback into s.
   Keys: enabled (bool), rate (11025|22050), channels (1|2|mono|stereo),
   bits (8|16), voices (1..16), sfx_volume (0..100), music_volume (0..100),
   blaster (opaque text of up to KEK_AUDIO_BLASTER_MAX - 1 characters, may be
   empty; a longer value is rejected).
   Returns 1 if the entry belonged to [audio] and had a valid value, 0
   otherwise leaving s untouched. */
int kek_audio_settings_read_entry(KEK_AudioSettings* s, const char* section, const char* key, const char* value);

/* Writes [audio] and all eight keys to stream. Returns 1 on full write,
   0 on short write or invalid arguments. */
int kek_audio_settings_write(KEK_AssetStream* stream, const KEK_AudioSettings* s);

/* Attaches audio to e and configures it with e->audio_settings. Passing NULL
   detaches cleanly. */
void kek_audio_attach(KEK_engine* e, KEK_Audio* audio);

/* Sound bank lookup helpers. kek_sound_bank_find returns 0..sounds_count-1 or -1. */
int kek_sound_bank_find(const KEK_SoundBank* bank, const char* name);
const KEK_Sound* kek_sound_bank_get(const KEK_SoundBank* bank, int index);

/* Initializes or reconfigures a KEK_Audio mixer instance. Passing NULL for
   settings uses kek_audio_settings_default(). */
void kek_audio_init(KEK_Audio* audio, const KEK_AudioSettings* settings);
void kek_audio_configure(KEK_Audio* audio, const KEK_AudioSettings* settings);

/* Updates the 3D listener pose used for spatial attenuation and stereo panning. */
void kek_audio_set_listener(KEK_Audio* audio, KEK_FVec3 pos, KEK_FVec3 forward, KEK_FVec3 right);
void kek_audio_set_listener_camera(KEK_Audio* audio, const KEK_camera* camera);

/* Starts playing a 2D or 3D sound. Returns 0 if audio/sound is invalid or if
   a non-looping 3D sound is beyond max_dist. */
KEK_VoiceHandle kek_audio_play(KEK_Audio* audio, const KEK_Sound* sound,
                               float volume, float pan, float pitch, int loop);
KEK_VoiceHandle kek_audio_play_3d(KEK_Audio* audio, const KEK_Sound* sound, KEK_FVec3 pos,
                                  float volume, float max_dist, float pitch, int loop);

/* Convenience helpers that look up a named sound in bank and play it. */
KEK_VoiceHandle kek_audio_play_bank(KEK_Audio* audio, const KEK_SoundBank* bank, const char* name,
                                    float volume, float pan, float pitch);
KEK_VoiceHandle kek_audio_play_bank_3d(KEK_Audio* audio, const KEK_SoundBank* bank, const char* name,
                                       KEK_FVec3 pos, float volume, float max_dist, float pitch);

void kek_audio_stop(KEK_Audio* audio, KEK_VoiceHandle handle);
void kek_audio_stop_all(KEK_Audio* audio);
int kek_audio_is_playing(const KEK_Audio* audio, KEK_VoiceHandle handle);
uint32_t kek_audio_active_voices(const KEK_Audio* audio);

/* Mixes frames of audio into out_buffer according to audio->settings
   (mono/stereo x 8-bit unsigned/16-bit signed LE): the voices and, if one
   plays, the song, summed before the clamp. Uses an integer fixed-point inner
   loop with no dynamic allocation. The song's clock is the frames mixed, so
   it does not matter how they are split across calls. */
void kek_audio_mix(KEK_Audio* audio, void* out_buffer, uint32_t frames);

/* Advances active voices and tracker music by frames output frames without
   mixing or writing audio samples (the same clock advancement muted mixing
   performs). For platform backends recovering from a buffer underrun so song
   tempo and voice timing stay locked to real time. Safe with NULL audio or
   frames == 0. */
void kek_audio_skip(KEK_Audio* audio, uint32_t frames);

#ifdef __cplusplus
}
#endif

#endif // KEK_AUDIO_H
