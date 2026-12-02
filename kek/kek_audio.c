#include <math.h>
#include <string.h>
#include "kek_audio.h"
#include "kek.h"
#include "kek_cfg.h"
#include "kek_internal.h"

#define KEK_AUDIO_MIX_CHUNK 256u
#define KEK_AUDIO_DEFAULT_MAX_DIST 16.f

static const int8_t KEK_IMA_INDEX_TABLE_[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const int16_t KEK_IMA_STEP_TABLE_[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static char kek_audio_lower_(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int kek_audio_eq_nocase_trimmed_(const char* a, const char* b) {
    size_t start = 0u;
    size_t end;
    size_t i = 0u;

    if (!a || !b) {
        return 0;
    }
    end = strlen(a);
    while (start < end && (a[start] == ' ' || a[start] == '\t')) {
        ++start;
    }
    while (end > start && (a[end - 1u] == ' ' || a[end - 1u] == '\t')) {
        --end;
    }
    while (start + i < end && b[i] != '\0') {
        if (kek_audio_lower_(a[start + i]) != kek_audio_lower_(b[i])) {
            return 0;
        }
        ++i;
    }
    return (start + i == end) && (b[i] == '\0');
}

static int kek_audio_finite_(float v) {
    return v == v && v - v == 0.f;
}

static int kek_audio_finite3_(KEK_FVec3 v) {
    return kek_audio_finite_(v.x) && kek_audio_finite_(v.y) && kek_audio_finite_(v.z);
}

static KEK_AudioSettings kek_audio_settings_sanitize_(const KEK_AudioSettings* in) {
    KEK_AudioSettings out = kek_audio_settings_default();
    size_t i;

    if (!in) {
        return out;
    }
    out.enabled = (uint8_t)(in->enabled != 0u);
    out.sample_rate = (in->sample_rate == 11025u || in->sample_rate == 22050u)
                          ? in->sample_rate
                          : 22050u;
    out.channels = (in->channels == 1u) ? 1u : 2u;
    out.bits = (in->bits == 8u) ? 8u : 16u;
    out.max_voices = (in->max_voices >= 1u && in->max_voices <= KEK_AUDIO_VOICES_MAX)
                         ? in->max_voices
                         : (uint8_t)KEK_AUDIO_VOICES_MAX;
    out.sfx_volume = (in->sfx_volume <= 100u) ? in->sfx_volume : 100u;
    out.music_volume = (in->music_volume <= 100u) ? in->music_volume : 100u;
    /* Printable ASCII only, cut at the first other byte: the cfg writer
       refuses control characters, and one stray byte must not make the whole
       [audio] section fail to save. */
    for (i = 0u; i + 1u < KEK_AUDIO_BLASTER_MAX; ++i) {
        unsigned char c = (unsigned char)in->blaster[i];
        if (c < 0x20u || c > 0x7Eu) {
            break;
        }
        out.blaster[i] = (char)c;
    }
    return out;
}

KEK_AudioSettings kek_audio_settings_default(void) {
    KEK_AudioSettings s;
    memset(&s, 0, sizeof(s));
    s.enabled = 1u;
    s.sample_rate = 22050u;
    s.channels = 2u;
    s.bits = 16u;
    s.max_voices = (uint8_t)KEK_AUDIO_VOICES_MAX;
    s.sfx_volume = 80u;
    s.music_volume = 70u;
    return s;
}

void kek_set_audio_settings(KEK_engine* e, const KEK_AudioSettings* settings) {
    if (!e) {
        return;
    }
    e->audio_settings = kek_audio_settings_sanitize_(settings);
    ++e->audio_settings_version;
    if (e->audio) {
        kek_audio_configure(e->audio, &e->audio_settings);
    }
}

KEK_AudioSettings kek_get_audio_settings(const KEK_engine* e) {
    if (!e) {
        return kek_audio_settings_default();
    }
    return e->audio_settings;
}

uint32_t kek_audio_settings_version(const KEK_engine* e) {
    return e ? e->audio_settings_version : 0u;
}

int kek_audio_settings_read_entry(KEK_AudioSettings* s, const char* section, const char* key, const char* value) {
    int b = 0;
    int32_t iv = 0;

    if (!s || !section || !key || !value) {
        return 0;
    }
    if (!kek_audio_eq_nocase_trimmed_(section, "audio")) {
        return 0;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "enabled")) {
        if (!kek_cfg_parse_bool(value, &b)) {
            return 0;
        }
        s->enabled = (uint8_t)(b != 0);
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "rate")) {
        if (!kek_cfg_parse_int(value, &iv) || (iv != 11025 && iv != 22050)) {
            return 0;
        }
        s->sample_rate = (uint16_t)iv;
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "channels")) {
        if (kek_audio_eq_nocase_trimmed_(value, "1") || kek_audio_eq_nocase_trimmed_(value, "mono")) {
            s->channels = 1u;
            return 1;
        }
        if (kek_audio_eq_nocase_trimmed_(value, "2") || kek_audio_eq_nocase_trimmed_(value, "stereo")) {
            s->channels = 2u;
            return 1;
        }
        return 0;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "bits")) {
        if (!kek_cfg_parse_int(value, &iv) || (iv != 8 && iv != 16)) {
            return 0;
        }
        s->bits = (uint8_t)iv;
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "voices")) {
        if (!kek_cfg_parse_int(value, &iv) || iv < 1 || iv > (int32_t)KEK_AUDIO_VOICES_MAX) {
            return 0;
        }
        s->max_voices = (uint8_t)iv;
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "sfx_volume")) {
        if (!kek_cfg_parse_int(value, &iv) || iv < 0 || iv > 100) {
            return 0;
        }
        s->sfx_volume = (uint8_t)iv;
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "music_volume")) {
        if (!kek_cfg_parse_int(value, &iv) || iv < 0 || iv > 100) {
            return 0;
        }
        s->music_volume = (uint8_t)iv;
        return 1;
    }

    if (kek_audio_eq_nocase_trimmed_(key, "blaster")) {
        size_t start = 0u;
        size_t end = strlen(value);

        while (start < end && (value[start] == ' ' || value[start] == '\t')) {
            ++start;
        }
        while (end > start && (value[end - 1u] == ' ' || value[end - 1u] == '\t')) {
            --end;
        }
        if (end - start >= KEK_AUDIO_BLASTER_MAX) {
            return 0;
        }
        memset(s->blaster, 0, sizeof(s->blaster));
        memcpy(s->blaster, value + start, end - start);
        return 1;
    }

    return 0;
}

