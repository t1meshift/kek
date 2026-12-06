#ifndef PLATFORM_DOS_SB_RING_H
#define PLATFORM_DOS_SB_RING_H

#include <stdint.h>

/* Pure-C99 DMA ring accounting for platform_dos_sb.c: tracks the mixer write
   cursor against the 8237 play position, detects single- and multi-lap
   underruns, computes how many output frames were genuinely skipped without
   mixing, and splits the subsequent fill across ring wrap. Kept free of DOS
   headers so unit tests can exercise it directly on any host. */

/* Maximum backward DMA counter readback jitter treated as wobble rather than
   nearly a full ring advance, in output frames (converted to bytes and capped
   at an eighth of the ring before comparing). */
#define DOS_SB_RING_WOBBLE_FRAMES 64u

/* Upper bound on elapsed-time lap disambiguation (seconds) so a corrupt or
   wrapped timer cannot force an unbounded skip loop on a 486. */
#define DOS_SB_RING_MAX_ELAPSED_SEC 10u

typedef struct DosSbRing {
    uint32_t ring_size;   /* bytes, power of two, multiple of frame_bytes */
    uint32_t frame_bytes; /* 1 (8-bit mono) or 4 (16-bit stereo) */
    uint32_t guard;       /* bytes kept ahead of play on prime/resync */
    uint32_t rate;        /* sample rate in Hz (11025 or 22050) */
    uint32_t write_pos;   /* next byte in the ring to mix into */
    uint32_t last_play;   /* frame-aligned play byte offset at the last pump */
    uint32_t peak_ms;     /* decaying peak frame interval in ms */
    uint8_t primed;       /* 0 until the first audio fill has been mixed */
} DosSbRing;

typedef struct DosSbRingPlan {
    uint32_t skip_frames;  /* frames to advance via kek_audio_skip() before mixing */
    uint32_t write_offset; /* starting ring byte offset for mixing */
    uint32_t first_frames; /* frames to mix at write_offset (up to ring end) */
    uint32_t wrap_frames;  /* frames to mix at ring offset 0 after wrap */
    uint8_t underrun;      /* 1 if the play cursor overtook write_pos */
} DosSbRingPlan;

static inline void dos_sb_ring_init(DosSbRing* r, uint32_t ring_size, uint32_t frame_bytes,
                                    uint32_t guard, uint32_t rate) {
    if (!r) {
        return;
    }
    r->ring_size = ring_size;
    r->frame_bytes = frame_bytes;
    r->guard = (frame_bytes > 0u && (frame_bytes & (frame_bytes - 1u)) == 0u)
                   ? (guard & ~(frame_bytes - 1u))
                   : 0u;
    if (ring_size >= 2u && frame_bytes > 0u && r->guard >= ring_size / 2u) {
        r->guard = (ring_size / 2u) - frame_bytes;
    }
    r->rate = rate;
    r->write_pos = (ring_size > 0u && (ring_size & (ring_size - 1u)) == 0u)
                       ? (r->guard & (ring_size - 1u))
                       : 0u;
    r->last_play = 0u;
    r->peak_ms = 0u;
    r->primed = 0u;
}

/* Computes one pump step given the current DMA play byte offset play_raw and
   the elapsed time since the previous pump (has_elapsed == 0 on the first pump
   or if the platform timer went backwards). Updates *r in place and fills *out
   with the frames to skip (never writing audio) and the one or two spans to
   mix into the ring. */
