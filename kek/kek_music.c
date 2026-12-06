/* The tracker player of kek_music.h: a ProTracker replayer that runs inside
   kek_audio_mix. Ticks are counted in output frames, so what it plays does
   not depend on how the platform splits its buffers. */

#include <string.h>
#include "kek_audio.h"
#include "kek_music.h"
#include "kek_internal.h"

/* Paula's PAL clock over the period: the rate a sample plays at, in Hz. */
#define KEK_MUSIC_CLOCK 3546895u
/* Slides stop at ProTracker's range. */
#define KEK_MUSIC_PERIOD_MIN 113
#define KEK_MUSIC_PERIOD_MAX 856
/* What is played, as against slid to: the table's lowest period (B-3 at
   finetune +7), so its top notes keep their pitch. */
#define KEK_MUSIC_PLAY_PERIOD_MIN 108
/* A MOD's LRRL on stereo output: the far side at a quarter, as the voices'
   pan does, 192/256 of the way across. Full separation is fatiguing on
   headphones and ProTracker's own mixers offer less. */
#define KEK_MUSIC_SEPARATION 192
/* One channel's share of a mono output, 160/256: four loud channels sum to
   about what one loud side of the stereo mix does. */
#define KEK_MUSIC_MONO_SIDE 160
/* A chunk is what the mix buffers on the stack; the sample loops'
   frames * step stays far inside 32 bits at this size. */
#define KEK_MUSIC_CHUNK 256u

/* Period by finetune (low nibble of the two's complement, 0..7 then -8..-1)
   and note: ProTracker 2's own tables, as pt2-clone has them. They are not
   a formula: computing them from the finetune-0 row is off by a unit in
   places, and a long sample at a period one unit off drifts audibly against
   a reference player within a second or two (measured against libopenmpt).
   The top notes of positive finetunes go below 113, which slides then
   cannot reach; ProTracker plays them all the same. */
static const uint16_t KEK_MUSIC_PERIODS_[16][KEK_SONG_NOTES] = {
    {856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113},
    {850, 802, 757, 715, 674, 637, 601, 567, 535, 505, 477, 450, 425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 239, 225, 213, 201, 189, 179, 169, 159, 150, 142, 134, 126, 119, 113},
    {844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474, 447, 422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237, 224, 211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118, 112},
    {838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470, 444, 419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235, 222, 209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118, 111},
    {832, 785, 741, 699, 660, 623, 588, 555, 524, 495, 467, 441, 416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233, 220, 208, 196, 185, 175, 165, 156, 147, 139, 131, 124, 117, 110},
    {826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463, 437, 413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232, 219, 206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116, 109},
    {820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460, 434, 410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230, 217, 205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115, 109},
    {814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457, 431, 407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228, 216, 204, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114, 108},
    {907, 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120},
    {900, 850, 802, 757, 715, 675, 636, 601, 567, 535, 505, 477, 450, 425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 238, 225, 212, 200, 189, 179, 169, 159, 150, 142, 134, 126, 119},
    {894, 844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474, 447, 422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237, 223, 211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118},
    {887, 838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470, 444, 419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235, 222, 209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118},
    {881, 832, 785, 741, 699, 660, 623, 588, 555, 524, 494, 467, 441, 416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233, 220, 208, 196, 185, 175, 165, 156, 147, 139, 131, 123, 117},
    {875, 826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463, 437, 413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232, 219, 206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116},
    {868, 820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460, 434, 410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230, 217, 205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115},
    {862, 814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457, 431, 407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228, 216, 203, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114}
};

/* ProTracker's quarter sine, one half period in 32 steps. */
static const uint8_t KEK_MUSIC_SINE_[32] = {
    0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
    255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24
};

static uint16_t kek_music_period_(int8_t finetune, uint8_t note) {
    return KEK_MUSIC_PERIODS_[(uint8_t)finetune & 15u][(uint32_t)note - 1u];
}

/* The waveform's value at pos 0..63, 0..255; the caller subtracts it on the
   second half. Waveform 0 sine, 1 ramp down, 2 and 3 square (ProTracker's 3
   is random; a player that must repeat exactly cannot be). */
static uint32_t kek_music_wave_(uint8_t wave, uint8_t pos) {
    switch (wave & 3u) {
        case 0u:
            return KEK_MUSIC_SINE_[pos & 31u];
        case 1u: {
            uint32_t v = (uint32_t)(pos & 31u) * 8u;
            return (pos & 32u) ? 255u - v : v;
        }
        default:
            return 255u;
    }
}

