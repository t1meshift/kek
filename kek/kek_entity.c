#include "kek_entity.h"

#include <string.h>
#include "kek_internal.h"

void kek_entity_init(KEK_Entity* entity, KEK_ModelHandle model, KEK_Transform3D transform) {
    if (!entity) {
        return;
    }
    memset(entity, 0, sizeof(*entity));
    entity->model = model;
    entity->transform = transform;
    entity->room = KEK_ENTITY_NO_ROOM;
    kek_anim_play(&entity->anim, 0);
    for (int i = 0; i < KEK_ENTITY_ATTACHMENTS; ++i) {
        entity->attached[i].model = KEK_MODEL_HANDLE_INVALID;
    }
}

int kek_entity_attach(KEK_engine* e, KEK_Entity* entity, const char* tag, KEK_ModelHandle model) {
    int index, slot = -1;

    if (!entity) {
        return -1;
    }
    index = kek_anim_find_tag(kek_model_get(e, entity->model), tag);
    if (index < 0) {
        return -1;
    }
    /* The one already on the tag if there is one, else the first free. */
    for (int i = 0; i < KEK_ENTITY_ATTACHMENTS; ++i) {
        const KEK_EntityAttachment* a = &entity->attached[i];
        if (a->model != KEK_MODEL_HANDLE_INVALID && a->tag == index) {
            slot = i;
            break;
        }
        if (slot < 0 && a->model == KEK_MODEL_HANDLE_INVALID) {
            slot = i;
        }
    }
    if (slot < 0) {
        return -1;
    }
    entity->attached[slot].model = model;
    entity->attached[slot].tag = (uint8_t)index;
    return slot;
}

void kek_entity_detach(KEK_engine* e, KEK_Entity* entity, const char* tag) {
    int index;

    if (!entity) {
        return;
    }
    index = kek_anim_find_tag(kek_model_get(e, entity->model), tag);
    for (int i = 0; index >= 0 && i < KEK_ENTITY_ATTACHMENTS; ++i) {
        if (entity->attached[i].tag == index) {
            entity->attached[i].model = KEK_MODEL_HANDLE_INVALID;
        }
    }
}

int kek_entity_play(KEK_engine* e, KEK_Entity* entity, const char* clip) {
    int index;

    if (!entity) {
        return 0;
    }
    index = kek_anim_find_clip(kek_model_get(e, entity->model), clip);
    if (index < 0) {
        return 0;
    }
    kek_anim_play(&entity->anim, (uint16_t)index);
    return 1;
}

int kek_entity_step(KEK_engine* e, KEK_Entity* entities, uint16_t count, float dt, KEK_EntityEvent* events,
                    int max_events) {
    /* Room for one frame's events of one entity: a step longer than a clip
       reports each of its events once, and a clip has few. What does not fit
       here is dropped like what does not fit in the caller's array. */
    KEK_AnimEvent passed[8];
    int n = 0;

    if (!entities) {
        return 0;
    }
    if (!events || max_events < 0) {
        max_events = 0;
    }
    for (uint16_t i = 0; i < count; ++i) {
        const KEK_model* m;
        int room = max_events - n;
        int got;

        if (entities[i].model == KEK_MODEL_HANDLE_INVALID) {
            continue;
        }
        m = kek_model_get(e, entities[i].model);
        got = kek_anim_step(m, &entities[i].anim, dt, passed, room < 8 ? room : 8);
        for (int j = 0; events && j < got; ++j) {
            events[n].entity = i;
            events[n].event = passed[j];
            ++n;
        }
    }
    return n;
}

void kek_entity_draw(KEK_engine* e, const KEK_Entity* entities, uint16_t count) {
    kek_entity_draw_seen(e, entities, count, 0, 0);
}

/* The entity on its clip's frame and what hangs on its tags. */
static void kek_entity_draw_one_(KEK_engine* e, const KEK_Entity* ent) {
    KEK_model* m = kek_model_get(e, ent->model);
    uint16_t frame;

    if (!m) {
        return;
    }
    frame = kek_anim_frame(m, &ent->anim);
    kek_3d_draw_model_frame(e, m, frame, ent->transform);
    for (int a = 0; a < KEK_ENTITY_ATTACHMENTS; ++a) {
        KEK_Transform3D at;
        KEK_model* held;

        if (ent->attached[a].model == KEK_MODEL_HANDLE_INVALID) {
            continue;
        }
        held = kek_model_get(e, ent->attached[a].model);
        if (held && kek_anim_tag_at(m, frame, ent->attached[a].tag, ent->transform, &at)) {
            kek_3d_draw_model(e, held, at);
        }
    }
}

static int kek_entity_skipped_(const KEK_Entity* ent, const uint8_t* seen, uint16_t rooms) {
    return ent->model == KEK_MODEL_HANDLE_INVALID || (ent->flags & KEK_ENTITY_HIDDEN) != 0
        || (seen && ent->room < rooms && !seen[ent->room]);
}

void kek_entity_draw_seen(KEK_engine* e, const KEK_Entity* entities, uint16_t count, const uint8_t* seen,
                          uint16_t rooms) {
    if (!entities) {
        return;
    }
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_ENTITIES);
    for (uint16_t i = 0; i < count; ++i) {
        if (!kek_entity_skipped_(&entities[i], seen, rooms)) {
            kek_entity_draw_one_(e, &entities[i]);
        }
    }
    KEK_PROFILE_END_(e, KEK_PROFILE_ENTITIES);
}

void kek_entity_draw_level(KEK_engine* e, const KEK_Entity* entities, uint16_t count, const KEK_Level* level) {
    KEK_light light;

    if (!e || !entities) {
        return;
    }
    if (!level) {
        kek_entity_draw_seen(e, entities, count, 0, 0);
        return;
    }
    /* Each entity sets the room's light and fog mode or leaves the ones it
       found; the ones the caller had come back whichever, fog mode
       included, since it is part of the light. */
    light = e->light;
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_ENTITIES);
    for (uint16_t i = 0; i < count; ++i) {
        const KEK_Entity* ent = &entities[i];
        if (kek_entity_skipped_(ent, level->seen, level->rooms_count)) {
            continue;
        }
        if (!kek_level_light_room(e, level, ent->room)) {
            e->light = light;
        }
        (void)kek_level_fog_room(e, level, ent->room);
        kek_entity_draw_one_(e, ent);
    }
    KEK_PROFILE_END_(e, KEK_PROFILE_ENTITIES);
    e->light = light;
}
