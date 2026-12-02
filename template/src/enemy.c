/*
Grunts with clubs: the engine's entity pass (kek_entity.h) drawing and
playing them, the game deciding what they do. assets/grunt.kmf and
assets/club.kmf come from kek's demo/art/grunt.blend and club.blend through
scripts/blender_to_kmf.py; the club is drawn on the grunt's tag hand_r, so it
swings with the attack without the game placing it. Where grunts stand and
patrol is the level's: its "grunt" instances, whose model is grunt.kmf.
*/
#include <math.h>
#include <string.h>
#include <kek_brush.h>
#include <kek_file_model.h>
#include "enemy.h"

#define GAME_ENEMY_SPEED 1.1f       /* units a second, about what the walk clip's stride covers */
#define GAME_ENEMY_SIGHT 9.f        /* sees the player this far, if nothing is in between */
#define GAME_ENEMY_REACH 1.4f       /* starts a swing this close */
#define GAME_ENEMY_HIT_REACH 1.9f   /* the swing lands if the player is still this close */
#define GAME_ENEMY_HALF_WIDTH 0.3f
#define GAME_ENEMY_HALF_HEIGHT 0.85f
#define GAME_ENEMY_EYE 1.5f
#define GAME_STRIKE_REACH 2.5f      /* the player's blow */
#define GAME_STRIKE_CONE 0.8f       /* cosine: within about 37 degrees of straight ahead */
#define GAME_PUFF_RISE 0.12f        /* the middle of a puff's picture, above the foot that kicked it up */

static const KEK_Transform3D GAME_NOWHERE = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};

int game_enemies_load(GAME_Enemies* g, KEK_engine* e, const KEK_SpriteSet* effects) {
    /* The puffs start free: a zeroed sprite has no set. */
    memset(g, 0, sizeof(*g));
    for (int i = 0; i < GAME_ENEMIES_MAX; ++i) {
        kek_entity_init(&g->entities[i], KEK_MODEL_HANDLE_INVALID, GAME_NOWHERE);
    }
    g->effects = effects;
    g->sounds = NULL;
    g->club = kek_file_model_load(e, "club.kmf");
    return g->club != KEK_MODEL_HANDLE_INVALID;
}

void game_enemies_set_sounds(GAME_Enemies* g, const KEK_SoundBank* sounds) {
    if (g) {
        g->sounds = sounds;
    }
}

/* Dust at the foot that came down: the first free slot, else the next in
   turn, which is the one that has been playing longest. It keeps the room it
   is in for the level pass's light and fog. */
static void game_enemies_puff_(GAME_Enemies* g, const KEK_Level* level, KEK_FVec3 foot) {
    int dust = kek_sprite_set_find(g->effects, "dust");
    int slot = -1;
    KEK_Sprite* p;

    if (dust < 0) {
        return;
    }
    for (int i = 0; i < GAME_PUFFS_MAX && slot < 0; ++i) {
        if (!g->puffs[i].set) {
            slot = i;
        }
    }
    if (slot < 0) {
        slot = g->next_puff;
        g->next_puff = (g->next_puff + 1) % GAME_PUFFS_MAX;
    }
    p = &g->puffs[slot];
    kek_sprite_init(p, g->effects, (uint16_t)dust, (KEK_FVec3){foot.x, foot.y + GAME_PUFF_RISE, foot.z});
    (void)kek_sprite_play(p, "puff");
    /* Dust is seen through: half of its pixels, in a pattern. */
    p->flags = KEK_SPRITE_DITHER_50;
    p->room = kek_level_locate(level, foot, KEK_LEVEL_ROOM_NONE);
}

/* Turned so that its front, +Z, points along (dx, dz). */
static float game_enemy_yaw_(float dx, float dz) {
    return atan2f(-dx, dz);
}

/* Starts a clip unless it is already playing: walking on from patrol into a
   chase must not restart the stride. */
static void game_enemy_play_(KEK_engine* e, KEK_Entity* ent, const char* clip) {
    int index = kek_anim_find_clip(kek_model_get(e, ent->model), clip);
    if (index >= 0 && (ent->anim.clip != (uint16_t)index || ent->anim.finished)) {
        kek_anim_play(&ent->anim, (uint16_t)index);
    }
}