int kek_audio_settings_write(KEK_AssetStream* stream, const KEK_AudioSettings* s) {
    KEK_AudioSettings sanitized;

    if (!stream || !s) {
        return 0;
    }
    sanitized = kek_audio_settings_sanitize_(s);
    return kek_cfg_write_section(stream, "audio")
        && kek_cfg_write_bool(stream, "enabled", sanitized.enabled)
        && kek_cfg_write_int(stream, "rate", (int32_t)sanitized.sample_rate)
        && kek_cfg_write_str(stream, "channels", sanitized.channels == 1u ? "mono" : "stereo")
        && kek_cfg_write_int(stream, "bits", (int32_t)sanitized.bits)
        && kek_cfg_write_int(stream, "voices", (int32_t)sanitized.max_voices)
        && kek_cfg_write_int(stream, "sfx_volume", (int32_t)sanitized.sfx_volume)
        && kek_cfg_write_int(stream, "music_volume", (int32_t)sanitized.music_volume)
        && kek_cfg_write_str(stream, "blaster", sanitized.blaster);
}

void kek_audio_attach(KEK_engine* e, KEK_Audio* audio) {
    if (!e) {
        return;
    }
    e->audio = audio;
    if (audio) {
        kek_audio_configure(audio, &e->audio_settings);
    }
}

int kek_sound_bank_find(const KEK_SoundBank* bank, const char* name) {
    if (!bank || !name || name[0] == '\0') {
        return -1;
    }
    for (uint16_t i = 0; i < bank->sounds_count; ++i) {
        if (strncmp(bank->sounds[i].name, name, KEK_SOUND_NAME_MAX) == 0) {
            return (int)i;
        }
    }
    return -1;
}

const KEK_Sound* kek_sound_bank_get(const KEK_SoundBank* bank, int index) {
    if (!bank || index < 0 || (uint16_t)index >= bank->sounds_count) {
        return 0;
    }
    return &bank->sounds[index];
}

static uint16_t kek_audio_next_gen_(uint16_t gen) {
    gen = (uint16_t)(gen + 1u);
    return gen == 0u ? 1u : gen;
}

static KEK_VoiceHandle kek_audio_make_handle_(uint32_t slot, uint16_t gen) {
    return ((uint32_t)gen << 8) | (slot & 0xFFu);
}

static void kek_audio_deactivate_voice_(KEK_AudioVoice* v) {
    v->active = 0u;
    v->data = 0;
    v->arena_block = 0u;
    v->generation = kek_audio_next_gen_(v->generation);
}

