/*
The starting scene: walk the level, pick up the spinning cubes, mind the
grunts. It shows each part of a scene once — the level loaded from
assets/level.klf and what is placed in it made from its instances by class
name, the player from its own file, props drawn from an array, a prop that
blocks, overlap tests for pickups, a ray for what the crosshair is on,
animated enemies through the
engine's entity pass (enemy.c), 3D then a 2D HUD, and everything loaded after
an arena mark and freed at exit — so replace it piece by piece rather than
starting from nothing.

Controls: W/A/S/D walk, Shift runs, Space jumps, the mouse or the arrows look,
F or the left button strikes, Tab
shows which rooms the portals let through (and, pressed again, draws them
all). F1-F4 switch parts of the frame off; F5 shows where the frame goes, in
a kek built with KEK_PROFILE, and F6 splits the triangles' time into setup, edges and spans.
*/
#include <math.h>
#include <stdio.h>
#include <kek.h>
#include <kek_2d.h>
#include <kek_3d.h>
#include <kek_arena.h>
#include <kek_audio.h>
#include <kek_collide.h>
#include <kek_file_image.h>
#include <kek_file_level.h>
#include <kek_file_music.h>
#include <kek_file_sound.h>
#include <kek_file_sprite.h>
#include <kek_sprite.h>
#include <kek_model.h>
#include <kek_settings.h>
#include <string.h>
#include "enemy.h"
#include "game.h"
#include "level.h"
#include "player.h"
#include "settings.h"

/* Fog. Indoors (the hall and the corridor, rooms with a ceiling) far walls
   fade into a dark warm brown, the colour of an unlit room; in the second
   room, open to the sky, they dissolve into the sky instead (kek_level.h,
   fog and the sky): the level picks the mode by the room, the game only
   the distances and the indoor colour. */
#define GAME_FOG_START 6.f
#define GAME_FOG_END 30.f
#define GAME_INDOOR_FOG_COLOR 210u /* 16, 12, 8 of 63 in the default palette */
/* The sky's faces, in KEK_SkyFace order (kek_3d.h has the layout). */
static const char* const GAME_SKY_FACES[KEK_SKY_FACES] = {
    "sky_px.kif", "sky_nx.kif", "sky_py.kif", "sky_ny.kif", "sky_pz.kif", "sky_nz.kif"
};

/* What the scene keeps of the level's instances, by class: more in the file
   are left out. */
#define GAME_INSTANCES_MAX 32
#define GAME_PICKUPS_MAX 8
#define GAME_PYRAMIDS_MAX 4
#define GAME_POTIONS_MAX 4
#define GAME_PICKUP_SIZE 0.5f
/* Low-res mirror mounted on the hall's south wall behind the spawn (z = -6).
   Rendered into a 32x32 target only while the player is in the hall and
   looking toward it, so spawn and the rest of the level pay nothing for it. */
#define GAME_MIRROR_SIZE 32u
#define GAME_MIRROR_Z (-5.90f)
#define GAME_MIRROR_HALF 1.1f
#define GAME_MIRROR_FRAME_HALF 1.22f
static const KEK_FVec3 GAME_MIRROR_POSITION = {0.f, 1.7f, GAME_MIRROR_Z};

typedef struct GAME_Pickup {
    KEK_FVec3 position;
    float spin;
    int taken;
    uint16_t room; /* drawn only when the level saw it */
} GAME_Pickup;

/* Tab cycles through these: what the portals let through, as outlines of
   where each room can show and a line of numbers; then the same with every
   room drawn, to see what was left out. */
typedef enum GAME_Debug {
    GAME_DEBUG_OFF,
    GAME_DEBUG_ROOMS,
    GAME_DEBUG_ALL_ROOMS,
    GAME_DEBUG_COUNT
} GAME_Debug;