int game_enemies_spawn(GAME_Enemies* g, KEK_engine* e, KEK_ModelHandle grunt, KEK_FVec3 from, KEK_FVec3 to) {
    if (grunt == KEK_MODEL_HANDLE_INVALID || g->club == KEK_MODEL_HANDLE_INVALID) {
        return 0;
    }
    for (int i = 0; i < GAME_ENEMIES_MAX; ++i) {
        KEK_Entity* ent = &g->entities[i];
        if (ent->model != KEK_MODEL_HANDLE_INVALID) {
            continue;
        }
        kek_entity_init(ent, grunt,
                        (KEK_Transform3D){from, {0.f, game_enemy_yaw_(to.x - from.x, to.z - from.z), 0.f},
                                          {1.f, 1.f, 1.f}});
        (void)kek_entity_attach(e, ent, "hand_r", g->club);
        game_enemy_play_(e, ent, "walk");
        g->enemies[i] = (GAME_Enemy){GAME_ENEMY_PATROL, from, to, 1};
        return 1;
    }
    return 0;
}

/* Whether the enemy at feet sees the player's feet: near enough, and no
   solid in between at eye height. */
static int game_enemy_sees_(const KEK_AABB* solids, uint32_t count, KEK_FVec3 feet, KEK_FVec3 player) {
    KEK_FVec3 d = {player.x - feet.x, player.y - feet.y, player.z - feet.z};
    float dist = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    KEK_RayHit hit;

    if (dist > GAME_ENEMY_SIGHT) {
        return 0;
    }
    if (dist < 1e-3f) {
        return 1;
    }
    d = (KEK_FVec3){d.x / dist, d.y / dist, d.z / dist};
    return !kek_ray_aabbs(solids, count, (KEK_FVec3){feet.x, feet.y + GAME_ENEMY_EYE, feet.z}, d, dist, &hit);
}

/* Walks towards target through the solids, turning to face the way it goes.
   Returns the distance left on the ground plane. */
static float game_enemy_walk_(KEK_Entity* ent, const KEK_AABB* solids, uint32_t count, KEK_FVec3 target,
                              float t) {
    KEK_FVec3* feet = &ent->transform.position;
    float dx = target.x - feet->x, dz = target.z - feet->z;
    float dist = sqrtf(dx * dx + dz * dz);
    float step = GAME_ENEMY_SPEED * t;
    KEK_AABB body;

    if (dist < 1e-3f) {
        return 0.f;
    }
    if (step > dist) {
        step = dist;
    }
    ent->transform.rotation.y = game_enemy_yaw_(dx, dz);
    /* The body stands on the floor, touching it, which is not overlapping:
       moving flat, it slides along walls and never sinks. */
    body = kek_aabb_around((KEK_FVec3){feet->x, feet->y + GAME_ENEMY_HALF_HEIGHT, feet->z},
                           (KEK_FVec3){GAME_ENEMY_HALF_WIDTH, GAME_ENEMY_HALF_HEIGHT, GAME_ENEMY_HALF_WIDTH});
    (void)kek_move_aabb(solids, count, &body, (KEK_FVec3){dx / dist * step, 0.f, dz / dist * step}, 0.f);
    feet->x = (body.min.x + body.max.x) * 0.5f;
    feet->z = (body.min.z + body.max.z) * 0.5f;
    return dist - step;
}

static float game_flat_distance_(KEK_FVec3 a, KEK_FVec3 b) {
    float dx = b.x - a.x, dz = b.z - a.z;
    return sqrtf(dx * dx + dz * dz);
}

