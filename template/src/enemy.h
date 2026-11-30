#ifndef GAME_ENEMY_H
#define GAME_ENEMY_H

#include <stdint.h>
#include <kek.h>
#include <kek_collide.h>
#include <kek_entity.h>
#include <kek_level.h>

/* Enemies: grunts with a club, through the engine's entity pass. The engine
   keeps what is drawn — model, transform, clip, what hangs on which tag — in
   `entities`; what an enemy is doing is the game's, in `enemies` at the same
   index. Both are fixed arrays: no allocation, a dead enemy keeps its slot.

   A grunt patrols between two points until it sees the player, walks up to
   them and swings; the swing's "hit" event lands the blow, its "step" events
   kick up dust. F strikes the grunt in front of the player, which plays its
   death and stays down. */

#define GAME_ENEMIES_MAX 4
#define GAME_PUFFS_MAX 8

typedef enum GAME_EnemyState {
    GAME_ENEMY_PATROL,
    GAME_ENEMY_CHASE,
    GAME_ENEMY_ATTACK,
    GAME_ENEMY_DEAD
} GAME_EnemyState;

typedef struct GAME_Enemy {
    GAME_EnemyState state;
    KEK_FVec3 from, to;   /* the patrol, feet positions */
    int heading_to;       /* walking towards `to` rather than `from` */
} GAME_Enemy;

/* Dust where a foot came down: a small box that shrinks away. */
typedef struct GAME_Puff {
    KEK_FVec3 at;
    float age;            /* seconds; past GAME_PUFF_LIFE it is gone */
} GAME_Puff;

typedef struct GAME_Enemies {
    KEK_ModelHandle club, puff;
    KEK_Entity entities[GAME_ENEMIES_MAX];
    GAME_Enemy enemies[GAME_ENEMIES_MAX];
    GAME_Puff puffs[GAME_PUFFS_MAX];
    int next_puff;
    int hits;             /* blows that landed on the player */
    float flash;          /* seconds left of the red border after a blow */
} GAME_Enemies;

/* Loads the club from assets/ and makes the dust. Returns 0 if the club is
   missing; spawning then does nothing, and the game runs on without
   enemies. Every slot starts empty. */
int game_enemies_load(GAME_Enemies* g, KEK_engine* e);

/* A grunt, the model `grunt` (the level's instance has it loaded), standing
   at `from`, patrolling to `to` and back. Returns 0 when there is no slot,
   no grunt model or no club. */
int game_enemies_spawn(GAME_Enemies* g, KEK_engine* e, KEK_ModelHandle grunt, KEK_FVec3 from, KEK_FVec3 to);

/* One update: decisions, movement through the level's solids, the room each
   grunt is in, clips and their events. t is seconds. */
void game_enemies_update(GAME_Enemies* g, KEK_engine* e, const KEK_Level* level, KEK_FVec3 player_feet,
                         float t);

/* The player's blow from eye along forward: the nearest living grunt within
   reach and in front dies. Returns 1 if one did. */
int game_enemies_strike(GAME_Enemies* g, KEK_engine* e, KEK_FVec3 eye, KEK_FVec3 forward);

/* Grunts and their clubs in the rooms the level saw this frame, and dust.
   Needs a view begun and kek_level_draw (or kek_level_see) done. */
void game_enemies_draw(const GAME_Enemies* g, KEK_engine* e, const KEK_Level* level);

#endif // GAME_ENEMY_H