static void kek_music_set_step_(const KEK_MusicPlayer* p, KEK_MusicChannel* c) {
    uint32_t period = c->out_period;
    if (period < (uint32_t)KEK_MUSIC_PLAY_PERIOD_MIN) {
        period = (uint32_t)KEK_MUSIC_PLAY_PERIOD_MIN;
    }
    c->step_fp = p->step_num / period;
    if (c->step_fp == 0u) {
        c->step_fp = 1u;
    }
}

static uint32_t kek_music_tick_len_(uint32_t rate, uint32_t bpm) {
    /* rate * 2.5 / bpm frames, in 16.16: exact for 125 BPM at 22050 Hz. */
    return (uint32_t)(((uint64_t)rate * 5u * 32768u) / bpm);
}

void kek_music_retune_(KEK_Audio* a) {
    KEK_MusicPlayer* p = &a->music;
    uint32_t rate = a->settings.sample_rate;

    p->step_num = (uint32_t)(((uint64_t)KEK_MUSIC_CLOCK << 16) / rate);
    p->tick_len = (int32_t)kek_music_tick_len_(rate, p->bpm ? p->bpm : 125u);
    for (uint32_t i = 0u; i < KEK_SONG_CHANNELS_MAX; ++i) {
        if (p->ch[i].out_period != 0u) {
            kek_music_set_step_(p, &p->ch[i]);
        }
    }
}

static void kek_music_silence_(KEK_MusicPlayer* p) {
    p->playing = 0u;
    p->paused = 0u;
    p->queued_valid = 0u;
    memset(p->ch, 0, sizeof(p->ch));
}

/* Starts the channel's sample. With reset_period the note's own period is
   taken (a new note), without it the current one stays (a retrigger). */
static void kek_music_trigger_(KEK_MusicPlayer* p, KEK_MusicChannel* c, uint32_t offset, int reset_period) {
    const KEK_SongSample* s;

    c->active = 0u;
    if (c->sample == 0u || c->sample > p->song.samples_count || c->note == 0u) {
        return;
    }
    s = &p->song.samples[c->sample - 1u];
    if (reset_period) {
        c->period = kek_music_period_(c->finetune, c->note);
        /* Vibrato and tremolo restart with a note unless their waveform has
           bit 2 set (E4 and E7 with 4..7). */
        if (!(c->vib_wave & 4u)) {
            c->vib_pos = 0u;
        }
        if (!(c->trem_wave & 4u)) {
            c->trem_pos = 0u;
        }
    }
    c->out_period = c->period;
    kek_music_set_step_(p, c);
    if (!s->data || s->length == 0u || offset >= s->length) {
        return;
    }
    c->data = s->data;
    c->length = s->length;
    c->loop_start = s->loop_start;
    c->loop_end = s->loop_length ? s->loop_start + s->loop_length : 0u;
    c->pos_int = offset;
    c->pos_frac = 0u;
    c->active = 1u;
}

static uint8_t kek_music_clamp_vol_(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 64 ? 64 : v));
}

static void kek_music_vol_slide_(KEK_MusicChannel* c) {
    int up = c->param >> 4;
    int down = c->param & 15;
    c->volume = kek_music_clamp_vol_((int)c->volume + (up ? up : -down));
}

static void kek_music_tone_porta_(KEK_MusicChannel* c) {
    int period = c->period;
    int target = c->target_period;
    int speed = c->porta_speed;

    if (target == 0 || period == target) {
        return;
    }
    if (period > target) {
        period -= speed;
        if (period < target) {
            period = target;
        }
    } else {
        period += speed;
        if (period > target) {
            period = target;
        }
    }
    c->period = (uint16_t)period;
}

static void kek_music_vibrato_(KEK_MusicChannel* c) {
    int delta = (int)((kek_music_wave_(c->vib_wave, c->vib_pos) * c->vib_depth) >> 7);
    int period = (int)c->period + ((c->vib_pos & 32u) ? -delta : delta);

    c->out_period = (uint16_t)(period < KEK_MUSIC_PLAY_PERIOD_MIN ? KEK_MUSIC_PLAY_PERIOD_MIN : period);
    c->vib_pos = (uint8_t)((c->vib_pos + c->vib_speed) & 63u);
}