typedef struct GAME_MainScene {
    KEK_scene base; /* first, so a KEK_scene* is a GAME_MainScene* */
    KEK_ArenaMark mark;
    KEK_Level level;
    KEK_FileLevelError level_error;
    /* The level's instances as the loader gave them; enter() makes grunts,
       pickups and pyramids of them by class. */
    KEK_LevelInstance instances[GAME_INSTANCES_MAX];
    uint16_t instances_count;
    GAME_Debug debug;
    KEK_Sky sky;
    GAME_Player player;
    KEK_ModelHandle pyramid;
    KEK_ModelHandle mirror_model;
    KEK_ModelHandle mirror_frame;
    KEK_TextureHandle mirror_texture;
    KEK_Transform3D pyramids[GAME_PYRAMIDS_MAX];
    uint16_t pyramid_rooms[GAME_PYRAMIDS_MAX];
    int pyramids_count;
    GAME_Pickup pickups[GAME_PICKUPS_MAX];
    int pickups_count;
    GAME_Enemies enemies;
    /* Sprites (kek_sprite.h): the set from assets/sprites.ksf, which the
       dust and the potions are drawn from, and the potions standing in the
       level. A taken potion's slot has no set. */
    KEK_SpriteSet sprites;
    KEK_SoundBank sounds;
    KEK_Song music;
    KEK_Sprite potions[GAME_POTIONS_MAX];
    int potions_count;
    int potions_taken;
    int taken;
    float elapsed;
    /* What the crosshair is on, for the HUD: a distance, or < 0 for nothing. */
    float aim;
    /* Frames per second for the HUD, over half a second at a time. One
       update per frame on every platform, so updates over time are frames.
       The time is kek_frame_ms(), not dt: dt stops at KEK_MAX_FRAME_MS, and
       a counter fed by it never read below 10 fps on a 486. */
    int fps_frames;
    float fps_seconds;
    float fps;
    /* F4: grunts, pickups, pyramids not drawn; F1-F3 drive KEK_GraphicsSettings. */
    int off_things;
    GAME_Menu menu;
    /* F5: where the frame went, from the engine's profiler (kek_profile.h),
       which needs kek built with KEK_PROFILE. Frames are summed
       GAME_PROFILE_WINDOW at a time and the last whole window is shown,
       averaged: one frame's numbers jump too much to read. */
    int profile_shown;
    KEK_ProfileFrame profile_sum, profile_window;
    unsigned profile_frames;
} GAME_MainScene;

#define GAME_PROFILE_WINDOW 32u

static GAME_MainScene GAME_MAIN;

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

/* A +Z-facing square on the hall's south wall. U is flipped horizontally
   because the reflected camera looks toward +Z while the player faces -Z. */
static void game_make_mirror_(GAME_MainScene* s, KEK_engine* e) {
    static const KEK_FVec3 positions[4] = {
        { GAME_MIRROR_HALF,  GAME_MIRROR_HALF, 0.f},
        {-GAME_MIRROR_HALF,  GAME_MIRROR_HALF, 0.f},
        {-GAME_MIRROR_HALF, -GAME_MIRROR_HALF, 0.f},
        { GAME_MIRROR_HALF, -GAME_MIRROR_HALF, 0.f}
    };
    static const KEK_FVec3 frame_positions[4] = {
        { GAME_MIRROR_FRAME_HALF,  GAME_MIRROR_FRAME_HALF, 0.f},
        {-GAME_MIRROR_FRAME_HALF,  GAME_MIRROR_FRAME_HALF, 0.f},
        {-GAME_MIRROR_FRAME_HALF, -GAME_MIRROR_FRAME_HALF, 0.f},
        { GAME_MIRROR_FRAME_HALF, -GAME_MIRROR_FRAME_HALF, 0.f}
    };
    KEK_model* mirror;
    KEK_model* frame;

    s->mirror_texture = KEK_TEXTURE_HANDLE_INVALID;
    s->mirror_model = KEK_MODEL_HANDLE_INVALID;
    s->mirror_frame = KEK_MODEL_HANDLE_INVALID;

    s->mirror_texture = kek_texture_create(e, GAME_MIRROR_SIZE, GAME_MIRROR_SIZE);
    if (s->mirror_texture == KEK_TEXTURE_HANDLE_INVALID) {
        return;
    }
    s->mirror_model = kek_model_create(e, 4, 2, 4, KEK_MODEL_FACE_UVS);
    mirror = kek_model_get(e, s->mirror_model);
    if (!mirror) {
        kek_texture_destroy(e, s->mirror_texture);
        s->mirror_texture = KEK_TEXTURE_HANDLE_INVALID;
        return;
    }
    kek_model_quantise(mirror, positions);
    mirror->faces[0] = (KEK_model_face){0, 1, 2};
    mirror->faces[1] = (KEK_model_face){0, 2, 3};
    mirror->uvs[0] = (KEK_FVec2){1.f, 0.f};
    mirror->uvs[1] = (KEK_FVec2){0.f, 0.f};
    mirror->uvs[2] = (KEK_FVec2){0.f, 1.f};
    mirror->uvs[3] = (KEK_FVec2){1.f, 1.f};
    mirror->face_uvs[0] = (KEK_model_face_uv){0, 1, 2};
    mirror->face_uvs[1] = (KEK_model_face_uv){0, 2, 3};
    mirror->texture = s->mirror_texture;

    s->mirror_frame = kek_model_create(e, 4, 2, 0, KEK_MODEL_FACE_COLORS);
    frame = kek_model_get(e, s->mirror_frame);
    if (frame) {
        kek_model_quantise(frame, frame_positions);
        frame->faces[0] = (KEK_model_face){0, 1, 2};
        frame->faces[1] = (KEK_model_face){0, 2, 3};
        frame->face_colors[0] = 8;
        frame->face_colors[1] = 8;
    }
}

/* True when the player stands in the hall in front of the mirror and at least
   one corner or the centre lies within a generous forward view cone. */
