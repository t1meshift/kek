#ifndef KEK_ANIM_H
#define KEK_ANIM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_3d.h"
#include "kek_model.h"

/* Playing a model's clips. The model holds the clips and frames, shared by
   every instance; an instance holds a KEK_AnimState, so a hundred grunts of
   one model each walk at their own time. Playback is stepped: a clip shows
   its frames one after another at its rate, nothing in between
   (docs/animation.md).

       KEK_AnimState s;
       kek_anim_play(&s, (uint16_t)kek_anim_find_clip(m, "walk"));
       ...per update:
       n = kek_anim_step(m, &s, dt_seconds, events, 4);
       ...per render:
       kek_3d_draw_model_frame(e, m, kek_anim_frame(m, &s), transform); */

typedef struct KEK_AnimState {
    uint16_t clip;
    float time;         /* seconds since the clip started */
    int16_t shown;      /* the clip's frame last stepped onto; -1 before the first step */
    uint8_t finished;   /* a clip that does not loop has shown its last frame for its time */
} KEK_AnimState;

typedef struct KEK_AnimEvent {
    const char* name;   /* the model's event name; lives as long as the model */
    uint16_t clip;
    uint16_t frame;     /* within the clip */
} KEK_AnimEvent;

/* The clip's index, or -1 for none of that name or no model. */
int kek_anim_find_clip(const KEK_model* model, const char* name);

/* Starts a clip from its first frame. The first step reports the events on
   that frame. */
void kek_anim_play(KEK_AnimState* state, uint16_t clip);

/* Advances by dt seconds (negative and NaN count as 0). Writes the events of
   the frames stepped onto, in order, up to max_events, and returns how many
   it wrote. A clip that loops wraps; a step longer than the whole clip
   reports each event once. A clip that does not loop stops on its last
   frame and sets finished. A clip the model does not have does nothing. */
int kek_anim_step(const KEK_model* model, KEK_AnimState* state, float dt,
                  KEK_AnimEvent* events, int max_events);

/* The model frame to draw for the state: the clip's first frame plus where
   the playhead is. 0 for a clip the model does not have. */
uint16_t kek_anim_frame(const KEK_model* model, const KEK_AnimState* state);

/* The tag's index, or -1 for none of that name or no model. */
int kek_anim_find_tag(const KEK_model* model, const char* name);

/* Where to draw what hangs on a tag: the transform that puts a model built
   in the tag's space onto the tag of `model` on `frame`, with `model` drawn
   at `parent`. Returns 1 and writes out, or 0, writing nothing, for a model,
   tag or frame the model does not have.

       KEK_Transform3D club;
       if (kek_anim_tag(grunt, frame, "hand_r", grunt_transform, &club)) {
           kek_3d_draw_model(e, club_model, club);
       }

   out.scale is parent.scale: what hangs scales with what holds it. That is
   exact for a uniform scale; a parent scaled more along one axis than
   another moves the tag to the right place but turns what hangs on it as if
   the scale were uniform, since a KEK_Transform3D cannot hold a shear. */
int kek_anim_tag(const KEK_model* model, uint16_t frame, const char* name, KEK_Transform3D parent,
                 KEK_Transform3D* out);
/* The same by index, for a loop that looked the tag up once. */
int kek_anim_tag_at(const KEK_model* model, uint16_t frame, uint16_t tag, KEK_Transform3D parent,
                    KEK_Transform3D* out);

#ifdef __cplusplus
}
#endif

#endif // KEK_ANIM_H