static void kek_music_tremolo_(KEK_MusicChannel* c) {
    int delta = (int)((kek_music_wave_(c->trem_wave, c->trem_pos) * c->trem_depth) >> 6);

    c->out_volume = kek_music_clamp_vol_((int)c->volume + ((c->trem_pos & 32u) ? -delta : delta));
    c->trem_pos = (uint8_t)((c->trem_pos + c->trem_speed) & 63u);
}

static void kek_music_arpeggio_(const KEK_MusicChannel* c, uint8_t tick, uint16_t* out) {
    const uint16_t* row = KEK_MUSIC_PERIODS_[(uint8_t)c->finetune & 15u];
    uint32_t semis = (tick % 3u == 0u) ? 0u : (tick % 3u == 1u ? (uint32_t)(c->param >> 4) : (uint32_t)(c->param & 15u));
    uint32_t i = 0u;

    /* The note nearest what the slides have left it at, from above. */
    while (i + 1u < KEK_SONG_NOTES && row[i] > c->period) {
        ++i;
    }
    /* Past B-3 ProTracker reads beyond its table and players differ; libopenmpt
       wraps round to C-1, three octaves down, which is what is matched here
       (measured on a module with 0CC arpeggios on C-3). Holding B-3 instead
       sounded two octaves above the reference. */
    *out = row[(i + semis) % KEK_SONG_NOTES];
}

/* What changes on the first tick of a row, for one channel. */
static void kek_music_row_channel_(KEK_Audio* a, KEK_MusicChannel* c, const KEK_SongCell* cell) {
    KEK_MusicPlayer* p = &a->music;
    uint8_t fx = cell->effect;
    uint8_t prm = cell->param;
    uint8_t hi = (uint8_t)(prm >> 4);
    uint8_t lo = (uint8_t)(prm & 15u);
    int tone = (fx == 3u || fx == 5u);
    int delayed = (fx == 14u && hi == 13u && lo != 0u);

    c->effect = fx;
    c->param = prm;
    c->delay_note = 0u;
    if (cell->sample != 0u && cell->sample <= p->song.samples_count) {
        const KEK_SongSample* s = &p->song.samples[cell->sample - 1u];
        c->sample = cell->sample;
        c->volume = s->volume;
        c->finetune = s->finetune;
    }
    if (fx == 9u && prm != 0u) {
        c->sample_offset = prm;
    }
    if (cell->note != 0u) {
        c->note = cell->note;
        if (tone) {
            c->target_period = kek_music_period_(c->finetune, c->note);
        } else if (delayed) {
            c->delay_note = c->note;
        } else {
            kek_music_trigger_(p, c, fx == 9u ? (uint32_t)c->sample_offset << 8 : 0u, 1);
        }
    }

    switch (fx) {
        case 3u:
            if (prm != 0u) {
                c->porta_speed = prm;
            }
            break;
        case 4u:
            if (hi != 0u) {
                c->vib_speed = hi;
            }
            if (lo != 0u) {
                c->vib_depth = lo;
            }
            break;
        case 7u:
            if (hi != 0u) {
                c->trem_speed = hi;
            }
            if (lo != 0u) {
                c->trem_depth = lo;
            }
            break;
        case 8u:
            c->pan = (int16_t)(((int)prm - 128) * 2);
            break;
        case 11u:
            p->jump_flag = 1u;
            p->jump_order = prm;
            break;
        case 12u:
            c->volume = kek_music_clamp_vol_((int)prm);
            break;
        case 13u:
            p->break_flag = 1u;
            p->break_row = (uint8_t)(hi * 10u + lo);
            if (p->break_row >= KEK_SONG_ROWS) {
                p->break_row = 0u;
            }
            break;
        case 14u:
            switch (hi) {
                case 1u:
                    c->period = (uint16_t)((int)c->period - lo < KEK_MUSIC_PERIOD_MIN ? KEK_MUSIC_PERIOD_MIN : (int)c->period - lo);
                    break;
                case 2u:
                    c->period = (uint16_t)((int)c->period + lo > KEK_MUSIC_PERIOD_MAX ? KEK_MUSIC_PERIOD_MAX : (int)c->period + lo);
                    break;
                case 4u:
                    c->vib_wave = lo;
                    break;
                case 5u:
                    c->finetune = (int8_t)(lo < 8u ? (int)lo : (int)lo - 16);
                    break;
                case 6u:
                    if (lo == 0u) {
                        c->loop_row = p->row;
                    } else {
                        if (c->loop_count == 0u) {
                            c->loop_count = lo;
                        } else {
                            --c->loop_count;
                        }
                        if (c->loop_count != 0u) {
                            p->loop_flag = 1u;
                            p->loop_row = c->loop_row;
                        }
                    }
                    break;
                case 7u:
                    c->trem_wave = lo;
                    break;
                case 10u:
                    c->volume = kek_music_clamp_vol_((int)c->volume + lo);
                    break;
                case 11u:
                    c->volume = kek_music_clamp_vol_((int)c->volume - lo);
                    break;
                case 12u:
                    if (lo == 0u) {
                        c->volume = 0u;
                    }
                    break;
                case 14u:
                    if (p->delay == 0u) {
                        p->delay = lo;
                    }
                    break;
                default:
                    /* E0 (filter), E3 (glissando), E8, EF (invert loop): not played. */
                    break;
            }
            break;
        case 15u:
            if (prm == 0u) {
                p->playing = 0u;
            } else if (prm < 32u) {
                p->speed = prm;
            } else {
                p->bpm = prm;
                p->tick_len = (int32_t)kek_music_tick_len_(a->settings.sample_rate, prm);
            }
            break;
        default:
            break;
    }

    c->out_period = c->period;
    c->out_volume = c->volume;
    kek_music_set_step_(p, c);
}