static int game_mirror_visible_(const GAME_MainScene* s, const KEK_camera* camera) {
    static const float offsets[5][2] = {
        {0.f, 0.f},
        { GAME_MIRROR_HALF,  GAME_MIRROR_HALF},
        {-GAME_MIRROR_HALF,  GAME_MIRROR_HALF},
        {-GAME_MIRROR_HALF, -GAME_MIRROR_HALF},
        { GAME_MIRROR_HALF, -GAME_MIRROR_HALF}
    };
    KEK_FVec3 forward;

    if (s->level.rooms_count <= GAME_ROOM_HALL || camera->position.z <= GAME_MIRROR_Z + 0.1f) {
        return 0;
    }
    if (kek_level_locate(&s->level, camera->position, s->level.camera_room) != GAME_ROOM_HALL) {
        return 0;
    }
    forward = game_player_forward(&s->player);
    for (int i = 0; i < 5; ++i) {
        float dx = GAME_MIRROR_POSITION.x + offsets[i][0] - camera->position.x;
        float dy = GAME_MIRROR_POSITION.y + offsets[i][1] - camera->position.y;
        float dz = GAME_MIRROR_POSITION.z - camera->position.z;
        float len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (len > 0.f && (dx * forward.x + dy * forward.y + dz * forward.z) > 0.35f * len) {
            return 1;
        }
    }
    return 0;
}

static void game_main_enter_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;

    /* Everything the scene creates comes after this mark, and exit() gives
       it all back at once. */
    s->mark = kek_arena_mark(e);
    game_menu_init(&s->menu);
    game_settings_load(e);

    kek_3d_set_light(e, (KEK_FVec3){0.4f, -1.f, 0.6f}, 0.45f);
    kek_3d_set_fog(e, GAME_FOG_START, GAME_FOG_END);
    kek_3d_set_fog_color(e, GAME_INDOOR_FOG_COLOR);

    /* The level, its textures and the models its instances use, all after
       the mark. A level that does not load is a bug to see at once, not to
       play around: the HUD says so, and the scene runs empty. */
    s->level_error = kek_file_level_load(e, GAME_LEVEL_FILE, &s->level, s->instances, GAME_INSTANCES_MAX,
                                         &s->instances_count);
    game_player_spawn(&s->player, s->level.spawn, s->level.spawn_yaw);
    /* The sky, six 128 x 128 faces, 96 KB of the arena. A face that does
       not load is drawn in the fog colour. */
    for (int i = 0; i < KEK_SKY_FACES; ++i) {
        s->sky.faces[i] = kek_file_image_load(e, GAME_SKY_FACES[i]);
    }

    /* Other assets from files go the same way, through the asset provider:
         KEK_ModelHandle cat = kek_file_model_load(e, "cat.kmf");
       An invalid handle means the file is missing or broken. */
    s->pyramid = game_make_pyramid_(e);
    game_make_mirror_(s, e);
    s->pyramids_count = 0;
    s->pickups_count = 0;
    /* The sprites, then the grunts' clubs and dust. A set that does not load
       is empty: no dust, no potions. Without assets/club.kmf there are no
       grunts. */
    (void)kek_file_sprite_load(e, "sprites.ksf", &s->sprites);
    (void)kek_file_sound_load(e, "sounds.ksb", &s->sounds);
    game_menu_set_sounds(&s->menu, &s->sounds);
    /* The song (art/music.mod, see art/CREDITS.md), looping from its start.
       A song that does not load is no music. e->audio is NULL under the
       headless runner, and every call is then a no-op. */
    if (kek_file_music_load(e, "music.kmu", &s->music) == KEK_FILEMUSIC_OK) {
        (void)kek_music_play(e->audio, &s->music, 0u, 1);
    }
    s->potions_count = 0;
    s->potions_taken = 0;
    (void)game_enemies_load(&s->enemies, e, &s->sprites);
    game_enemies_set_sounds(&s->enemies, &s->sounds);

    /* What each instance is, by its class; the file says where. */
    for (uint16_t i = 0; i < s->instances_count; ++i) {
        const KEK_LevelInstance* in = &s->instances[i];
        KEK_Transform3D t = in->transform;

        if (strcmp(in->class_name, GAME_CLASS_GRUNT) == 0) {
            KEK_FVec3 to = {(float)in->params[0] / GAME_LEVEL_STEPS_PER_UNIT, t.position.y,
                            (float)in->params[1] / GAME_LEVEL_STEPS_PER_UNIT};
            (void)game_enemies_spawn(&s->enemies, e, in->model, t.position, to);
        } else if (strcmp(in->class_name, GAME_CLASS_PICKUP) == 0 && s->pickups_count < GAME_PICKUPS_MAX) {
            GAME_Pickup* p = &s->pickups[s->pickups_count];
            p->position = t.position;
            p->spin = 1.f + 0.3f * (float)s->pickups_count;
            p->taken = 0;
            p->room = in->room;
            ++s->pickups_count;
        } else if (strcmp(in->class_name, GAME_CLASS_POTION) == 0 && s->potions_count < GAME_POTIONS_MAX
                   && kek_sprite_set_find(&s->sprites, "potion") >= 0) {
            KEK_Sprite* p = &s->potions[s->potions_count++];
            kek_sprite_init(p, &s->sprites, (uint16_t)kek_sprite_set_find(&s->sprites, "potion"), t.position);
            (void)kek_sprite_play(p, "glint");
            p->room = in->room;
        } else if (strcmp(in->class_name, GAME_CLASS_PYRAMID) == 0 && s->pyramids_count < GAME_PYRAMIDS_MAX) {
            /* It blocks as the box around its base turned by its yaw. */
            float c = fabsf(cosf(t.rotation.y)), sn = fabsf(sinf(t.rotation.y));
            float hx = 0.5f * (t.scale.x * c + t.scale.z * sn), hz = 0.5f * (t.scale.x * sn + t.scale.z * c);            s->pyramids[s->pyramids_count] = t;
            s->pyramid_rooms[s->pyramids_count] = in->room;
            ++s->pyramids_count;
            (void)kek_level_add_solid(&s->level, (KEK_AABB){{t.position.x - hx, t.position.y, t.position.z - hz},
                                                            {t.position.x + hx, t.position.y + t.scale.y,
                                                             t.position.z + hz}});
        }
    }
    s->debug = GAME_DEBUG_OFF;
    s->taken = 0;
    s->elapsed = 0.f;
    s->aim = -1.f;
    s->fps_frames = 0;
    s->fps_seconds = 0.f;
    s->fps = 0.f;
    s->off_things = 0;
    s->profile_shown = 0;
    memset(&s->profile_sum, 0, sizeof s->profile_sum);
    memset(&s->profile_window, 0, sizeof s->profile_window);
    s->profile_frames = 0;
}