static inline void dos_sb_ring_plan(DosSbRing* r, uint32_t play_raw, uint32_t elapsed_ms,
                                    uint8_t has_elapsed, uint32_t target_fps, DosSbRingPlan* out) {
    uint32_t mask, half, play, ahead, lead_ms, lead_frames, lead, need, first;
    uint64_t lead_bytes;

    if (!out) {
        return;
    }
    out->skip_frames = 0u;
    out->write_offset = 0u;
    out->first_frames = 0u;
    out->wrap_frames = 0u;
    out->underrun = 0u;

    if (!r || r->ring_size < 2u || (r->ring_size & (r->ring_size - 1u)) != 0u
        || r->frame_bytes == 0u || (r->frame_bytes & (r->frame_bytes - 1u)) != 0u
        || r->frame_bytes >= r->ring_size / 2u || r->rate == 0u) {
        return;
    }

    mask = r->ring_size - 1u;
    half = r->ring_size / 2u;
    play = (play_raw & mask) & ~(r->frame_bytes - 1u);

    if (has_elapsed) {
        uint32_t interval_ms = elapsed_ms > 1000u ? 1000u : elapsed_ms;
        r->peak_ms = interval_ms >= r->peak_ms ? interval_ms : (r->peak_ms * 7u + interval_ms) / 8u;
    }

    if (!r->primed) {
        /* Nothing has been mixed into this ring yet: anchor write_pos ahead
           of the current play cursor without skipping any audio frames. */
        r->write_pos = (play + r->guard) & mask;
        r->last_play = play;
        ahead = r->guard;
    } else if (has_elapsed) {
        uint32_t ahead_prev = (r->write_pos - r->last_play) & mask;
        uint32_t delta = (play - r->last_play) & mask;
        uint32_t clamped_ms = elapsed_ms > DOS_SB_RING_MAX_ELAPSED_SEC * 1000u
                                  ? DOS_SB_RING_MAX_ELAPSED_SEC * 1000u
                                  : elapsed_ms;
        uint64_t elapsed_bytes = ((uint64_t)clamped_ms * (uint64_t)r->rate * (uint64_t)r->frame_bytes) / 1000u;
        uint32_t wobble_bytes = DOS_SB_RING_WOBBLE_FRAMES * r->frame_bytes;

        if (wobble_bytes > r->ring_size / 8u) {
            wobble_bytes = r->ring_size / 8u;
        }
        if (delta != 0u && (r->ring_size - delta) <= wobble_bytes && elapsed_bytes < (uint64_t)half) {
            /* Tiny backward DMA readback jitter: keep the prior cursor so
               ahead_prev stays in [0, half] and no false underrun fires. */
            ahead = ahead_prev;
        } else {
            uint64_t advanced = (uint64_t)delta;
            /* Disambiguate complete ring wraps: elapsed_bytes only selects
               the integer lap count, while delta supplies the exact DMA byte
               residue so small timer-vs-crystal drift never fabricates frames. */
            if (elapsed_bytes > advanced + (uint64_t)half) {
                uint64_t laps = (elapsed_bytes - advanced + (uint64_t)half) / (uint64_t)r->ring_size;
                advanced += laps * (uint64_t)r->ring_size;
            }
            if (advanced > (uint64_t)ahead_prev) {
                /* DMA passed write_pos: skip only the unmixed gap from old
                   write_pos to new write_pos = (play + guard) & mask, never
                   re-advancing the ahead_prev bytes that were already mixed. */
                uint64_t missed_bytes = advanced - (uint64_t)ahead_prev;
                uint64_t skip_bytes = missed_bytes + (uint64_t)r->guard;
                uint64_t skip_frames = skip_bytes / (uint64_t)r->frame_bytes;
                out->skip_frames = skip_frames > UINT32_MAX ? UINT32_MAX : (uint32_t)skip_frames;
                out->underrun = 1u;
                r->write_pos = (play + r->guard) & mask;
                ahead = r->guard;
            } else {
                ahead = ahead_prev - (uint32_t)advanced;
            }
            r->last_play = play;
        }
    } else {
        /* Fallback when elapsed time is unavailable (e.g. backward timer jump):
           use ring modulo alone. Detects underruns up to ring_size / 2 past
           write_pos; longer stalls alias modulo ring_size. */
        ahead = (r->write_pos - play) & mask;
        if (ahead > half) {
            uint32_t missed_bytes = r->ring_size - ahead;
            uint32_t skip_bytes = missed_bytes + r->guard;
            out->skip_frames = skip_bytes / r->frame_bytes;
            out->underrun = 1u;
            r->write_pos = (play + r->guard) & mask;
            ahead = r->guard;
        }
        r->last_play = play;
    }

    lead_ms = target_fps ? 2000u / target_fps : 66u;
    if (r->peak_ms * 3u / 2u > lead_ms) {
        lead_ms = r->peak_ms * 3u / 2u;
    }
    lead_frames = (uint32_t)(((uint64_t)r->rate * (uint64_t)lead_ms) / 1000u);
    lead_bytes = (uint64_t)lead_frames * (uint64_t)r->frame_bytes + (uint64_t)r->guard;
    lead = lead_bytes > (uint64_t)half ? half : (uint32_t)lead_bytes;
    if (lead <= ahead) {
        return;
    }
    need = (lead - ahead) & ~(r->frame_bytes - 1u);
    if (need == 0u) {
        return;
    }
    out->write_offset = r->write_pos;
    first = r->ring_size - r->write_pos;
    if (first > need) {
        first = need;
    }
    out->first_frames = first / r->frame_bytes;
    out->wrap_frames = (need - first) / r->frame_bytes;
    r->write_pos = (r->write_pos + need) & mask;
    r->primed = 1u;
}

#endif // PLATFORM_DOS_SB_RING_H