/* What changes on every tick after a row's first (and on the first tick of
   an EE repeat of the row), for one channel. */
static void kek_music_tick_channel_(KEK_MusicPlayer* p, KEK_MusicChannel* c, uint8_t tick) {
    uint8_t hi = (uint8_t)(c->param >> 4);
    uint8_t lo = (uint8_t)(c->param & 15u);

    switch (c->effect) {
        case 0u:
            if (c->param != 0u) {
                kek_music_arpeggio_(c, tick, &c->out_period);
            }
            break;
        case 1u:
            c->period = (uint16_t)((int)c->period - c->param < KEK_MUSIC_PERIOD_MIN
                                       ? KEK_MUSIC_PERIOD_MIN
                                       : (int)c->period - c->param);
            c->out_period = c->period;
            break;
        case 2u:
            c->period = (uint16_t)((int)c->period + c->param > KEK_MUSIC_PERIOD_MAX
                                       ? KEK_MUSIC_PERIOD_MAX
                                       : (int)c->period + c->param);
            c->out_period = c->period;
            break;
        case 3u:
            kek_music_tone_porta_(c);
            c->out_period = c->period;
            break;
        case 4u:
            kek_music_vibrato_(c);
            break;
        case 5u:
            kek_music_tone_porta_(c);
            c->out_period = c->period;
            kek_music_vol_slide_(c);
            break;
        case 6u:
            kek_music_vibrato_(c);
            kek_music_vol_slide_(c);
            break;
        case 7u:
            kek_music_tremolo_(c);
            break;
        case 10u:
            kek_music_vol_slide_(c);
            break;
        case 14u:
            if (hi == 9u && lo != 0u && tick != 0u && tick % lo == 0u) {
                kek_music_trigger_(p, c, 0u, 0);
            } else if (hi == 12u && tick == lo) {
                c->volume = 0u;
            } else if (hi == 13u && tick == lo && c->delay_note != 0u) {
                c->note = c->delay_note;
                c->delay_note = 0u;
                kek_music_trigger_(p, c, 0u, 1);
            }
            break;
        default:
            break;
    }
    if (c->effect != 7u) {
        c->out_volume = c->volume;
    }
    kek_music_set_step_(p, c);
}

/* Moves to the next row, or the next order position, after the row's last
   tick; the song ends, loops or takes a queued transition here. */
static void kek_music_advance_row_(KEK_MusicPlayer* p) {
    uint32_t order = p->order;
    uint32_t row = p->row;
    int boundary = 0;

    if (p->delay > 0u) {
        --p->delay;
        p->repeat_row = 1u;
        return;
    }
    p->repeat_row = 0u;
    if (p->loop_flag) {
        row = p->loop_row;
    } else if (p->jump_flag || p->break_flag) {
        boundary = 1;
        order = p->jump_flag ? (uint32_t)p->jump_order : order + 1u;
        row = p->break_flag ? (uint32_t)p->break_row : 0u;
    } else {
        ++row;
        if (row >= KEK_SONG_ROWS) {
            boundary = 1;
            row = 0u;
            ++order;
        }
    }
    p->loop_flag = 0u;
    p->jump_flag = 0u;
    p->break_flag = 0u;
    if (boundary && p->queued_valid) {
        order = p->queued_order;
        row = 0u;
        p->queued_valid = 0u;
    }
    if (order >= p->song.orders_count) {
        if (!p->loop) {
            kek_music_silence_(p);
            return;
        }
        order = p->song.restart_order;
    }
    p->order = (uint8_t)order;
    p->row = (uint8_t)row;
}