static int32_t kek_audio_read_i16_le_(const uint8_t* p) {
    uint16_t u = (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
    return (u >= 0x8000u) ? ((int32_t)u - 65536) : (int32_t)u;
}

static void kek_audio_write_i16_le_(uint8_t* p, int32_t sample) {
    uint16_t u = (uint16_t)((sample < 0) ? (sample + 65536) : sample);
    p[0] = (uint8_t)(u & 0xFFu);
    p[1] = (uint8_t)(u >> 8);
}

static void kek_audio_adpcm_reset_(KEK_AudioVoice* v) {
    int32_t step_idx;

    v->adpcm_pos = 0u;
    v->adpcm_sample = kek_audio_read_i16_le_(v->data);
    step_idx = (int32_t)v->data[2];
    if (step_idx < 0) {
        step_idx = 0;
    } else if (step_idx > 88) {
        step_idx = 88;
    }
    v->adpcm_step_idx = step_idx;
}

static uint32_t kek_audio_calc_step_fp_(uint16_t src_rate, float pitch, uint16_t dst_rate) {
    double ratio;
    double fp;

    if (!(kek_audio_finite_(pitch) && pitch > 0.f)) {
        pitch = 1.f;
    } else if (pitch < 0.0625f) {
        pitch = 0.0625f;
    } else if (pitch > 16.f) {
        pitch = 16.f;
    }
    ratio = ((double)src_rate * (double)pitch) / (double)dst_rate;
    fp = ratio * 65536.0 + 0.5;
    if (fp < 1.0) {
        return 1u;
    }
    if (fp > (double)0x7FFFFFFFu) {
        return 0x7FFFFFFFu;
    }
    return (uint32_t)fp;
}

static void kek_audio_update_voice_gains_(const KEK_Audio* audio, KEK_AudioVoice* v) {
    float master = (float)audio->settings.sfx_volume / 100.f;
    float gain = v->volume * master;
    float pan = v->pan;

    if (v->is_3d) {
        float max_d = (v->max_dist > 0.f) ? v->max_dist : KEK_AUDIO_DEFAULT_MAX_DIST;
        float dx = v->pos.x - audio->listener_pos.x;
        float dy = v->pos.y - audio->listener_pos.y;
        float dz = v->pos.z - audio->listener_pos.z;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);

        if (!(dist < max_d)) {
            v->gain_l = 0;
            v->gain_r = 0;
            v->audibility = 0;
            return;
        }
        gain *= (1.f - dist / max_d);
        if (dist > 1e-6f) {
            float dot = (dx * audio->listener_right.x
                         + dy * audio->listener_right.y
                         + dz * audio->listener_right.z) / dist;
            float pan_scale = (dist < 0.5f) ? (dist * 2.f) : 1.f;
            pan = dot * pan_scale;
            if (pan < -1.f) {
                pan = -1.f;
            } else if (pan > 1.f) {
                pan = 1.f;
            }
        } else {
            pan = 0.f;
        }
    }

    if (!(gain > 0.f)) {
        v->gain_l = 0;
        v->gain_r = 0;
        v->audibility = 0;
        return;
    }

    if (audio->settings.channels == 1u) {
        int32_t g = (int32_t)(gain * 256.f + 0.5f);
        if (g > 256) {
            g = 256;
        }
        v->gain_l = g;
        v->gain_r = g;
        v->audibility = g;
    } else {
        float gl = (pan <= 0.f) ? gain : gain * (1.f - pan);
        float gr = (pan >= 0.f) ? gain : gain * (1.f + pan);
        int32_t il = (int32_t)(gl * 256.f + 0.5f);
        int32_t ir = (int32_t)(gr * 256.f + 0.5f);

        if (il > 256) {
            il = 256;
        }
        if (ir > 256) {
            ir = 256;
        }
        v->gain_l = il;
        v->gain_r = ir;
        v->audibility = (il > ir) ? il : ir;
    }
}

static void kek_audio_update_all_gains_(KEK_Audio* audio) {
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        if (audio->voices[i].active) {
            kek_audio_update_voice_gains_(audio, &audio->voices[i]);
        }
    }
}

