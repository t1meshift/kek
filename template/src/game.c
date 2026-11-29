/*
The starting scene: walk the level, pick up the five spinning cubes, mind the
grunts. It shows each part of a scene once — the level and the player from
their own files, props drawn from an array, a prop that blocks, overlap tests
for pickups, a ray for what the crosshair is on, animated enemies through the
engine's entity pass (enemy.c), 3D then a 2D HUD, and everything loaded after
an arena mark and freed at exit — so replace it piece by piece rather than
starting from nothing.

Controls: W/A/S/D walk, Shift runs, Space jumps, arrows look, F strikes.
*/
#include <math.h>
#include <stdio.h>
#include <kek.h>
#include <kek_2d.h>
#include <kek_3d.h>
#include <kek_arena.h>
#include <kek_collide.h>
#include <kek_model.h>
#include "enemy.h"
#include "game.h"
#include "level.h"
#include "player.h"

#define GAME_SKY_COLOR 77u
#define GAME_PICKUPS 5
#define GAME_PICKUP_SIZE 0.5f
#define GAME_PI 3.14159265f

typedef struct GAME_Pickup {
    KEK_FVec3 position;
    float spin;
    int taken;
} GAME_Pickup;

typedef struct GAME_MainScene {
    KEK_scene base; /* first, so a KEK_scene* is a GAME_MainScene* */
    KEK_ArenaMark mark;
    GAME_Level level;
    GAME_Player player;
    KEK_ModelHandle pyramid;
    KEK_Transform3D pyramid_transform;
    GAME_Pickup pickups[GAME_PICKUPS];
    GAME_Enemies enemies;
    int taken;
    float elapsed;
    /* What the crosshair is on, for the HUD: a distance, or < 0 for nothing. */
    float aim;
} GAME_MainScene;

static GAME_MainScene GAME_MAIN;

static const KEK_FVec3 GAME_PICKUP_PLACES[GAME_PICKUPS] = {
    {3.f, 1.f, 3.f}, {-3.f, 1.f, 3.f}, {0.f, 2.f, 13.f}, {5.f, 2.6f, 22.5f}, {-6.f, 2.f, 24.f}
};

/* A square pyramid with a palette colour per face and no texture. Faces wind
   clockwise as seen from outside; the other side is culled. */
static KEK_ModelHandle game_make_pyramid_(KEK_engine* e) {
    const KEK_FVec3 positions[5] = {
        {-0.5f, 0.f, -0.5f}, {0.5f, 0.f, -0.5f}, {0.5f, 0.f, 0.5f}, {-0.5f, 0.f, 0.5f},
        {0.f, 1.f, 0.f}
    };
    static const KEK_model_face faces[6] = {
        {0, 4, 1}, {1, 4, 2}, {2, 4, 3}, {3, 4, 0}, {0, 1, 2}, {0, 2, 3}
    };
    static const uint8_t colors[6] = {12, 14, 10, 9, 8, 8};
    KEK_ModelHandle handle = kek_model_create(e, 5, 6, 0, KEK_MODEL_FACE_COLORS);
    KEK_model* m = kek_model_get(e, handle);

    if (!m) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    kek_model_quantise(m, positions);
    for (int i = 0; i < 6; ++i) {
        m->faces[i] = faces[i];
        m->face_colors[i] = colors[i];
    }
    return handle;
}

static void game_main_enter_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;

    /* Everything the scene creates comes after this mark, and exit() gives
       it all back at once. */
    s->mark = kek_arena_mark(e);

    kek_3d_set_light(e, (KEK_FVec3){0.4f, -1.f, 0.6f}, 0.45f);
    kek_3d_set_fog(e, 15.f, 40.f);
    kek_3d_set_fog_color(e, GAME_SKY_COLOR);

    /* A level that does not fit is a bug to see at once, not to play around:
       the HUD says so. */
    if (!game_level_build(&s->level, e)) {
        s->level.models_count = 0;
    }
    game_player_spawn(&s->player, s->level.spawn, s->level.spawn_yaw);

    /* Assets from files go the same way, through the asset provider:
         KEK_ModelHandle cat = kek_file_model_load(e, "cat.kmf");
       An invalid handle means the file is missing or broken. */
    s->pyramid = game_make_pyramid_(e);
    s->pyramid_transform = (KEK_Transform3D){{0.f, 0.f, 0.f}, {0.f, GAME_PI / 4.f, 0.f}, {1.5f, 2.f, 1.5f}};
    /* It blocks as the box around it, turned or not. */
    (void)game_level_add_solid(&s->level, (KEK_AABB){{-1.06f, 0.f, -1.06f}, {1.06f, 2.f, 1.06f}});

    /* A grunt pacing the far side of the hall, another across the second
       room. Without assets/grunt.kmf and club.kmf there are none. */
    if (game_enemies_load(&s->enemies, e)) {
        (void)game_enemies_spawn(&s->enemies, e, (KEK_FVec3){-4.f, 0.f, 4.5f}, (KEK_FVec3){4.f, 0.f, 4.5f});
        (void)game_enemies_spawn(&s->enemies, e, (KEK_FVec3){6.f, 1.f, 16.f}, (KEK_FVec3){-6.f, 1.f, 16.f});
    }

    for (int i = 0; i < GAME_PICKUPS; ++i) {
        s->pickups[i].position = GAME_PICKUP_PLACES[i];
        s->pickups[i].spin = 1.f + 0.3f * (float)i;
        s->pickups[i].taken = 0;
    }
    s->taken = 0;
    s->elapsed = 0.f;
    s->aim = -1.f;
}

