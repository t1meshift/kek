#ifndef GAME_PLAYER_H
#define GAME_PLAYER_H

#include <stdint.h>
#include <kek.h>
#include <kek_collide.h>

/* A first-person player: a box that walks, falls, jumps and climbs steps
   through the level's solids, and a camera at its eyes. Kept apart from the
   scene so a scene only says where the player is and what is solid.

   Controls: W/A/S/D walk, Shift runs, Space jumps, arrows look. */

typedef struct GAME_Player {
    KEK_AABB body;      /* feet at body.min.y */
    KEK_FVec3 velocity; /* units a second; only y carries over between frames */
    float yaw;          /* radians, 0 looks down +z, positive turns left */
    float pitch;        /* radians, positive looks up */
    int on_ground;
    unsigned last_move; /* KEK_MOVE_* flags from the last update */
} GAME_Player;

void game_player_spawn(GAME_Player* p, KEK_FVec3 feet, float yaw);

/* Reads the keyboard, moves through count solids. dt is seconds. */
void game_player_update(GAME_Player* p, const KEK_engine* e, const KEK_AABB* solids, uint32_t count, float dt);

KEK_FVec3 game_player_feet(const GAME_Player* p);
KEK_FVec3 game_player_eye(const GAME_Player* p);
/* Unit vector the camera looks along. */
KEK_FVec3 game_player_forward(const GAME_Player* p);
/* Yaw-then-local-pitch angles in the engine's X, Y, Z Euler order. */
KEK_FVec3 game_player_rotation(float yaw, float pitch);
KEK_camera game_player_camera(const GAME_Player* p);

#endif // GAME_PLAYER_H