void game_enemies_update(GAME_Enemies* g, KEK_engine* e, const KEK_Level* level, KEK_FVec3 player_feet,
                         float t) {
    const KEK_AABB* solids = level->solids;
    uint32_t count = level->solids_count;
    KEK_EntityEvent events[8];
    int n;

    for (int i = 0; i < GAME_ENEMIES_MAX; ++i) {
        KEK_Entity* ent = &g->entities[i];
        GAME_Enemy* en = &g->enemies[i];
        KEK_FVec3 feet = ent->transform.position;
        float apart = game_flat_distance_(feet, player_feet);
        int sees;

        if (ent->model == KEK_MODEL_HANDLE_INVALID || en->state == GAME_ENEMY_DEAD) {
            continue;
        }
        /* Only on its own floor: a grunt does not climb after the player. */
        sees = fabsf(player_feet.y - feet.y) < 0.5f && game_enemy_sees_(solids, count, feet, player_feet);

        switch (en->state) {
        case GAME_ENEMY_PATROL:
            if (sees) {
                en->state = GAME_ENEMY_CHASE;
                break;
            }
            if (game_enemy_walk_(ent, solids, count, en->heading_to ? en->to : en->from, t) < 0.05f) {
                en->heading_to = !en->heading_to;
            }
            break;
        case GAME_ENEMY_CHASE:
            if (!sees) {
                en->state = GAME_ENEMY_PATROL;
            } else if (apart < GAME_ENEMY_REACH) {
                en->state = GAME_ENEMY_ATTACK;
                ent->transform.rotation.y = game_enemy_yaw_(player_feet.x - feet.x, player_feet.z - feet.z);
                game_enemy_play_(e, ent, "attack");
                break;
            } else {
                (void)game_enemy_walk_(ent, solids, count, player_feet, t);
            }
            break;
        case GAME_ENEMY_ATTACK:
            if (ent->anim.finished) {
                en->state = GAME_ENEMY_CHASE;
            }
            break;
        case GAME_ENEMY_DEAD:
            break;
        }
        if (en->state == GAME_ENEMY_PATROL || en->state == GAME_ENEMY_CHASE) {
            game_enemy_play_(e, ent, "walk");
        }
    }

    /* The room each one stands in, with the one it was in as the hint: what
       lets the entity pass skip grunts behind a wall. The dead too, since a
       fresh entity is in no room, which is always drawn. */
    for (int i = 0; i < GAME_ENEMIES_MAX; ++i) {
        KEK_Entity* ent = &g->entities[i];
        if (ent->model != KEK_MODEL_HANDLE_INVALID) {
            ent->room = kek_level_locate(level, ent->transform.position, ent->room);
        }
    }

    /* Every grunt's clip in one pass; their events, each with whose it is. */
    n = kek_entity_step(e, g->entities, GAME_ENEMIES_MAX, t, events, 8);
    for (int k = 0; k < n; ++k) {
        const KEK_Entity* ent = &g->entities[events[k].entity];
        const char* name = events[k].event.name;
        if (strcmp(name, "step") == 0) {
            game_enemies_puff_(g, level, ent->transform.position);
            (void)kek_audio_play_bank_3d(e->audio, g->sounds, "step", ent->transform.position,
                                         0.7f, 16.f, 1.f);
        } else if (strcmp(name, "hit") == 0
                   && game_flat_distance_(ent->transform.position, player_feet) < GAME_ENEMY_HIT_REACH) {
            ++g->hits;
            g->flash = 0.35f;
            (void)kek_audio_play_bank_3d(e->audio, g->sounds, "hit", ent->transform.position,
                                         1.f, 16.f, 1.f);
        }
    }

    /* Dust plays once and is gone: its slot is free when the clip is done. */
    (void)kek_sprite_step(g->puffs, GAME_PUFFS_MAX, t, 0, 0);
    for (int i = 0; i < GAME_PUFFS_MAX; ++i) {
        if (g->puffs[i].set && g->puffs[i].anim.finished) {
            g->puffs[i].set = 0;
        }
    }
    if (g->flash > 0.f) {
        g->flash -= t;
    }
}

int game_enemies_strike(GAME_Enemies* g, KEK_engine* e, KEK_FVec3 eye, KEK_FVec3 forward) {
    int best = -1;
    float best_dist = GAME_STRIKE_REACH;

    for (int i = 0; i < GAME_ENEMIES_MAX; ++i) {
        const KEK_Entity* ent = &g->entities[i];
        KEK_FVec3 chest = ent->transform.position;
        KEK_FVec3 d;
        float dist;

        if (ent->model == KEK_MODEL_HANDLE_INVALID || g->enemies[i].state == GAME_ENEMY_DEAD) {
            continue;
        }
        chest.y += 1.1f;
        d = (KEK_FVec3){chest.x - eye.x, chest.y - eye.y, chest.z - eye.z};
        dist = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (dist < best_dist
            && (d.x * forward.x + d.y * forward.y + d.z * forward.z) > GAME_STRIKE_CONE * dist) {
            best = i;
            best_dist = dist;
        }
    }
    if (best < 0) {
        return 0;
    }
    g->enemies[best].state = GAME_ENEMY_DEAD;
    game_enemy_play_(e, &g->entities[best], "death");
    (void)kek_audio_play_bank_3d(e->audio, g->sounds, "grunt_die",
                                 g->entities[best].transform.position, 1.f, 16.f, 1.f);
    return 1;
}

void game_enemies_draw(const GAME_Enemies* g, KEK_engine* e, const KEK_Level* level) {
    /* The grunts the level saw, each in its room's baked light and fog. */
    kek_entity_draw_level(e, g->entities, GAME_ENEMIES_MAX, level);
    /* The dust in the rooms seen, in theirs: a puff across the open room
       dissolves into the sky as the grunt that kicked it up does. */
    kek_sprite_draw_level(e, g->puffs, GAME_PUFFS_MAX, level);
}