static void kek_music_tick_(KEK_Audio* a) {
    KEK_MusicPlayer* p = &a->music;

    if (p->tick >= p->speed) {
        kek_music_advance_row_(p);
        if (!p->playing) {
            return;
        }
        p->tick = 0u;
    }
    if (p->tick == 0u && !p->repeat_row) {
        const KEK_SongCell* cells = p->song.cells
            + ((size_t)p->song.orders[p->order] * KEK_SONG_ROWS + p->row) * p->song.channels;
        for (uint32_t i = 0u; i < p->song.channels; ++i) {
            kek_music_row_channel_(a, &p->ch[i], &cells[i]);
        }
    } else {
        for (uint32_t i = 0u; i < p->song.channels; ++i) {
            kek_music_tick_channel_(p, &p->ch[i], p->tick);
        }
    }
    ++p->tick;
    if (!p->playing) {
        /* F00 */
        kek_music_silence_(p);
    }
}

/* Per-channel gains from volume, pan, music_volume and the fade. Left and
   right keep the voices' convention: the near side full, the far side
   attenuated, so a centred channel is not quieter than a panned one. Of
   the product, vol 64 * master 100 * fade 256 * side 256 divided by 1024 is
   at most 409600, and the sum of samples times gains is divided by 4096
   afterwards: a full channel is 127 * 409600 / 4096, about 12700. */
static void kek_music_gains_(KEK_Audio* a) {
    KEK_MusicPlayer* p = &a->music;
    int32_t master = a->settings.music_volume;
    int32_t fade = (int32_t)((uint32_t)p->fade_cur >> 8);
    int stereo = a->settings.channels != 1u;

    for (uint32_t i = 0u; i < p->song.channels; ++i) {
        KEK_MusicChannel* c = &p->ch[i];
        int32_t g = (int32_t)c->out_volume * master * fade;
        int32_t side_l;
        int32_t side_r;

        if (stereo) {
            side_l = c->pan <= 0 ? 256 : 256 - c->pan;
            side_r = c->pan >= 0 ? 256 : 256 + c->pan;
        } else {
            side_l = KEK_MUSIC_MONO_SIDE;
            side_r = KEK_MUSIC_MONO_SIDE;
        }
        c->gain_l = (g * side_l) / 1024;
        c->gain_r = (g * side_r) / 1024;
    }
}

/* Adds frames of one channel's sample into out (frames * channels values, as
   an int32 sum scaled by the gains). The span that cannot reach the end of
   the sample runs without the end test. */
static void kek_music_mix_channel_(KEK_MusicChannel* c, int32_t* out, uint32_t frames, int stereo) {
    const int8_t* data = c->data;
    uint32_t pos = c->pos_int;
    uint32_t frac = c->pos_frac;
    const uint32_t step = c->step_fp;
    const uint32_t end = c->loop_end ? c->loop_end : c->length;
    const int32_t gl = c->gain_l;
    const int32_t gr = c->gain_r;

    if (pos + ((frac + frames * step) >> 16) < end) {
        if (stereo) {
            for (uint32_t i = 0u; i < frames; ++i) {
                int32_t s = (int32_t)data[pos];
                out[0] += s * gl;
                out[1] += s * gr;
                out += 2;
                frac += step;
                pos += frac >> 16;
                frac &= 0xFFFFu;
            }
        } else {
            for (uint32_t i = 0u; i < frames; ++i) {
                out[i] += (int32_t)data[pos] * gl;
                frac += step;
                pos += frac >> 16;
                frac &= 0xFFFFu;
            }
        }
    } else {
        for (uint32_t i = 0u; i < frames; ++i) {
            int32_t s;

            if (pos >= end) {
                if (!c->loop_end) {
                    c->active = 0u;
                    return;
                }
                pos = c->loop_start + (pos - c->loop_start) % (end - c->loop_start);
            }
            s = (int32_t)data[pos];
            if (stereo) {
                out[0] += s * gl;
                out[1] += s * gr;
                out += 2;
            } else {
                out[i] += s * gl;
            }
            frac += step;
            pos += frac >> 16;
            frac &= 0xFFFFu;
        }
        if (pos >= end) {
            if (!c->loop_end) {
                c->active = 0u;
                return;
            }
            pos = c->loop_start + (pos - c->loop_start) % (end - c->loop_start);
        }
    }
    c->pos_int = pos;
    c->pos_frac = frac;
}

