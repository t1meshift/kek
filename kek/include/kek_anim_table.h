#ifndef KEK_ANIM_TABLE_H
#define KEK_ANIM_TABLE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Clips as kek_anim plays them, apart from whatever owns the frames. A model
   keeps its clips in these (KEK_model_clip and KEK_model_event are the same
   types by their model names), and anything else with numbered frames can
   keep its own and hand kek_anim a KEK_AnimTable over them: the playing, the
   events and KEK_AnimState are the same whoever holds the clips. */

/* A clip's or an event's name, with its NUL: what KMF stores. */
#define KEK_ANIM_NAME 16
#define KEK_ANIM_CLIP_LOOP 1u

/* A named run of frames. What follows a clip that does not loop — idle,
   walk — is the game's business: the clip only says it has finished. */
typedef struct KEK_AnimClip {
    char name[KEK_ANIM_NAME];          /* NUL-terminated */
    uint16_t first_frame;              /* into the owner's frames */
    uint16_t frames_count;             /* at least 1 */
    float fps;                         /* above 0 */
    uint8_t flags;                     /* KEK_ANIM_CLIP_* */
    uint16_t first_event;              /* into the table's events */
    uint16_t events_count;
} KEK_AnimClip;

/* A marked frame of a clip: a foot down, a blow landing, a shot. */
typedef struct KEK_AnimClipEvent {
    char name[KEK_ANIM_NAME];          /* NUL-terminated */
    uint16_t frame;                    /* within its clip, from 0 */
} KEK_AnimClipEvent;

/* A view of someone's clips, events and how many frames the clips number
   into: nothing is copied, and the arrays have to outlive the view's use.
   frames_count 0 means 1, as in a model built by hand. kek_anim_model_table
   (kek_anim.h) makes one of a model's. */
typedef struct KEK_AnimTable {
    const KEK_AnimClip* clips;
    uint16_t clips_count;
    const KEK_AnimClipEvent* events;
    uint16_t events_count;
    uint16_t frames_count;
} KEK_AnimTable;

#ifdef __cplusplus
}
#endif

#endif // KEK_ANIM_TABLE_H
