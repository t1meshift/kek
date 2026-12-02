#ifndef GAME_LEVEL_H
#define GAME_LEVEL_H

/* What the game and the level exporter agree on. The level is
   assets/level.klf, written at build time by game_level_export from
   level.c, and loaded by the game with kek_file_level_load: rooms of
   brushes, solid boxes that are both what is drawn and what is collided
   with, joined by portals at the doorways, plus the instances, the things
   placed in it. To change the level, change level.c and build. */

#define GAME_LEVEL_FILE "level.klf"

/* Rooms, in the order level.c lists them. */
#define GAME_ROOM_HALL 0u
#define GAME_ROOM_CORRIDOR 1u
#define GAME_ROOM_SECOND 2u

/* Portals, likewise: the doorway from the hall into the corridor and the one
   from the corridor into the second room. */
#define GAME_PORTAL_HALL 0u
#define GAME_PORTAL_SECOND 1u

/* Instance classes: what the game makes of an instance with that name.
   Anything else in the file is ignored, so a level can carry things a
   newer game knows and an older one does not. */

/* A grunt (enemy.c). Its model is the grunt; it stands at its position and
   patrols to the point params[0], params[1] (x and z, in quarters of a unit,
   on the grid level.c keeps to) and back, facing the way it walks. */
#define GAME_CLASS_GRUNT "grunt"
/* A spinning cube to pick up, GAME_PICKUP_SIZE across. No model: it is the
   engine's default cube. */
#define GAME_CLASS_PICKUP "pickup"
/* A potion to pick up: a sprite (kek_sprite.h) from sprites.ksf standing on
   the floor at the instance's position, gone when the player touches it. No
   model. */
#define GAME_CLASS_POTION "potion"
/* The square pyramid game.c makes, at the instance's transform, solid as
   the box around it. No model: it is built in code. */
#define GAME_CLASS_PYRAMID "pyramid"

/* Instance params are integers; a coordinate in one is in steps of the
   level's grid, this many to a unit. */
#define GAME_LEVEL_STEPS_PER_UNIT 4

#endif // GAME_LEVEL_H