void kek_audio_init(KEK_Audio* audio, const KEK_AudioSettings* settings) {
    if (!audio) {
        return;
    }
    memset(audio, 0, sizeof(*audio));
    audio->settings = kek_audio_settings_sanitize_(settings);
    audio->listener_pos = (KEK_FVec3){ 0.f, 0.f, 0.f };
    audio->listener_forward = (KEK_FVec3){ 0.f, 0.f, 1.f };
    audio->listener_right = (KEK_FVec3){ 1.f, 0.f, 0.f };
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        audio->voices[i].generation = 1u;
    }
}

void kek_audio_configure(KEK_Audio* audio, const KEK_AudioSettings* settings) {
    if (!audio) {
        return;
    }
    audio->settings = kek_audio_settings_sanitize_(settings);
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        KEK_AudioVoice* v = &audio->voices[i];
        if (!v->active) {
            continue;
        }
        if (i >= audio->settings.max_voices) {
            kek_audio_deactivate_voice_(v);
            continue;
        }
        v->step_fp = kek_audio_calc_step_fp_(v->sample_rate, v->pitch, audio->settings.sample_rate);
        kek_audio_update_voice_gains_(audio, v);
    }
    kek_music_retune_(audio);
}

void kek_audio_set_listener(KEK_Audio* audio, KEK_FVec3 pos, KEK_FVec3 forward, KEK_FVec3 right) {
    float fwd_len_sq;
    float right_len_sq;

    if (!audio) {
        return;
    }
    if (kek_audio_finite3_(pos)) {
        audio->listener_pos = pos;
    }
    fwd_len_sq = forward.x * forward.x + forward.y * forward.y + forward.z * forward.z;
    if (kek_audio_finite3_(forward) && fwd_len_sq > 1e-12f) {
        float inv = 1.f / sqrtf(fwd_len_sq);
        audio->listener_forward = (KEK_FVec3){ forward.x * inv, forward.y * inv, forward.z * inv };
    } else {
        audio->listener_forward = (KEK_FVec3){ 0.f, 0.f, 1.f };
    }
    right_len_sq = right.x * right.x + right.y * right.y + right.z * right.z;
    if (kek_audio_finite3_(right) && right_len_sq > 1e-12f) {
        float inv = 1.f / sqrtf(right_len_sq);
        audio->listener_right = (KEK_FVec3){ right.x * inv, right.y * inv, right.z * inv };
    } else {
        audio->listener_right = (KEK_FVec3){ 1.f, 0.f, 0.f };
    }
    kek_audio_update_all_gains_(audio);
}

void kek_audio_set_listener_camera(KEK_Audio* audio, const KEK_camera* camera) {
    KEK_Mat3 m;
    KEK_FVec3 right;
    KEK_FVec3 forward;

    if (!audio || !camera) {
        return;
    }
    m = kek_mat3_from_euler(camera->rotation);
    right = (KEK_FVec3){ m.m[0], m.m[3], m.m[6] };
    forward = (KEK_FVec3){ m.m[2], m.m[5], m.m[8] };
    kek_audio_set_listener(audio, camera->position, forward, right);
}

static int kek_audio_sound_valid_(const KEK_Sound* sound) {
    if (!sound || !sound->data || sound->sample_count == 0u || sound->sample_rate == 0u) {
        return 0;
    }
    switch (sound->codec) {
        case KEK_SOUND_PCM8:
            return sound->byte_size >= sound->sample_count;
        case KEK_SOUND_PCM16:
            return sound->sample_count <= UINT32_MAX / 2u
                && sound->byte_size >= sound->sample_count * 2u;
        case KEK_SOUND_IMA_ADPCM:
            return sound->byte_size >= 4u + (sound->sample_count / 2u);
        default:
            return 0;
    }
}

static uint32_t kek_audio_pick_slot_(KEK_Audio* audio) {
    uint32_t max_v = audio->settings.max_voices;
    int32_t best_nonloop_slot = -1;
    int32_t best_nonloop_aud = INT32_MAX;
    uint32_t best_nonloop_age = UINT32_MAX;
    int32_t best_loop_slot = -1;
    int32_t best_loop_aud = INT32_MAX;
    uint32_t best_loop_age = UINT32_MAX;

    if (max_v < 1u) {
        max_v = 1u;
    } else if (max_v > KEK_AUDIO_VOICES_MAX) {
        max_v = KEK_AUDIO_VOICES_MAX;
    }

    for (uint32_t i = 0u; i < max_v; ++i) {
        if (!audio->voices[i].active) {
            return i;
        }
    }

    kek_audio_update_all_gains_(audio);

    for (uint32_t i = 0u; i < max_v; ++i) {
        const KEK_AudioVoice* v = &audio->voices[i];
        if (!v->looping) {
            if (best_nonloop_slot < 0
                || v->audibility < best_nonloop_aud
                || (v->audibility == best_nonloop_aud && v->age < best_nonloop_age)) {
                best_nonloop_slot = (int32_t)i;
                best_nonloop_aud = v->audibility;
                best_nonloop_age = v->age;
            }
        } else {
            if (best_loop_slot < 0
                || v->audibility < best_loop_aud
                || (v->audibility == best_loop_aud && v->age < best_loop_age)) {
                best_loop_slot = (int32_t)i;
                best_loop_aud = v->audibility;
                best_loop_age = v->age;
            }
        }
    }

    if (best_nonloop_slot >= 0) {
        return (uint32_t)best_nonloop_slot;
    }
    return (best_loop_slot >= 0) ? (uint32_t)best_loop_slot : 0u;
}