static void game_main_exit_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    kek_mouse_set_captured(e, 0);
    kek_arena_release(e, s->mark);
    s->level.rooms_count = 0;
    s->instances_count = 0;
    /* The atlas went with the mark; the sprites that point at the set go too. */
    memset(&s->sprites, 0, sizeof s->sprites);
    memset(&s->sounds, 0, sizeof s->sounds);
    memset(&s->music, 0, sizeof s->music);
    memset(&s->enemies, 0, sizeof s->enemies);
    s->potions_count = 0;
    s->pyramid = KEK_MODEL_HANDLE_INVALID;
    s->mirror_model = KEK_MODEL_HANDLE_INVALID;
    s->mirror_frame = KEK_MODEL_HANDLE_INVALID;
    s->mirror_texture = KEK_TEXTURE_HANDLE_INVALID;
}

/* A potion is 0.5 wide and 0.75 high, standing on its position. */
static KEK_AABB game_potion_box_(const KEK_Sprite* p) {
    return kek_aabb_around((KEK_FVec3){p->position.x, p->position.y + 0.375f, p->position.z},
                           (KEK_FVec3){0.25f, 0.375f, 0.25f});
}

static KEK_AABB game_pickup_box_(const GAME_Pickup* p) {
    float h = GAME_PICKUP_SIZE * 0.5f;
    return kek_aabb_around(p->position, (KEK_FVec3){h, h, h});
}

static void game_main_profile_step_(GAME_MainScene* s, KEK_engine* e) {
    if (kek_key_pressed(e, KEK_SCANCODE_F5)) {
        s->profile_shown = !s->profile_shown;
    }
    if (kek_key_pressed(e, KEK_SCANCODE_F6)) {
        kek_profile_set_fine(e, !kek_profile_fine(e));
    }
    kek_profile_frame_add(&s->profile_sum, kek_profile_frame(e));
    if (++s->profile_frames == GAME_PROFILE_WINDOW) {
        s->profile_window = s->profile_sum;
        memset(&s->profile_sum, 0, sizeof s->profile_sum);
        s->profile_frames = 0;
    }
}

