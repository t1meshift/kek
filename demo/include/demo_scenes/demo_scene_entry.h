#ifndef DEMO_SCENES_DEMO_SCENE_ENTRY_H
#define DEMO_SCENES_DEMO_SCENE_ENTRY_H

#include "kek_model.h"
#include <kek.h>
#include <kek_anim.h>
#include <kek_keyboard.h>
#include <kek_3d.h>
#include <kek_asset.h>

typedef struct DEMO_EntryScene {
    KEK_scene base;
    KEK_camera camera;
    float camera_yaw;
    float camera_pitch;
    /* Taken in enter, released to in exit: everything the scene loads lives
       above it, textures loaded by name included, which nothing destroys
       by handle. */
    KEK_ArenaMark mark;
    KEK_ModelHandle model;
    KEK_TextureHandle texture;
    KEK_ModelHandle floor_model;
    KEK_ModelHandle mirror_model;
    KEK_ModelHandle mirror_frame_model;
    KEK_TextureHandle mirror_texture;
    /* The grunt from demo/art/grunt.blend: an animated model and what it is
       playing. Keys 1, 2, 3: walk, attack, death. */
    KEK_ModelHandle grunt;
    /* demo/art/club.blend, in the grunt's right hand (its tag hand_r). */
    KEK_ModelHandle club;
    KEK_AnimState grunt_anim;
    /* assets/sky_*.kif, from scripts/make_sky.py, the template's own. */
    KEK_Sky sky;
    char grunt_event[KEK_MODEL_CLIP_NAME];
    float grunt_event_time; /* seconds the last event stays on the HUD */
    float elapsed; /* seconds since the scene was entered */
    /* Frames per second, counted over the last half second or so. */
    int fps_frames;
    float fps_seconds;
    float fps;
} DEMO_EntryScene;

DEMO_EntryScene DEMO_EntryScene_init(void);

void DEMO_EntryScene_enter(KEK_scene* scene, KEK_engine* e);
void DEMO_EntryScene_exit(KEK_scene* scene, KEK_engine* e);
void DEMO_EntryScene_update(KEK_scene* scene, KEK_engine* e, float dt);
void DEMO_EntryScene_render(KEK_scene* scene, KEK_engine* e);

#endif //  DEMO_SCENES_DEMO_SCENE_ENTRY_H