/* The same movement without the sound, for a channel at gain 0 or a muted mixer. */
static void kek_music_advance_channel_(KEK_MusicChannel* c, uint32_t frames) {
    uint32_t total = c->pos_frac + frames * c->step_fp;
    uint32_t pos = c->pos_int + (total >> 16);
    const uint32_t end = c->loop_end ? c->loop_end : c->length;

    if (pos >= end) {
        if (!c->loop_end) {
            c->active = 0u;
            return;
        }
        pos = c->loop_start + (pos - c->loop_start) % (end - c->loop_start);
    }
    c->pos_int = pos;
    c->pos_frac = total & 0xFFFFu;
}

static void kek_music_fade_advance_(KEK_MusicPlayer* p, uint32_t n) {
    uint32_t m = n < p->fade_frames ? n : p->fade_frames;

    if (m == 0u) {
        return;
    }
    p->fade_cur += p->fade_step * (int32_t)m;
    p->fade_frames -= m;
    if (p->fade_frames == 0u) {
        p->fade_cur = p->fade_target;
        if (p->fade_stop && p->fade_target == 0) {
            kek_music_silence_(p);
        }
    }
}

/* Runs frames (at most one chunk) of the sequencer: ticks at their frames,
   the channels in between. mus NULL is a muted mixer, which only advances. */
static void kek_music_run_(KEK_Audio* a, int32_t* mus, uint32_t frames, uint32_t out_ch) {
    KEK_MusicPlayer* p = &a->music;
    uint32_t done = 0u;
    int stereo = out_ch == 2u;

    while (done < frames && p->playing) {
        uint32_t n;

        if (p->tick_rem <= 0) {
            kek_music_tick_(a);
            p->tick_rem += p->tick_len;
            if (!p->playing) {
                break;
            }
        }
        n = (uint32_t)((p->tick_rem + 65535) >> 16);
        if (n > frames - done) {
            n = frames - done;
        }
        if (mus) {
            kek_music_gains_(a);
        }
        for (uint32_t i = 0u; i < p->song.channels; ++i) {
            KEK_MusicChannel* c = &p->ch[i];
            if (!c->active) {
                continue;
            }
            if (mus && (c->gain_l != 0 || c->gain_r != 0)) {
                kek_music_mix_channel_(c, mus + (size_t)done * out_ch, n, stereo);
            } else {
                kek_music_advance_channel_(c, n);
            }
        }
        p->tick_rem -= (int32_t)(n << 16);
        kek_music_fade_advance_(p, n);
        done += n;
    }
}

void kek_music_mix_(KEK_Audio* a, int32_t* accum, uint32_t frames, uint32_t out_ch) {
    int32_t mus[KEK_MUSIC_CHUNK * 2u];

    if (!a->music.playing || a->music.paused) {
        return;
    }
    while (frames > 0u) {
        uint32_t n = frames > KEK_MUSIC_CHUNK ? KEK_MUSIC_CHUNK : frames;
        uint32_t total = n * out_ch;

        memset(mus, 0, (size_t)total * sizeof(mus[0]));
        kek_music_run_(a, mus, n, out_ch);
        for (uint32_t i = 0u; i < total; ++i) {
            accum[i] += mus[i] / 4096;
        }
        accum += total;
        frames -= n;
    }
}

void kek_music_skip_(KEK_Audio* a, uint32_t frames) {
    if (!a->music.playing || a->music.paused) {
        return;
    }
    while (frames > 0u) {
        uint32_t n = frames > KEK_MUSIC_CHUNK ? KEK_MUSIC_CHUNK : frames;
        kek_music_run_(a, NULL, n, 1u);
        frames -= n;
    }
}

void kek_music_release_arena_(KEK_Audio* a, KEK_ArenaMark mark) {
    if (a->music.playing && a->music.song.arena_block != 0u
        && kek_arena_block_after(a->music.song.arena_block, mark)) {
        kek_music_silence_(&a->music);
    }
}

