#include "kek_anim.h"

#include <math.h>
#include <string.h>

int kek_anim_find_clip(const KEK_model* model, const char* name) {
    if (!model || !name || !model->clips) {
        return -1;
    }
    for (uint16_t i = 0; i < model->clips_count; ++i) {
        if (strncmp(model->clips[i].name, name, KEK_MODEL_CLIP_NAME) == 0) {
            return i;
        }
    }
    return -1;
}

void kek_anim_play(KEK_AnimState* state, uint16_t clip) {
    if (!state) {
        return;
    }
    state->clip = clip;
    state->time = 0.f;
    state->shown = -1;
    state->finished = 0;
}

static const KEK_model_clip* kek_anim_clip_(const KEK_model* model, const KEK_AnimState* state) {
    const KEK_model_clip* c;
    if (!model || !state || !model->clips || state->clip >= model->clips_count) {
        return 0;
    }
    c = &model->clips[state->clip];
    /* A clip a loader let through is well formed; one built by hand may not
       be, and must not index past anything. */
    if (c->frames_count == 0 || !(c->fps > 0.f && c->fps <= 1000.f)) {
        return 0;
    }
    return c;
}

/* The events on one frame of the clip, appended while there is room. */
static int kek_anim_report_(const KEK_model* model, const KEK_model_clip* c, uint16_t clip, uint16_t frame,
                            KEK_AnimEvent* events, int n, int max_events) {
    if (!model->events || !events) {
        return n;
    }
    for (uint16_t i = 0; i < c->events_count && n < max_events; ++i) {
        uint32_t at = (uint32_t)c->first_event + i;
        if (at >= model->events_count) {
            break;
        }
        if (model->events[at].frame == frame) {
            events[n].name = model->events[at].name;
            events[n].clip = clip;
            events[n].frame = frame;
            ++n;
        }
    }
    return n;
}

int kek_anim_step(const KEK_model* model, KEK_AnimState* state, float dt,
                  KEK_AnimEvent* events, int max_events) {
    const KEK_model_clip* c = kek_anim_clip_(model, state);
    int loop;
    long count, from, to;
    float t;
    int n = 0;

    if (!c) {
        return 0;
    }
    if (!(dt > 0.f)) {
        dt = 0.f;
    }
    loop = (c->flags & KEK_MODEL_CLIP_LOOP) != 0;
    count = c->frames_count;
    t = state->time + dt;

    /* Frames stepped onto: from the one after the last shown to the one the
       new time is on, counted without wrapping so a wrap is seen. */
    from = (long)state->shown + 1;
    to = (long)floorf(t * c->fps);
    if (!loop && to >= count - 1) {
        to = count - 1;
    }
    if (to - from + 1 >= count) {
        /* At least a whole clip passed: every frame once, in clip order. */
        for (long f = 0; f < count; ++f) {
            n = kek_anim_report_(model, c, state->clip, (uint16_t)f, events, n, max_events);
        }
    } else {
        for (long f = from; f <= to; ++f) {
            n = kek_anim_report_(model, c, state->clip, (uint16_t)(f % count), events, n, max_events);
        }
    }

    if (loop) {
        float length = (float)count / c->fps;
        if (t >= length) {
            t = fmodf(t, length);
        }
        state->shown = (int16_t)((long)floorf(t * c->fps) % count);
    } else {
        state->shown = (int16_t)(to < 0 ? 0 : to);
        if (t * c->fps >= (float)count) {
            state->finished = 1;
            t = (float)count / c->fps;   /* stop the clock: no drift while held */
        }
    }
    state->time = t;
    return n;
}

uint16_t kek_anim_frame(const KEK_model* model, const KEK_AnimState* state) {
    const KEK_model_clip* c = kek_anim_clip_(model, state);
    uint32_t frame;
    uint16_t frames = model && model->frames_count ? model->frames_count : 1u;

    if (!c) {
        return 0;
    }
    frame = (uint32_t)c->first_frame + (uint32_t)(state->shown < 0 ? 0 : state->shown);
    return (uint16_t)(frame < frames ? frame : frames - 1u);
}

int kek_anim_find_tag(const KEK_model* model, const char* name) {
    if (!model || !name || !model->tags || !model->tag_frames) {
        return -1;
    }
    for (uint16_t i = 0; i < model->tags_count && i < KEK_MODEL_TAGS_MAX; ++i) {
        if (strncmp(model->tags[i].name, name, KEK_MODEL_CLIP_NAME) == 0) {
            return i;
        }
    }
    return -1;
}

/* The tag's place in the model is position + R_tag p; the model is at
   parent.position + R_parent (parent.scale * q). So what hangs is at
   parent.position + R_parent (parent.scale * tag.position), turned by
   R_parent R_tag, and scaled by parent.scale — exact for a uniform scale. */
int kek_anim_tag_at(const KEK_model* model, uint16_t frame, uint16_t tag, KEK_Transform3D parent,
                    KEK_Transform3D* out) {
    const KEK_model_tag_frame* t;
    KEK_Mat3 parent_rot;
    KEK_FVec3 at;
    uint16_t frames;

    if (!model || !out || !model->tag_frames || tag >= model->tags_count || tag >= KEK_MODEL_TAGS_MAX) {
        return 0;
    }
    frames = model->frames_count ? model->frames_count : 1u;
    if (frame >= frames) {
        return 0;
    }
    t = &model->tag_frames[(size_t)frame * model->tags_count + tag];
    parent_rot = kek_mat3_from_euler(parent.rotation);
    at = kek_mat3_apply(parent_rot, (KEK_FVec3){t->position.x * parent.scale.x, t->position.y * parent.scale.y,
                                                t->position.z * parent.scale.z});
    out->position = (KEK_FVec3){parent.position.x + at.x, parent.position.y + at.y, parent.position.z + at.z};
    out->rotation = kek_mat3_to_euler(kek_mat3_mul(parent_rot, t->rotation));
    out->scale = parent.scale;
    return 1;
}

int kek_anim_tag(const KEK_model* model, uint16_t frame, const char* name, KEK_Transform3D parent,
                 KEK_Transform3D* out) {
    int tag = kek_anim_find_tag(model, name);
    return tag >= 0 && kek_anim_tag_at(model, frame, (uint16_t)tag, parent, out);
}
