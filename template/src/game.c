/*
The starting scene: a floor, a few spinning cubes, a pyramid built by hand, a
free-flying camera and a HUD. Everything a scene does is here once — loading
and freeing with an arena mark, building a model in code, a camera from yaw and
pitch, polling keys, drawing 3D then 2D — so replace it piece by piece rather
than starting from nothing.

Controls: W/A/S/D move, arrows look, Space/Shift up and down.
*/
#include <math.h>
#include <stdio.h>
#include <kek.h>
#include <kek_2d.h>
#include <kek_3d.h>
#include <kek_arena.h>
#include <kek_model.h>
#include <kek_texture.h>
#include "game.h"

#define GAME_SKY_COLOR 77u
#define GAME_FLOOR_SIZE 40.f
#define GAME_FLOOR_TILE 4.f
#define GAME_CUBES 5
#define GAME_MOVE_SPEED 3.f      /* units a second */
#define GAME_TURN_SPEED 1.6f     /* radians a second */
#define GAME_PI 3.14159265f

typedef struct GAME_Prop {
    KEK_ModelHandle model;
    KEK_Transform3D transform;
    float spin; /* radians a second around y */
} GAME_Prop;

typedef struct GAME_MainScene {
    KEK_scene base; /* first, so a KEK_scene* is a GAME_MainScene* */
    KEK_ArenaMark mark;
    KEK_camera camera;
    float yaw;
    float pitch;
    float elapsed;
    KEK_ModelHandle floor;
    KEK_ModelHandle pyramid;
    GAME_Prop props[GAME_CUBES + 1];
    int props_count;
} GAME_MainScene;

static GAME_MainScene GAME_MAIN;

/* The engine applies Euler rotations X, then Y, then Z. A camera that turns
   by yaw and then tilts by pitch around its own sideways axis has to be
   converted, or pitching after a turn rolls the view instead. */
static KEK_FVec3 game_camera_rotation_(float yaw, float pitch) {
    float cy = cosf(yaw), sy = sinf(yaw);
    float cp = cosf(pitch), sp = sinf(pitch);
    float horizontal = sqrtf(cy * cy + sy * sy * sp * sp);
    return (KEK_FVec3){
        atan2f(sp, cy * cp),
        atan2f(sy * cp, horizontal),
        atan2f(sy * sp, cy)
    };
}

/* +1, -1, or 0 when both or neither are held. */
static float game_key_axis_(const KEK_engine* e, KEK_scancode positive, KEK_scancode negative) {
    return (float)kek_key_held(e, positive) - (float)kek_key_held(e, negative);
}

/* One quad facing up, its texture repeated every GAME_FLOOR_TILE units. A
   model's vertices are a byte an axis inside its box, so a big flat model
   is fine but a big detailed one loses precision: split large levels into
   pieces. */
static KEK_ModelHandle game_make_floor_(KEK_engine* e) {
    const float h = GAME_FLOOR_SIZE * 0.5f;
    const float t = GAME_FLOOR_SIZE / GAME_FLOOR_TILE;
    const KEK_FVec3 positions[4] = {{-h, 0.f, -h}, {-h, 0.f, h}, {h, 0.f, h}, {h, 0.f, -h}};
    KEK_ModelHandle handle = kek_model_create(e, 4, 2, 4, KEK_MODEL_FACE_UVS);
    KEK_model* m = kek_model_get(e, handle);

    if (!m) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    kek_model_quantise(m, positions);
    m->faces[0] = (KEK_model_face){0, 1, 2};
    m->faces[1] = (KEK_model_face){0, 2, 3};
    m->uvs[0] = (KEK_FVec2){0.f, 0.f};
    m->uvs[1] = (KEK_FVec2){0.f, t};
    m->uvs[2] = (KEK_FVec2){t, t};
    m->uvs[3] = (KEK_FVec2){t, 0.f};
    m->face_uvs[0] = (KEK_model_face_uv){0, 1, 2};
    m->face_uvs[1] = (KEK_model_face_uv){0, 2, 3};
    m->texture = kek_default_texture_handle(e);
    return handle;
}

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
    KEK_ModelHandle cube = kek_default_cube_model_handle(e);

    /* Everything the scene creates comes after this mark, and exit() gives
       it all back at once. Load a level the same way. */
    s->mark = kek_arena_mark(e);

    s->camera = KEK_DEFAULT_CAMERA;
    s->camera.position = (KEK_FVec3){0.f, 1.5f, -6.f};
    s->yaw = 0.f;
    s->pitch = -0.15f;
    s->camera.rotation = game_camera_rotation_(s->yaw, s->pitch);
    s->elapsed = 0.f;

    kek_3d_set_light(e, (KEK_FVec3){0.4f, -1.f, 0.6f}, 0.35f);
    kek_3d_set_fog(e, 12.f, 30.f);
    kek_3d_set_fog_color(e, GAME_SKY_COLOR);

    s->floor = game_make_floor_(e);
    s->pyramid = game_make_pyramid_(e);

    /* Assets from files instead, through the asset provider (assets/):
         KEK_ModelHandle cat = kek_file_model_load(e, "cat.kmf");
         KEK_TextureHandle tex = kek_file_image_load(e, "wall.kif");
       Both return an invalid handle when the file is missing or broken. */

    s->props_count = 0;
    for (int i = 0; i < GAME_CUBES; ++i) {
        float a = 2.f * GAME_PI * (float)i / (float)GAME_CUBES;
        GAME_Prop* p = &s->props[s->props_count++];
        p->model = cube;
        p->transform = (KEK_Transform3D){
            {4.f * sinf(a), 0.5f, 4.f * cosf(a)}, {0.f, a, 0.f}, {1.f, 1.f, 1.f}
        };
        p->spin = 0.5f + 0.25f * (float)i;
    }
    if (s->pyramid != KEK_MODEL_HANDLE_INVALID) {
        GAME_Prop* p = &s->props[s->props_count++];
        p->model = s->pyramid;
        p->transform = (KEK_Transform3D){{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.5f, 2.f, 1.5f}};
        p->spin = -0.3f;
    }
}