/* dt is milliseconds, already clamped by the engine. */
static void game_main_update_(KEK_scene* scene, KEK_engine* e, float dt) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    const float t = dt / 1000.f;
    KEK_RayHit hit;
    int in_menu;

    /* The mouse looks while playing and is a cursor in the menu: the platform
       captures it (hides it, confines it, reports motion only) when asked. The
       frame the menu closes is still "in the menu", so a click on Resume
       does not strike. */
    in_menu = game_menu_update(&s->menu, e);
    kek_mouse_set_captured(e, !s->menu.open);
    if (in_menu) {
        /* The menu holds the game still, and the music with it. */
        kek_music_pause(e->audio);
        game_main_profile_step_(s, e);
        return;
    }
    kek_music_resume(e->audio);

    game_player_update(&s->player, e, s->level.solids, s->level.solids_count, t);
    {
        KEK_camera cam = game_player_camera(&s->player);
        kek_audio_set_listener_camera(e->audio, &cam);
    }

    for (int i = 0; i < s->pickups_count; ++i) {
        GAME_Pickup* p = &s->pickups[i];
        if (!p->taken && kek_aabb_overlap(s->player.body, game_pickup_box_(p))) {
            p->taken = 1;
            ++s->taken;
            (void)kek_audio_play_bank(e->audio, &s->sounds, "pickup", 1.f, 0.f, 1.f);
        }
    }

    /* The potions glint; one the player touches is picked up, and its slot
       is empty, so nothing draws or steps it. */
    (void)kek_sprite_step(s->potions, (uint16_t)s->potions_count, t, 0, 0);
    for (int i = 0; i < s->potions_count; ++i) {
        KEK_Sprite* p = &s->potions[i];
        if (p->set && kek_aabb_overlap(s->player.body, game_potion_box_(p))) {
            p->set = 0;
            ++s->potions_taken;
            (void)kek_audio_play_bank(e->audio, &s->sounds, "potion", 1.f, 0.f, 1.f);
        }
    }

    if (kek_key_pressed(e, KEK_SCANCODE_F) || kek_mouse_pressed(e, KEK_MOUSE_LEFT)) {
        (void)kek_audio_play_bank(e->audio, &s->sounds, "swing", 1.f, 0.f, 1.f);
        (void)game_enemies_strike(&s->enemies, e, game_player_eye(&s->player), game_player_forward(&s->player));
    }
    game_enemies_update(&s->enemies, e, &s->level, game_player_feet(&s->player), t);

    if (kek_key_pressed(e, KEK_SCANCODE_F1) || kek_key_pressed(e, KEK_SCANCODE_F2)
        || kek_key_pressed(e, KEK_SCANCODE_F3)) {
        KEK_GraphicsSettings g = kek_get_graphics_settings(e);
        if (kek_key_pressed(e, KEK_SCANCODE_F1)) {
            g.lighting = (g.lighting == KEK_LIGHT_OFF)
                             ? (uint8_t)KEK_LIGHT_STATIC
                             : (uint8_t)KEK_LIGHT_OFF;
        }
        if (kek_key_pressed(e, KEK_SCANCODE_F2)) {
            g.fog = (g.fog == KEK_FOG_SETTING_OFF)
                        ? (uint8_t)KEK_FOG_SETTING_FULL
                        : (uint8_t)KEK_FOG_SETTING_OFF;
        }
        if (kek_key_pressed(e, KEK_SCANCODE_F3)) {
            g.sky = (uint8_t)(g.sky ? 0u : 1u);
        }
        kek_set_graphics_settings(e, &g);
    }
    if (kek_key_pressed(e, KEK_SCANCODE_F4)) {
        s->off_things = !s->off_things;
    }

    /* F5 the profiler's overlay; F6 times every triangle, its rows and its
       spans, two clock reads each. kek_update has just closed
       the frame before this one, so kek_profile_frame is a whole frame. */
    game_main_profile_step_(s, e);

    if (kek_key_pressed(e, KEK_SCANCODE_TAB)) {
        s->debug = (GAME_Debug)((s->debug + 1) % GAME_DEBUG_COUNT);
        s->level.see_all = s->debug == GAME_DEBUG_ALL_ROOMS;
    }

    s->aim = kek_ray_aabbs(s->level.solids, s->level.solids_count, game_player_eye(&s->player),
                           game_player_forward(&s->player), 50.f, &hit) ? hit.t : -1.f;
    s->elapsed += t;

    s->fps_frames += 1;
    s->fps_seconds += kek_frame_ms(e) / 1000.f;
    if (s->fps_seconds >= 0.5f) {
        s->fps = (float)s->fps_frames / s->fps_seconds;
        s->fps_frames = 0;
        s->fps_seconds = 0.f;
    }
}

/* Whether something in the room is worth drawing this frame. Outside every
   room (KEK_LEVEL_ROOM_NONE) it is: better drawn for nothing than lost. */
static int game_level_seen_(const KEK_Level* level, uint16_t room) {
    return room >= level->rooms_count || level->seen[room];
}

/* Tab's overlay: where each room seen through a portal can show, outlined in
   its own colour, and a line saying which rooms were drawn. */
