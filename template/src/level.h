#ifndef GAME_LEVEL_H
#define GAME_LEVEL_H

#include <stdint.h>
#include <kek.h>
#include <kek_brush.h>
#include <kek_collide.h>
#include <kek_model.h>

/* A level is rooms made of brushes: solid boxes that are both what is drawn
   and what is collided with. Each room becomes two models, its textured
   walls and its flat-coloured floors and ceilings, so a room out of view is
   dropped as a whole. The data is in level.c; there is no level file format
   yet, so a level is C. */

#define GAME_LEVEL_MAX_MODELS 32
/* Every brush of every room, plus whatever solid props the scene adds. */
#define GAME_LEVEL_MAX_SOLIDS 256

typedef struct GAME_Level {
    KEK_ModelHandle models[GAME_LEVEL_MAX_MODELS];
    int models_count;
    KEK_AABB solids[GAME_LEVEL_MAX_SOLIDS];
    uint32_t solids_count;
    KEK_FVec3 spawn; /* where the player's feet start */
    float spawn_yaw;
} GAME_Level;

/* Builds the level's models in the engine's arena and fills solids. Returns
   0 when a model could not be built: the arena or the handle table is full. */
int game_level_build(GAME_Level* level, KEK_engine* e);

/* Adds a solid box, for props that block. Returns 0 when solids is full. */
int game_level_add_solid(GAME_Level* level, KEK_AABB box);

/* Draws every room. Needs a view begun; sets the warp mode to REPEAT for the
   walls and puts it back. */
void game_level_draw(const GAME_Level* level, KEK_engine* e);

#endif // GAME_LEVEL_H