static KEK_VoiceHandle kek_audio_start_voice_(KEK_Audio* audio, const KEK_Sound* sound,
                                              int is_3d, KEK_FVec3 pos, float max_dist,
                                              float volume, float pan, float pitch, int loop) {
    uint8_t looping;
    uint32_t slot;
    KEK_AudioVoice* v;
    uint16_t gen;

    if (!audio || !kek_audio_sound_valid_(sound)) {
        return 0u;
    }
    looping = (uint8_t)((loop != 0) || ((sound->flags & KEK_SOUND_FLAG_LOOP) != 0u));

    if (!(kek_audio_finite_(volume) && volume > 0.f)) {
        volume = 0.f;
    } else if (volume > 1.f) {
        volume = 1.f;
    }
    if (!kek_audio_finite_(pan)) {
        pan = 0.f;
    } else if (pan < -1.f) {
        pan = -1.f;
    } else if (pan > 1.f) {
        pan = 1.f;
    }
    if (!(kek_audio_finite_(pitch) && pitch > 0.f)) {
        pitch = 1.f;
    }

    if (is_3d) {
        float effective_max;
        float dx, dy, dz, dist;
        if (!kek_audio_finite3_(pos)) {
            return 0u;
        }
        effective_max = (kek_audio_finite_(max_dist) && max_dist > 0.f)
                            ? max_dist
                            : KEK_AUDIO_DEFAULT_MAX_DIST;
        max_dist = effective_max;
        dx = pos.x - audio->listener_pos.x;
        dy = pos.y - audio->listener_pos.y;
        dz = pos.z - audio->listener_pos.z;
        dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (!looping && !(dist < max_dist)) {
            return 0u;
        }
    }

    slot = kek_audio_pick_slot_(audio);
    v = &audio->voices[slot];
    gen = kek_audio_next_gen_(v->generation);

    memset(v, 0, sizeof(*v));
    v->data = sound->data;
    v->byte_size = sound->byte_size;
    v->sample_count = sound->sample_count;
    v->sample_rate = sound->sample_rate;
    v->codec = sound->codec;
    v->active = 1u;
    v->looping = looping;
    v->is_3d = (uint8_t)(is_3d != 0);
    v->arena_block = sound->arena_block;
    v->generation = gen;
    v->age = ++audio->play_counter;

    v->volume = volume;
    v->pan = pan;
    v->pitch = pitch;
    v->pos = pos;
    v->max_dist = max_dist;
    v->step_fp = kek_audio_calc_step_fp_(sound->sample_rate, pitch, audio->settings.sample_rate);

    if (v->codec == KEK_SOUND_IMA_ADPCM) {
        kek_audio_adpcm_reset_(v);
    }
    kek_audio_update_voice_gains_(audio, v);
    return kek_audio_make_handle_(slot, gen);
}

KEK_VoiceHandle kek_audio_play(KEK_Audio* audio, const KEK_Sound* sound,
                               float volume, float pan, float pitch, int loop) {
    return kek_audio_start_voice_(audio, sound, 0, (KEK_FVec3){ 0.f, 0.f, 0.f }, 0.f,
                                  volume, pan, pitch, loop);
}

KEK_VoiceHandle kek_audio_play_3d(KEK_Audio* audio, const KEK_Sound* sound, KEK_FVec3 pos,
                                  float volume, float max_dist, float pitch, int loop) {
    return kek_audio_start_voice_(audio, sound, 1, pos, max_dist, volume, 0.f, pitch, loop);
}