static void game_main_exit_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    kek_arena_release(e, s->mark);
    s->floor = KEK_MODEL_HANDLE_INVALID;
    s->pyramid = KEK_MODEL_HANDLE_INVALID;
    s->props_count = 0;
}

/* dt is milliseconds, already clamped by the engine. */
static void game_main_update_(KEK_scene* scene, KEK_engine* e, float dt) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    const float t = dt / 1000.f;
    float forward = game_key_axis_(e, KEK_SCANCODE_W, KEK_SCANCODE_S);
    float strafe = game_key_axis_(e, KEK_SCANCODE_D, KEK_SCANCODE_A);
    float lift = (float)kek_key_held(e, KEK_SCANCODE_SPACE)
        - (float)(kek_key_held(e, KEK_SCANCODE_LSHIFT) || kek_key_held(e, KEK_SCANCODE_RSHIFT));
    KEK_FVec3 move;

    s->yaw += game_key_axis_(e, KEK_SCANCODE_LEFT, KEK_SCANCODE_RIGHT) * GAME_TURN_SPEED * t;
    s->pitch += game_key_axis_(e, KEK_SCANCODE_UP, KEK_SCANCODE_DOWN) * GAME_TURN_SPEED * t;
    if (s->pitch > 1.5f) s->pitch = 1.5f;
    if (s->pitch < -1.5f) s->pitch = -1.5f;

    /* Forward is +z at yaw 0, and yaw turns it toward -x. */
    move = (KEK_FVec3){
        cosf(s->yaw) * strafe - sinf(s->yaw) * forward,
        lift,
        sinf(s->yaw) * strafe + cosf(s->yaw) * forward
    };
    kek_normalize_fvec3(&move);
    kek_mul_fvec3_n(&move, GAME_MOVE_SPEED * t);
    kek_add_fvec3(&s->camera.position, &move);
    s->camera.rotation = game_camera_rotation_(s->yaw, s->pitch);

    for (int i = 0; i < s->props_count; ++i) {
        s->props[i].transform.rotation.y += s->props[i].spin * t;
    }
    s->elapsed += t;
}

/* The frame arrives cleared to palette index 0 with an empty depth buffer.
   3D first, then 2D on top: 2D does not test or write depth. */
static void game_main_render_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    KEK_model* floor = kek_model_get(e, s->floor);
    char hud[96];

    kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, e->h}, GAME_SKY_COLOR);

    if (kek_3d_begin_view(e, &s->camera)) {
        if (floor) {
            kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT);
            kek_3d_draw_model(e, floor, (KEK_Transform3D){{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
            kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_CLAMP);
        }
        for (int i = 0; i < s->props_count; ++i) {
            KEK_model* m = kek_model_get(e, s->props[i].model);
            if (m) {
                kek_3d_draw_model(e, m, s->props[i].transform);
            }
        }
    }

    (void)snprintf(hud, sizeof hud, "%.1f %.1f %.1f  t=%.1f",
                   s->camera.position.x, s->camera.position.y, s->camera.position.z, s->elapsed);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 4}, hud, 15);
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