static void game_debug_rooms_(const GAME_MainScene* s, KEK_engine* e) {
    static const uint8_t colors[] = {14, 10, 12, 11, 13, 9};
    const KEK_Level* level = &s->level;
    char line[96];
    int n;

    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        KEK_LevelRect q = level->rects[r];
        uint8_t c = colors[r % sizeof colors];
        int x0, y0, x1, y1;

        if (!level->seen[r] || r == level->camera_room) {
            continue;
        }
        x0 = q.x0 < 0 ? 0 : q.x0;
        y0 = q.y0 < 0 ? 0 : q.y0;
        x1 = (q.x1 > e->w ? e->w : q.x1) - 1;
        y1 = (q.y1 > e->h ? e->h : q.y1) - 1;
        kek_2d_line(e, (KEK_IVec2){x0, y0}, (KEK_IVec2){x1, y0}, c);
        kek_2d_line(e, (KEK_IVec2){x0, y1}, (KEK_IVec2){x1, y1}, c);
        kek_2d_line(e, (KEK_IVec2){x0, y0}, (KEK_IVec2){x0, y1}, c);
        kek_2d_line(e, (KEK_IVec2){x1, y0}, (KEK_IVec2){x1, y1}, c);
    }
    n = snprintf(line, sizeof line, "%sin room %d, drawn", level->see_all ? "all rooms; " : "",
                 level->camera_room == KEK_LEVEL_ROOM_NONE ? -1 : (int)level->camera_room);
    for (uint16_t r = 0; r < level->rooms_count && n > 0 && (size_t)n < sizeof line - 8; ++r) {
        if (level->seen[r]) {
            n += snprintf(line + n, sizeof line - (size_t)n, " %u", (unsigned)r);
        }
    }
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 14}, line, 14);
}

/* F5's overlay: the last GAME_PROFILE_WINDOW frames averaged, stage times in
   milliseconds and what the engine counted (kek_profile.h has what each
   means). "rest" is the render the engine's stages do not cover: the props,
   the game's own work. Each loop's line is spans, pixels it looked at and
   pixels it wrote; the difference is what depth threw away. */
#define GAME_PROFILE_LINES 24
#define GAME_PROFILE_LINE 56

static void game_profile_overlay_(const GAME_MainScene* s, KEK_engine* e) {
    char lines[GAME_PROFILE_LINES][GAME_PROFILE_LINE];
    const KEK_ProfileFrame* f = &s->profile_window;
    const KEK_ProfileCounters* c = &f->counters;
    const float n = (float)GAME_PROFILE_WINDOW;
    const int top = 24, step = 8;
    int count = 0, y;

    if (!kek_profile_enabled()) {
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "no profiler: build kek with KEK_PROFILE");
    } else {
        float rest = f->ms[KEK_PROFILE_RENDER] - f->ms[KEK_PROFILE_LEVEL_WALK] - f->ms[KEK_PROFILE_LEVEL_DRAW]
                     - f->ms[KEK_PROFILE_ENTITIES] - f->ms[KEK_PROFILE_SPRITES] - f->ms[KEK_PROFILE_SKY]
                     - f->ms[KEK_PROFILE_HUD];

        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "frame %.1f: update %.1f render %.1f present %.1f",
                       f->frame_ms / n, f->ms[KEK_PROFILE_UPDATE] / n, f->ms[KEK_PROFILE_RENDER] / n,
                       f->ms[KEK_PROFILE_PRESENT] / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "walk %.1f draw %.1f ents %.1f spr %.1f sky %.1f hud %.1f",
                       f->ms[KEK_PROFILE_LEVEL_WALK] / n, f->ms[KEK_PROFILE_LEVEL_DRAW] / n,
                       f->ms[KEK_PROFILE_ENTITIES] / n, f->ms[KEK_PROFILE_SPRITES] / n, f->ms[KEK_PROFILE_SKY] / n,
                       f->ms[KEK_PROFILE_HUD] / n);
        /* The fine stages nest (kek_profile.h): the parts are differences. */
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "rest %.1f models %.1f xform %.1f (F6 %s)",
                       rest / n,
                       (f->ms[KEK_PROFILE_LEVEL_DRAW] + f->ms[KEK_PROFILE_ENTITIES] - f->ms[KEK_PROFILE_TRANSFORM]
                        - f->ms[KEK_PROFILE_FACES]) / n,
                       f->ms[KEK_PROFILE_TRANSFORM] / n, kek_profile_fine(e) ? "on" : "off");
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "faces: cull %.1f clip %.1f tris %.1f",
                       (f->ms[KEK_PROFILE_FACES] - f->ms[KEK_PROFILE_CLIP] - f->ms[KEK_PROFILE_TRIANGLES]) / n,
                       f->ms[KEK_PROFILE_CLIP] / n, f->ms[KEK_PROFILE_TRIANGLES] / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "tris: setup %.1f edges %.1f spans %.1f",
                       (f->ms[KEK_PROFILE_TRIANGLES] - f->ms[KEK_PROFILE_RASTER]) / n,
                       (f->ms[KEK_PROFILE_RASTER] - f->ms[KEK_PROFILE_SPANS]) / n, f->ms[KEK_PROFILE_SPANS] / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "models %.0f culled %.0f verts %.0f faces %.0f",
                       c->models / n, c->models_culled / n, c->vertices / n, c->faces / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "faces: depth %.0f off %.0f back %.0f clip %.0f",
                       c->faces_out_of_depth / n, c->faces_off_screen / n, c->faces_back / n,
                       c->faces_clipped / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "tris %.0f: flat %.0f aff %.0f persp %.0f empty %.0f",
                       c->triangles / n, c->triangles_flat / n, c->triangles_affine / n,
                       c->triangles_perspective / n, c->triangles_empty / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "rows %.0f divides %.0f rooms %.0f portals %.0f/%.0f",
                       c->rows / n, c->divides / n, c->rooms_seen / n, c->portals_passed / n,
                       c->portals_tested / n);
        (void)snprintf(lines[count++], GAME_PROFILE_LINE, "%-16s %6s %7s %7s", "loop", "spans", "tested",
                       "written");
        for (int i = 0; i < KEK_PROFILE_LOOPS && count < GAME_PROFILE_LINES; ++i) {
            if (c->spans[i] > 0) {
                (void)snprintf(lines[count++], GAME_PROFILE_LINE, "%-16s %6.0f %7.0f %7.0f",
                               kek_profile_loop_name(i), c->spans[i] / n, c->pixels_tested[i] / n,
                               c->pixels_written[i] / n);
            }
        }
    }
    kek_2d_rect(e, (KEK_IVec2){0, top - 2}, (KEK_IVec2){e->w, top + count * step}, 0);
    y = top;
    for (int i = 0; i < count; ++i, y += step) {
        kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, y}, lines[i], i < 5 ? 14 : 15);
    }
}