KEK_VoiceHandle kek_audio_play_bank(KEK_Audio* audio, const KEK_SoundBank* bank, const char* name,
                                    float volume, float pan, float pitch) {
    int idx = kek_sound_bank_find(bank, name);
    if (idx < 0) {
        return 0u;
    }
    return kek_audio_play(audio, &bank->sounds[idx], volume, pan, pitch, 0);
}

KEK_VoiceHandle kek_audio_play_bank_3d(KEK_Audio* audio, const KEK_SoundBank* bank, const char* name,
                                       KEK_FVec3 pos, float volume, float max_dist, float pitch) {
    int idx = kek_sound_bank_find(bank, name);
    if (idx < 0) {
        return 0u;
    }
    return kek_audio_play_3d(audio, &bank->sounds[idx], pos, volume, max_dist, pitch, 0);
}

static KEK_AudioVoice* kek_audio_lookup_voice_(KEK_Audio* audio, KEK_VoiceHandle handle) {
    uint32_t slot;
    uint32_t gen;
    KEK_AudioVoice* v;

    if (!audio || handle == 0u) {
        return 0;
    }
    slot = handle & 0xFFu;
    gen = handle >> 8;
    if (slot >= KEK_AUDIO_VOICES_MAX || gen == 0u || gen > 0xFFFFu) {
        return 0;
    }
    v = &audio->voices[slot];
    if (!v->active || (uint32_t)v->generation != gen) {
        return 0;
    }
    return v;
}

void kek_audio_stop(KEK_Audio* audio, KEK_VoiceHandle handle) {
    KEK_AudioVoice* v = kek_audio_lookup_voice_(audio, handle);
    if (v) {
        kek_audio_deactivate_voice_(v);
    }
}

void kek_audio_stop_all(KEK_Audio* audio) {
    if (!audio) {
        return;
    }
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        if (audio->voices[i].active) {
            kek_audio_deactivate_voice_(&audio->voices[i]);
        }
    }
}

int kek_audio_is_playing(const KEK_Audio* audio, KEK_VoiceHandle handle) {
    uint32_t slot;
    uint32_t gen;
    const KEK_AudioVoice* v;

    if (!audio || handle == 0u) {
        return 0;
    }
    slot = handle & 0xFFu;
    gen = handle >> 8;
    if (slot >= KEK_AUDIO_VOICES_MAX || gen == 0u || gen > 0xFFFFu) {
        return 0;
    }
    v = &audio->voices[slot];
    return v->active && (uint32_t)v->generation == gen;
}

uint32_t kek_audio_active_voices(const KEK_Audio* audio) {
    uint32_t count = 0u;

    if (!audio) {
        return 0u;
    }
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        if (audio->voices[i].active) {
            ++count;
        }
    }
    return count;
}

void kek_audio_release_arena_(KEK_engine* e, KEK_ArenaMark mark) {
    if (!e || !e->audio) {
        return;
    }
    kek_music_release_arena_(e->audio, mark);
    for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
        KEK_AudioVoice* v = &e->audio->voices[i];
        if (v->active && v->arena_block != 0u && kek_arena_block_after(v->arena_block, mark)) {
            kek_audio_deactivate_voice_(v);
        }
    }
}

static void kek_audio_advance_voice_(KEK_AudioVoice* v, uint32_t frames) {
    uint64_t total_fp = (uint64_t)frames * (uint64_t)v->step_fp;
    uint64_t pos_fp = ((uint64_t)v->pos_int << 16) + (uint64_t)v->pos_frac + total_fp;
    uint64_t new_int = pos_fp >> 16;

    v->pos_frac = (uint32_t)(pos_fp & 0xFFFFu);
    if (new_int >= (uint64_t)v->sample_count) {
        if (!v->looping) {
            kek_audio_deactivate_voice_(v);
            return;
        }
        v->pos_int = (uint32_t)(new_int % (uint64_t)v->sample_count);
        if (v->codec == KEK_SOUND_IMA_ADPCM) {
            kek_audio_adpcm_reset_(v);
        }
    } else {
        v->pos_int = (uint32_t)new_int;
    }
}

/* The span loops below are the mixer's hot path (on a 486DX2-66 four SFX
   voices at 22050 Hz stereo cost 7 ms a 30 fps frame through one generic
   loop). Each runs n frames that cannot reach the end of the sample, so the
   end test, the codec switch and the channel test are out of the loop; the
   position lives in locals, because every store to accum (int32_t) may alias
   the voice's uint32_t fields and would otherwise force them back to memory.
   Output is bit-identical to the generic loop they replace. */