static void game_main_exit_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    kek_arena_release(e, s->mark);
    s->level.models_count = 0;
    s->pyramid = KEK_MODEL_HANDLE_INVALID;
}

static KEK_AABB game_pickup_box_(const GAME_Pickup* p) {
    float h = GAME_PICKUP_SIZE * 0.5f;
    return kek_aabb_around(p->position, (KEK_FVec3){h, h, h});
}

/* dt is milliseconds, already clamped by the engine. */
static void game_main_update_(KEK_scene* scene, KEK_engine* e, float dt) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    const float t = dt / 1000.f;
    KEK_RayHit hit;

    game_player_update(&s->player, e, s->level.solids, s->level.solids_count, t);

    for (int i = 0; i < GAME_PICKUPS; ++i) {
        GAME_Pickup* p = &s->pickups[i];
        if (!p->taken && kek_aabb_overlap(s->player.body, game_pickup_box_(p))) {
            p->taken = 1;
            ++s->taken;
        }
    }

    if (kek_key_pressed(e, KEK_SCANCODE_F)) {
        (void)game_enemies_strike(&s->enemies, e, game_player_eye(&s->player), game_player_forward(&s->player));
    }
    game_enemies_update(&s->enemies, e, s->level.solids, s->level.solids_count, game_player_feet(&s->player), t);

    s->aim = kek_ray_aabbs(s->level.solids, s->level.solids_count, game_player_eye(&s->player),
                           game_player_forward(&s->player), 50.f, &hit) ? hit.t : -1.f;
    s->elapsed += t;
}

/* The frame arrives cleared to palette index 0 with an empty depth buffer.
   3D first, then 2D on top: 2D does not test or write depth. */
static void game_main_render_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    KEK_camera camera = game_player_camera(&s->player);
    KEK_model* cube = kek_model_get(e, kek_default_cube_model_handle(e));
    KEK_model* pyramid = kek_model_get(e, s->pyramid);
    KEK_FVec3 feet = game_player_feet(&s->player);
    int cx = e->w / 2, cy = e->h / 2;
    char hud[96];

    kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, e->h}, GAME_SKY_COLOR);

    if (kek_3d_begin_view(e, &camera)) {
        game_level_draw(&s->level, e);
        if (pyramid) {
            kek_3d_draw_model(e, pyramid, s->pyramid_transform);
        }
        for (int i = 0; cube && i < GAME_PICKUPS; ++i) {
            const GAME_Pickup* p = &s->pickups[i];
            KEK_FVec3 at = p->position;
            if (p->taken) {
                continue;
            }
            at.y += 0.1f * sinf(2.f * s->elapsed + (float)i);
            kek_3d_draw_model(e, cube, (KEK_Transform3D){
                at, {0.3f, p->spin * s->elapsed, 0.f},
                {GAME_PICKUP_SIZE, GAME_PICKUP_SIZE, GAME_PICKUP_SIZE}});
        }
        game_enemies_draw(&s->enemies, e);
    }

    /* A blow landed: the edges of the screen go red for a moment. */
    if (s->enemies.flash > 0.f) {
        kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, 4}, 4);
        kek_2d_rect(e, (KEK_IVec2){0, e->h - 4}, (KEK_IVec2){e->w, e->h}, 4);
        kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){4, e->h}, 4);
        kek_2d_rect(e, (KEK_IVec2){e->w - 4, 0}, (KEK_IVec2){e->w, e->h}, 4);
    }

    kek_2d_line(e, (KEK_IVec2){cx - 3, cy}, (KEK_IVec2){cx + 3, cy}, 15);
    kek_2d_line(e, (KEK_IVec2){cx, cy - 3}, (KEK_IVec2){cx, cy + 3}, 15);

    if (s->level.models_count == 0) {
        kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 20}, "level did not fit the arena", 12);
    }
    (void)snprintf(hud, sizeof hud, "cubes %d/%d  hits taken %d", s->taken, GAME_PICKUPS, s->enemies.hits);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 4}, hud, s->taken == GAME_PICKUPS ? 14 : 15);
    (void)snprintf(hud, sizeof hud, "%.1f %.1f %.1f %s aim %.1f", feet.x, feet.y, feet.z,
                   s->player.on_ground ? "ground" : "air", s->aim);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, e->h - 12}, hud, 15);
}

KEK_scene* game_init(void) {
    GAME_MAIN.base = (KEK_scene){
        .enter = game_main_enter_,
        .exit = game_main_exit_,
        .update = game_main_update_,
        .render = game_main_render_,
        /* Keys are polled in update; these callbacks are for text input and
           the like. */
        .key_down = NULL,
        .key_up = NULL,
        .tag = 1u
    };
    return &GAME_MAIN.base;
}
