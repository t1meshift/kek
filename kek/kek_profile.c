#include <string.h>
#include "kek.h"
#include "kek_macro.h"
#include "kek_profile.h"

static const char* const KEK_PROFILE_STAGE_NAMES_[KEK_PROFILE_STAGES] = {
    "update", "render", "level walk", "level draw", "entities", "sky", "transform", "triangles", "raster", "spans", "hud",
    "present"
};

static const char* const KEK_PROFILE_LOOP_NAMES_[KEK_PROFILE_LOOPS] = {
    "flat", "flat shaded", "flat fog", "flat dissolve", "texels", "texels shaded", "texels clamped",
    "texels fog", "texels dissolve", "sampled", "pixel", "sky", "sky fog"
};

const char* kek_profile_stage_name(int stage) {
    return stage >= 0 && stage < KEK_PROFILE_STAGES ? KEK_PROFILE_STAGE_NAMES_[stage] : "?";
}

const char* kek_profile_loop_name(int loop) {
    return loop >= 0 && loop < KEK_PROFILE_LOOPS ? KEK_PROFILE_LOOP_NAMES_[loop] : "?";
}

void kek_profile_frame_add(KEK_ProfileFrame* sum, const KEK_ProfileFrame* frame) {
    /* The counters are nothing but uint32_t, so they add as an array. */
    uint32_t a[sizeof(KEK_ProfileCounters) / sizeof(uint32_t)], b[sizeof a / sizeof a[0]];
    size_t i;

    if (!sum || !frame) {
        return;
    }
    for (i = 0; i < KEK_PROFILE_STAGES; ++i) {
        sum->ms[i] += frame->ms[i];
    }
    sum->frame_ms += frame->frame_ms;
    memcpy(a, &sum->counters, sizeof a);
    memcpy(b, &frame->counters, sizeof b);
    for (i = 0; i < sizeof a / sizeof a[0]; ++i) {
        a[i] += b[i];
    }
    memcpy(&sum->counters, a, sizeof a);
}

#ifdef KEK_PROFILE

KEK_STATIC_ASSERT_DECL(kek_profile_counters_are_words,
                       sizeof(KEK_ProfileCounters) % sizeof(uint32_t) == 0);

int kek_profile_enabled(void) {
    return 1;
}

static uint32_t kek_profile_now_(KEK_engine* e) {
    ++e->profile.counters.clock_reads;
    return e->profile.clock(e->profile.clock_context);
}

void kek_profile_set_clock(KEK_engine* e, KEK_ProfileClock clock, void* context, float ticks_per_second) {
    int s;

    if (!e) {
        return;
    }
    if (!clock || !(ticks_per_second > 0.f)) {
        clock = 0;
    }
    e->profile.clock = clock;
    e->profile.clock_context = context;
    e->profile.ms_per_tick = clock ? 1000.f / ticks_per_second : 0.f;
    /* What was open was timed by the old clock, if any. */
    for (s = 0; s < KEK_PROFILE_STAGES; ++s) {
        e->profile.depth[s] = 0;
        e->profile.ticks[s] = 0;
    }
    e->profile.frame_open = 0;
}

void kek_profile_set_fine(KEK_engine* e, int on) {
    if (e) {
        e->profile.fine = (uint8_t)(on != 0);
    }
}

int kek_profile_fine(const KEK_engine* e) {
    return e ? e->profile.fine : 0;
}

void kek_profile_begin(KEK_engine* e, KEK_ProfileStage stage) {
    if (!e || !e->profile.clock || (unsigned)stage >= KEK_PROFILE_STAGES
        || ((stage == KEK_PROFILE_TRIANGLES || stage == KEK_PROFILE_RASTER || stage == KEK_PROFILE_SPANS)
            && !e->profile.fine)) {
        return;
    }
    if (e->profile.depth[stage]++ == 0) {
        e->profile.started[stage] = kek_profile_now_(e);
    }
}

void kek_profile_end(KEK_engine* e, KEK_ProfileStage stage) {
    if (!e || !e->profile.clock || (unsigned)stage >= KEK_PROFILE_STAGES || e->profile.depth[stage] == 0) {
        return;
    }
    if (--e->profile.depth[stage] == 0) {
        e->profile.ticks[stage] += kek_profile_now_(e) - e->profile.started[stage];
    }
}

void kek_profile_next_frame(KEK_engine* e) {
    KEK_Profile* p;
    uint32_t now = 0;
    int s;

    if (!e) {
        return;
    }
    p = &e->profile;
    if (p->clock) {
        now = kek_profile_now_(e);
    }
    for (s = 0; s < KEK_PROFILE_STAGES; ++s) {
        if (p->depth[s] > 0) {
            p->ticks[s] += now - p->started[s];
            p->started[s] = now;
        }
        p->last.ms[s] = (float)p->ticks[s] * p->ms_per_tick;
        p->ticks[s] = 0;
    }
    p->last.frame_ms = p->clock && p->frame_open ? (float)(now - p->frame_started) * p->ms_per_tick : 0.f;
    p->frame_started = now;
    p->frame_open = p->clock != 0;
    p->last.counters = p->counters;
    memset(&p->counters, 0, sizeof p->counters);
}

const KEK_ProfileFrame* kek_profile_frame(const KEK_engine* e) {
    static const KEK_ProfileFrame none;
    return e ? &e->profile.last : &none;
}

#else

int kek_profile_enabled(void) {
    return 0;
}

void kek_profile_set_clock(KEK_engine* e, KEK_ProfileClock clock, void* context, float ticks_per_second) {
    (void)e;
    (void)clock;
    (void)context;
    (void)ticks_per_second;
}

void kek_profile_set_fine(KEK_engine* e, int on) {
    (void)e;
    (void)on;
}

int kek_profile_fine(const KEK_engine* e) {
    (void)e;
    return 0;
}

void kek_profile_begin(KEK_engine* e, KEK_ProfileStage stage) {
    (void)e;
    (void)stage;
}

void kek_profile_end(KEK_engine* e, KEK_ProfileStage stage) {
    (void)e;
    (void)stage;
}

void kek_profile_next_frame(KEK_engine* e) {
    (void)e;
}

/* Read-only and all zeros: nothing two engines could step on. */
const KEK_ProfileFrame* kek_profile_frame(const KEK_engine* e) {
    static const KEK_ProfileFrame none;
    (void)e;
    return &none;
}

#endif