static void game_render_world_(GAME_MainScene* s, KEK_engine* e, int draw_mirror) {
    KEK_model* cube = kek_model_get(e, kek_default_cube_model_handle(e));
    KEK_model* pyramid = kek_model_get(e, s->pyramid);
    KEK_light light;

    /* The rooms the portals let the camera see, and only those: after
       this, level.seen says which, for everything else in them. */
    kek_level_draw(e, &s->level);
    /* Props take the baked light and the fog of the room they are in,
       as the entity pass does for the grunts; the light set in enter()
       is what is left for a level without baked light. */
    light = e->light;
    if (s->off_things) {
        pyramid = 0;
        cube = 0;
    }
    for (int i = 0; pyramid && i < s->pyramids_count; ++i) {
        if (game_level_seen_(&s->level, s->pyramid_rooms[i])) {
            (void)kek_level_light_room(e, &s->level, s->pyramid_rooms[i]);
            (void)kek_level_fog_room(e, &s->level, s->pyramid_rooms[i]);
            kek_3d_draw_model(e, pyramid, s->pyramids[i]);
        }
    }
    for (int i = 0; cube && i < s->pickups_count; ++i) {
        const GAME_Pickup* p = &s->pickups[i];
        KEK_FVec3 at = p->position;
        if (p->taken || !game_level_seen_(&s->level, p->room)) {
            continue;
        }
        at.y += 0.1f * sinf(2.f * s->elapsed + (float)i);
        (void)kek_level_light_room(e, &s->level, p->room);
        (void)kek_level_fog_room(e, &s->level, p->room);
        kek_3d_draw_model(e, cube, (KEK_Transform3D){
            at, {0.3f, p->spin * s->elapsed, 0.f},
            {GAME_PICKUP_SIZE, GAME_PICKUP_SIZE, GAME_PICKUP_SIZE}});
    }
    if (draw_mirror) {
        KEK_model* mirror = kek_model_get(e, s->mirror_model);
        KEK_model* frame = kek_model_get(e, s->mirror_frame);
        /* The reflection already carries the scene's light and fog, so draw
           the mirror quad unlit and unfogged. */
        kek_3d_set_light(e, light.direction, 1.f);
        kek_3d_set_light_brightness(e, 1.f);
        kek_3d_set_fog(e, 0.f, 0.f);
        if (frame) {
            KEK_FVec3 frame_pos = GAME_MIRROR_POSITION;
            frame_pos.z -= 0.04f;
            kek_3d_draw_model(e, frame, (KEK_Transform3D){frame_pos, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
        }
        if (mirror) {
            kek_3d_draw_model(e, mirror, (KEK_Transform3D){GAME_MIRROR_POSITION, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
        }
    }
    e->light = light;
    if (!s->off_things) {
        game_enemies_draw(&s->enemies, e, &s->level);
        /* Sprites after the world and before the sky, which fills what
           is left; each in its room's light and fog. */
        kek_sprite_draw_level(e, s->potions, (uint16_t)s->potions_count, &s->level);
    }
    /* Last of the 3D: it fills only what nothing above drew, so it
       costs the sky that shows, and no background has to be cleared to
       a colour first. Where no room seen is open, in the hall facing
       away from the corridor, nothing is left for it, and the call and
       its scan of the depth buffer are skipped. A level that did not
       load draws nothing, so the sky is all there is. */
    if (kek_level_sky_seen(&s->level) || s->level.rooms_count == 0) {
        kek_3d_draw_sky(e, &s->sky);
    }
}

/* The frame arrives cleared to palette index 0 with an empty depth buffer.
   3D first, the sky into whatever the world left empty, then 2D on top: 2D
   does not test or write depth. */
static void game_main_render_(KEK_scene* scene, KEK_engine* e) {
    GAME_MainScene* s = (GAME_MainScene*)scene;
    KEK_camera camera = game_player_camera(&s->player);
    KEK_FVec3 feet = game_player_feet(&s->player);
    int cx = e->w / 2, cy = e->h / 2;
    int mirror_ready = 0;
    char hud[96];

    if (s->mirror_texture != KEK_TEXTURE_HANDLE_INVALID && s->mirror_model != KEK_MODEL_HANDLE_INVALID
        && game_mirror_visible_(s, &camera)
        && kek_target_bind(e, s->mirror_texture, KEK_TARGET_CLEAR_COLOR)) {
        KEK_camera reflected = camera;
        uint16_t saved_room = s->level.camera_room;
        KEK_FVec3 saved_at = s->level.camera_at;

        /* Place the reflected view just inside the hall in front of the
           mirror so portal culling starts from the hall and the south wall
           does not block the camera. */
        reflected.position.z = GAME_MIRROR_Z + 0.05f;
        reflected.rotation = game_player_rotation(3.14159265f - s->player.yaw, s->player.pitch);
        s->level.camera_room = GAME_ROOM_HALL;
        s->level.camera_at = reflected.position;
        if (kek_3d_begin_view(e, &reflected)) {
            game_render_world_(s, e, 0);
            mirror_ready = 1;
        }
        s->level.camera_room = saved_room;
        s->level.camera_at = saved_at;
        kek_target_restore(e);
    }

    if (kek_3d_begin_view(e, &camera)) {
        game_render_world_(s, e, mirror_ready);
    }

    /* The 2D from here on, for the profiler (kek_profile.h). */
    kek_profile_begin(e, KEK_PROFILE_HUD);

    /* A blow landed: the edges of the screen go red for a moment. */
    if (s->enemies.flash > 0.f) {
        kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, 4}, 4);
        kek_2d_rect(e, (KEK_IVec2){0, e->h - 4}, (KEK_IVec2){e->w, e->h}, 4);
        kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){4, e->h}, 4);
        kek_2d_rect(e, (KEK_IVec2){e->w - 4, 0}, (KEK_IVec2){e->w, e->h}, 4);
    }

    kek_2d_line(e, (KEK_IVec2){cx - 3, cy}, (KEK_IVec2){cx + 3, cy}, 15);
    kek_2d_line(e, (KEK_IVec2){cx, cy - 3}, (KEK_IVec2){cx, cy + 3}, 15);

    if (s->level_error != KEK_FILE_LEVEL_OK) {
        /* KEK_FileLevelError, and what it stopped at (kek_file_level.h). */
        (void)snprintf(hud, sizeof hud, GAME_LEVEL_FILE " not loaded: error %d at %u", (int)s->level_error,
                       (unsigned)s->level.error_index);
        kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 20}, hud, 12);
    }
    if (s->debug != GAME_DEBUG_OFF) {
        game_debug_rooms_(s, e);
    }
    (void)snprintf(hud, sizeof hud, "cubes %d/%d  potions %d  hits taken %d", s->taken, s->pickups_count,
                   s->potions_taken, s->enemies.hits);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 4}, hud, s->taken == s->pickups_count ? 14 : 15);
    (void)snprintf(hud, sizeof hud, "%4.1f fps", s->fps);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){e->w - 4 - 6 * 8, 4}, hud, 15);
    {
        KEK_GraphicsSettings g = kek_get_graphics_settings(e);
        if (g.lighting == KEK_LIGHT_OFF || g.fog != KEK_FOG_SETTING_FULL
            || !g.sky || !g.sprite_translucency || s->off_things) {
            int n = snprintf(hud, sizeof hud, "off:%s%s%s%s%s",
                             g.lighting == KEK_LIGHT_OFF ? " light" : "",
                             g.fog == KEK_FOG_SETTING_OFF ? " fog"
                                 : (g.fog == KEK_FOG_SETTING_COLOR ? " fog:col" : ""),
                             !g.sky ? " sky" : "",
                             !g.sprite_translucency ? " xluc" : "",
                             s->off_things ? " things" : "");
            if (n > 0) {
                kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){e->w - 4 - 6 * n, 14}, hud, 14);
            }
        }
    }
    (void)snprintf(hud, sizeof hud, "%.1f %.1f %.1f %s aim %.1f", feet.x, feet.y, feet.z,
                   s->player.on_ground ? "ground" : "air", s->aim);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, e->h - 12}, hud, 15);
    if (s->profile_shown) {
        game_profile_overlay_(s, e);
    }
    game_menu_render(&s->menu, e);
    kek_profile_end(e, KEK_PROFILE_HUD);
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