static int kek_music_song_valid_(const KEK_Song* s) {
    if (!s || !s->cells || s->channels < KEK_SONG_CHANNELS_MIN || s->channels > KEK_SONG_CHANNELS_MAX
        || s->samples_count == 0u || s->samples_count > KEK_SONG_SAMPLES_MAX
        || s->orders_count == 0u || s->orders_count > KEK_SONG_ORDERS_MAX
        || s->restart_order >= s->orders_count
        || s->patterns_count == 0u || s->patterns_count > KEK_SONG_PATTERNS_MAX) {
        return 0;
    }
    for (uint32_t i = 0u; i < s->orders_count; ++i) {
        if (s->orders[i] >= s->patterns_count) {
            return 0;
        }
    }
    return 1;
}

int kek_music_play(KEK_Audio* audio, const KEK_Song* song, uint32_t order, int loop) {
    KEK_MusicPlayer* p;

    if (!audio || !kek_music_song_valid_(song) || order >= song->orders_count) {
        return 0;
    }
    p = &audio->music;
    memset(p, 0, sizeof(*p));
    p->song = *song;
    p->loop = (uint8_t)(loop != 0);
    p->order = (uint8_t)order;
    p->speed = 6u;
    p->bpm = 125u;
    p->fade_cur = 65536;
    p->fade_target = 65536;
    for (uint32_t i = 0u; i < KEK_SONG_CHANNELS_MAX; ++i) {
        /* LRRL, repeated for 6 and 8 channels. */
        p->ch[i].pan = (int16_t)(((i & 3u) == 0u || (i & 3u) == 3u) ? -KEK_MUSIC_SEPARATION : KEK_MUSIC_SEPARATION);
    }
    p->playing = 1u;
    kek_music_retune_(audio);
    return 1;
}

void kek_music_stop(KEK_Audio* audio) {
    if (audio) {
        kek_music_silence_(&audio->music);
    }
}

void kek_music_pause(KEK_Audio* audio) {
    if (audio && audio->music.playing) {
        audio->music.paused = 1u;
    }
}

void kek_music_resume(KEK_Audio* audio) {
    if (audio) {
        audio->music.paused = 0u;
    }
}

int kek_music_is_playing(const KEK_Audio* audio) {
    return audio && audio->music.playing;
}

int kek_music_is_paused(const KEK_Audio* audio) {
    return audio && audio->music.playing && audio->music.paused;
}

int kek_music_order(const KEK_Audio* audio) {
    return (audio && audio->music.playing) ? (int)audio->music.order : -1;
}

int kek_music_row(const KEK_Audio* audio) {
    return (audio && audio->music.playing) ? (int)audio->music.row : -1;
}

void kek_music_set_loop(KEK_Audio* audio, int loop) {
    if (audio) {
        audio->music.loop = (uint8_t)(loop != 0);
    }
}

void kek_music_fade(KEK_Audio* audio, uint32_t percent, uint32_t ms, int stop_when_done) {
    KEK_MusicPlayer* p;
    uint64_t frames;
    int32_t target;

    if (!audio || !audio->music.playing) {
        return;
    }
    p = &audio->music;
    target = (int32_t)((percent > 100u ? 100u : percent) * 65536u / 100u);
    frames = (uint64_t)ms * audio->settings.sample_rate / 1000u;
    p->fade_stop = (uint8_t)(stop_when_done != 0);
    p->fade_target = target;
    if (frames == 0u) {
        p->fade_cur = target;
        p->fade_frames = 0u;
        if (p->fade_stop && target == 0) {
            kek_music_silence_(p);
        }
        return;
    }
    if (frames > 0x7FFFFFFFu) {
        frames = 0x7FFFFFFFu;
    }
    p->fade_frames = (uint32_t)frames;
    p->fade_step = (target - p->fade_cur) / (int32_t)frames;
}

int kek_music_queue(KEK_Audio* audio, uint32_t order) {
    if (!audio || !audio->music.playing || order >= audio->music.song.orders_count) {
        return 0;
    }
    audio->music.queued_valid = 1u;
    audio->music.queued_order = (uint8_t)order;
    return 1;
}

void kek_music_cancel_queue(KEK_Audio* audio) {
    if (audio) {
        audio->music.queued_valid = 0u;
    }
}

int kek_music_queued(const KEK_Audio* audio) {
    return (audio && audio->music.playing && audio->music.queued_valid) ? (int)audio->music.queued_order : -1;
}
