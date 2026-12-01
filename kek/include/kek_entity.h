#ifndef KEK_ENTITY_H
#define KEK_ENTITY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_3d.h"
#include "kek_anim.h"
#include "kek_level.h"
#include "kek_model.h"

/* The entity pass: things in the world that are a model at a transform,
   playing a clip, with other models hanging on its tags — an enemy and the
   club in its hand. The array is the application's, a static or a member of
   its game state, as long as it likes: the engine keeps nothing, so two
   engines or two levels never share one by accident. What an entity means to
   the game — health, what it is doing, where it is going — lives in the
   game's own struct next to it, at the same index or holding it.

       static KEK_Entity enemies[8];
       kek_entity_init(&enemies[0], grunt, transform);
       kek_entity_attach(e, &enemies[0], "hand_r", club);
       kek_entity_play(e, &enemies[0], "walk");
       ...per update:
       n = kek_entity_step(e, enemies, 8, dt, events, 8);
       ...per render, after kek_3d_begin_view:
       kek_entity_draw(e, enemies, 8);

   In a level (kek_level.h) an entity carries the room it is in, and
   kek_entity_draw_seen leaves out those in rooms the camera cannot see.

   An entity whose model is KEK_MODEL_HANDLE_INVALID is an empty slot, and
   both passes skip it, so a fixed array can have holes. */

#define KEK_ENTITY_ATTACHMENTS 2

typedef struct KEK_EntityAttachment {
    KEK_ModelHandle model;   /* KEK_MODEL_HANDLE_INVALID: nothing hangs here */
    uint8_t tag;             /* index into the entity's model's tags */
} KEK_EntityAttachment;

/* Drawn by nobody: kept in the array, stepped, not drawn. */
#define KEK_ENTITY_HIDDEN 1u

/* In no room: drawn whatever the level saw. KEK_LEVEL_ROOM_NONE is the same
   value, so what kek_level_locate returns can go straight in. */
#define KEK_ENTITY_NO_ROOM 0xFFFFu

typedef struct KEK_Entity {
    KEK_ModelHandle model;
    KEK_Transform3D transform;
    KEK_AnimState anim;
    uint8_t flags;           /* KEK_ENTITY_* */
    /* The level room it stands in (kek_level.h), kept up to date by the game
       with kek_level_locate as it moves; KEK_ENTITY_NO_ROOM after init. Only
       kek_entity_draw_seen reads it. */
    uint16_t room;
    KEK_EntityAttachment attached[KEK_ENTITY_ATTACHMENTS];
} KEK_Entity;

/* An event with the entity it came from: its index in the array stepped. */
typedef struct KEK_EntityEvent {
    uint16_t entity;
    KEK_AnimEvent event;
} KEK_EntityEvent;

/* Sets up an entity: the model at the transform, playing clip 0 from its
   start (nothing, for a model without clips: it draws frame 0), nothing
   attached, no flags. */
void kek_entity_init(KEK_Entity* entity, KEK_ModelHandle model, KEK_Transform3D transform);

/* Hangs a model on the entity's tag of that name, in the first free
   attachment. A model already on that tag is replaced. Returns the
   attachment's index, or -1 for an entity whose model has no such tag, or
   no attachment free. The tag is looked up here, by name, once: give the
   entity another model and attach again. */
int kek_entity_attach(KEK_engine* e, KEK_Entity* entity, const char* tag, KEK_ModelHandle model);

/* Takes whatever hangs on the tag off. */
void kek_entity_detach(KEK_engine* e, KEK_Entity* entity, const char* tag);

/* Plays the entity's model's clip of that name from its start. Returns 0,
   changing nothing, for a clip the model does not have. */
int kek_entity_play(KEK_engine* e, KEK_Entity* entity, const char* clip);

/* Advances every entity's clip by dt seconds, as kek_anim_step does one.
   Writes the events passed over, entity by entity in array order, up to
   max_events in all, and returns how many it wrote; the rest are dropped,
   so give it room for the busiest frame. */
int kek_entity_step(KEK_engine* e, KEK_Entity* entities, uint16_t count, float dt, KEK_EntityEvent* events,
                    int max_events);

/* Draws every entity that is not hidden on the frame its clip shows, and
   what hangs on its tags, frame 0 of each, at the tag on that frame. A stale
   handle draws nothing. */
void kek_entity_draw(KEK_engine* e, const KEK_Entity* entities, uint16_t count);

/* kek_entity_draw, skipping every entity whose room was not seen: seen is a
   byte per room, rooms of them, as kek_level_see fills KEK_Level.seen.
       kek_level_draw(e, &level);
       kek_entity_draw_seen(e, ents, 4, level.seen, level.rooms_count);
   An entity in KEK_ENTITY_NO_ROOM, or in a room past rooms, is drawn: not
   knowing where it is is no reason to lose it. A null seen draws them all. */
void kek_entity_draw_seen(KEK_engine* e, const KEK_Entity* entities, uint16_t count, const uint8_t* seen,
                          uint16_t rooms);

/* kek_entity_draw_seen with the level's seen rooms, each entity and what it
   holds lit by its room's baked light (kek_level_light_room): a grunt in a
   dark corridor is dark; and in its room's fog mode (kek_level_fog_room): a
   grunt far across an open courtyard dissolves into the sky, one at the
   end of a hall fades into the fog colour, as the room's walls do. An
   entity in no room, or in a room without baked light, is drawn with the
   light as it was set, and in no room with the fog mode as it was set; the
   engine's light and fog mode are put back as they were afterwards. A null
   level draws them all, as kek_entity_draw. */
void kek_entity_draw_level(KEK_engine* e, const KEK_Entity* entities, uint16_t count, const KEK_Level* level);

#ifdef __cplusplus
}
#endif

#endif // KEK_ENTITY_H