/* PCM8: (x - 128) * 256 * gain / 256 is exactly (x - 128) * gain. */
static void kek_audio_span_pcm8_(KEK_AudioVoice* v, int32_t* out, uint32_t n, uint32_t out_channels) {
    const uint8_t* data = v->data;
    uint32_t pos = v->pos_int;
    uint32_t frac = v->pos_frac;
    const uint32_t step = v->step_fp;
    const int32_t gl = v->gain_l;
    const int32_t gr = v->gain_r;

    if (out_channels == 1u) {
        for (uint32_t i = 0u; i < n; ++i) {
            out[i] += ((int32_t)data[pos] - 128) * gl;
            frac += step;
            pos += frac >> 16;
            frac &= 0xFFFFu;
        }
    } else {
        for (uint32_t i = 0u; i < n; ++i) {
            int32_t s = (int32_t)data[pos] - 128;
            out[0] += s * gl;
            out[1] += s * gr;
            out += 2;
            frac += step;
            pos += frac >> 16;
            frac &= 0xFFFFu;
        }
    }
    v->pos_int = pos;
    v->pos_frac = frac;
}

static void kek_audio_span_pcm16_(KEK_AudioVoice* v, int32_t* out, uint32_t n, uint32_t out_channels) {
    const uint8_t* data = v->data;
    uint32_t pos = v->pos_int;
    uint32_t frac = v->pos_frac;
    const uint32_t step = v->step_fp;
    const int32_t gl = v->gain_l;
    const int32_t gr = v->gain_r;

    for (uint32_t i = 0u; i < n; ++i) {
        int32_t s = kek_audio_read_i16_le_(data + (size_t)pos * 2u);
        if (out_channels == 1u) {
            out[i] += (s * gl) / 256;
        } else {
            out[0] += (s * gl) / 256;
            out[1] += (s * gr) / 256;
            out += 2;
        }
        frac += step;
        pos += frac >> 16;
        frac &= 0xFFFFu;
    }
    v->pos_int = pos;
    v->pos_frac = frac;
}

/* IMA-ADPCM, decoded as the position passes each nibble: the decoder state
   in locals too, one nibble a source sample. */
static void kek_audio_span_adpcm_(KEK_AudioVoice* v, int32_t* out, uint32_t n, uint32_t out_channels) {
    const uint8_t* data = v->data;
    const uint32_t bytes = v->byte_size;
    uint32_t pos = v->pos_int;
    uint32_t frac = v->pos_frac;
    const uint32_t step = v->step_fp;
    const int32_t gl = v->gain_l;
    const int32_t gr = v->gain_r;
    uint32_t dec = v->adpcm_pos;
    int32_t pred = v->adpcm_sample;
    int32_t idx = v->adpcm_step_idx;

    for (uint32_t i = 0u; i < n; ++i) {
        while (dec < pos) {
            uint32_t byte_idx = 4u + (dec >> 1);
            uint32_t byte_val = (byte_idx < bytes) ? data[byte_idx] : 0u;
            uint32_t nib = (dec & 1u) ? (byte_val >> 4) : (byte_val & 0x0Fu);
            int32_t st = KEK_IMA_STEP_TABLE_[idx];
            int32_t diff = st >> 3;

            if (nib & 4u) {
                diff += st;
            }
            if (nib & 2u) {
                diff += st >> 1;
            }
            if (nib & 1u) {
                diff += st >> 2;
            }
            pred = (nib & 8u) ? pred - diff : pred + diff;
            if (pred > 32767) {
                pred = 32767;
            } else if (pred < -32768) {
                pred = -32768;
            }
            idx += KEK_IMA_INDEX_TABLE_[nib];
            if (idx < 0) {
                idx = 0;
            } else if (idx > 88) {
                idx = 88;
            }
            ++dec;
        }
        if (out_channels == 1u) {
            out[i] += (pred * gl) / 256;
        } else {
            out[0] += (pred * gl) / 256;
            out[1] += (pred * gr) / 256;
            out += 2;
        }
        frac += step;
        pos += frac >> 16;
        frac &= 0xFFFFu;
    }
    v->pos_int = pos;
    v->pos_frac = frac;
    v->adpcm_pos = dec;
    v->adpcm_sample = pred;
    v->adpcm_step_idx = idx;
}

