#ifndef GAME_LEVEL_H
#define GAME_LEVEL_H

#include <kek.h>
#include <kek_level.h>

/* The level: rooms of brushes, solid boxes that are both what is drawn and
   what is collided with, joined by portals at the doorways. The engine's
   kek_level builds it, draws only the rooms the camera can see through the
   portals, and keeps the boxes in level->solids for collision. The data is
   in level.c; there is no level file format yet, so a level is C. */

/* Rooms, in the order level.c lists them. */
#define GAME_ROOM_HALL 0u
#define GAME_ROOM_CORRIDOR 1u
#define GAME_ROOM_SECOND 2u

/* Portals, likewise: the doorway from the hall into the corridor and the one
   from the corridor into the second room. */
#define GAME_PORTAL_HALL 0u
#define GAME_PORTAL_SECOND 1u

/* Builds the level's models in the engine's arena and fills its solids.
   KEK_LEVEL_OK, or why not: a room that does not fit the arena or the
   handle table is KEK_LEVEL_NO_MEMORY, a portal off its rooms' volumes
   KEK_LEVEL_BAD_PORTAL, and level->error_index says which. */
KEK_LevelError game_level_build(KEK_Level* level, KEK_engine* e);

#endif // GAME_LEVEL_H