static void kek_audio_mix_voice_(KEK_AudioVoice* v, int32_t* accum, uint32_t frames, uint32_t out_channels) {
    uint32_t f = 0u;

    while (f < frames) {
        uint64_t room;
        uint32_t n;

        if (v->pos_int >= v->sample_count) {
            if (!v->looping) {
                kek_audio_deactivate_voice_(v);
                return;
            }
            v->pos_int %= v->sample_count;
            if (v->codec == KEK_SOUND_IMA_ADPCM) {
                kek_audio_adpcm_reset_(v);
            }
        }
        /* Frame k reads pos + (frac + k * step) >> 16, which stays inside
           the sample while frac + k * step < (count - pos) << 16. */
        room = ((uint64_t)(v->sample_count - v->pos_int) << 16) - v->pos_frac;
        n = frames - f;
        if (room < (uint64_t)n * v->step_fp) {
            n = (uint32_t)((room + v->step_fp - 1u) / v->step_fp);
        }
        switch (v->codec) {
            case KEK_SOUND_PCM8:
                kek_audio_span_pcm8_(v, accum + (size_t)f * out_channels, n, out_channels);
                break;
            case KEK_SOUND_PCM16:
                kek_audio_span_pcm16_(v, accum + (size_t)f * out_channels, n, out_channels);
                break;
            case KEK_SOUND_IMA_ADPCM:
                kek_audio_span_adpcm_(v, accum + (size_t)f * out_channels, n, out_channels);
                break;
            default:
                kek_audio_advance_voice_(v, n);
                if (!v->active) {
                    return;
                }
                break;
        }
        f += n;
    }

    if (v->pos_int >= v->sample_count) {
        if (!v->looping) {
            kek_audio_deactivate_voice_(v);
        } else {
            v->pos_int %= v->sample_count;
            if (v->codec == KEK_SOUND_IMA_ADPCM) {
                kek_audio_adpcm_reset_(v);
            }
        }
    }
}

void kek_audio_mix(KEK_Audio* audio, void* out_buffer, uint32_t frames) {
    uint32_t out_channels;
    uint32_t out_bits;
    uint32_t bytes_per_frame;
    uint8_t* out_bytes;
    uint32_t remaining;

    if (!audio || !out_buffer || frames == 0u) {
        return;
    }

    out_channels = (audio->settings.channels == 1u) ? 1u : 2u;
    out_bits = (audio->settings.bits == 8u) ? 8u : 16u;
    bytes_per_frame = out_channels * (out_bits == 8u ? 1u : 2u);
    out_bytes = (uint8_t*)out_buffer;
    remaining = frames;

    if (audio->settings.enabled) {
        kek_audio_update_all_gains_(audio);
    }

    while (remaining > 0u) {
        uint32_t chunk = (remaining > KEK_AUDIO_MIX_CHUNK) ? KEK_AUDIO_MIX_CHUNK : remaining;
        int32_t accum[KEK_AUDIO_MIX_CHUNK * 2u];

        if (!audio->settings.enabled) {
            size_t chunk_bytes = (size_t)chunk * bytes_per_frame;
            memset(out_bytes, out_bits == 8u ? 128 : 0, chunk_bytes);
            for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
                if (audio->voices[i].active) {
                    kek_audio_advance_voice_(&audio->voices[i], chunk);
                }
            }
            kek_music_skip_(audio, chunk);
        } else {
            uint32_t total_samples = chunk * out_channels;

            memset(accum, 0, (size_t)total_samples * sizeof(int32_t));
            kek_music_mix_(audio, accum, chunk, out_channels);
            for (uint32_t i = 0u; i < KEK_AUDIO_VOICES_MAX; ++i) {
                KEK_AudioVoice* v = &audio->voices[i];
                if (!v->active) {
                    continue;
                }
                if (v->gain_l == 0 && v->gain_r == 0) {
                    kek_audio_advance_voice_(v, chunk);
                } else {
                    kek_audio_mix_voice_(v, accum, chunk, out_channels);
                }
            }

            if (out_bits == 16u) {
                for (uint32_t i = 0u; i < total_samples; ++i) {
                    int32_t s = accum[i];
                    if (s < -32768) {
                        s = -32768;
                    } else if (s > 32767) {
                        s = 32767;
                    }
                    kek_audio_write_i16_le_(out_bytes + (size_t)i * 2u, s);
                }
            } else {
                for (uint32_t i = 0u; i < total_samples; ++i) {
                    int32_t s = accum[i];
                    if (s < -32768) {
                        s = -32768;
                    } else if (s > 32767) {
                        s = 32767;
                    }
                    out_bytes[i] = (uint8_t)((s + 32768) >> 8);
                }
            }
        }

        out_bytes += (size_t)chunk * bytes_per_frame;
        remaining -= chunk;
    }
}
