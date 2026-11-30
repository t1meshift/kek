/*
The level: a hall, a corridor with stairs up, and a second room with pillars,
a box to step onto and a platform to jump onto. Y is up, a unit is about a
metre, the player is 1.6 tall and steps up 0.35.

Every room is lists of brushes, each list one model: walls, drawn with a
texture mapped in world space, and plain brushes (floors, ceilings, stairs,
platforms) drawn in their own palette colour. Then its volume, the boxes of
air it is made of, which say what room the camera and everything else is in.
Rooms meet at portals, the doorways, which is all the engine looks through
when it decides what to draw. To change the level, change the boxes;
collision follows by itself.

A doorway is a tunnel as long as its wall is thick. The tunnel belongs to the
room whose wall it is: in its volume as a box of its own, and its floor in a
list of its own, cut from the corridor's floor that runs under it. The portal
is at the tunnel's corridor end and as large as the corridor's opening, so
nothing of one room is seen from the other except through it (kek_level.h
has the rule).
*/
#include <kek_texture.h>
#include "level.h"

/* A brush from its two corners, its colour and the sides to build. */
#define BRUSH(x0, y0, z0, x1, y1, z1, color, sides) \
    {{{(x0), (y0), (z0)}, {(x1), (y1), (z1)}}, (color), (sides)}

#define WALL(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 7, 0)
/* Floors and ceilings are only ever seen from one side. */
#define FLOOR(x0, y0, z0, x1, y1, z1, color) BRUSH(x0, y0, z0, x1, y1, z1, color, KEK_BRUSH_POS_Y)
#define CEILING(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 8, KEK_BRUSH_NEG_Y)
#define BOX(x0, y0, z0, x1, y1, z1) {{(x0), (y0), (z0)}, {(x1), (y1), (z1)}}

#define GAME_WALL_REPEAT 2.f /* world units per repeat of the wall texture */

#define COUNT(a) (uint16_t)(sizeof(a) / sizeof((a)[0]))

/* The hall: 12 x 12, 4 high, a doorway in the north (+z) wall. */
static const KEK_Brush HALL_WALLS[] = {
    WALL(-6.5f, 0.f, -6.5f, -6.f, 4.f, 6.5f),
    WALL(6.f, 0.f, -6.5f, 6.5f, 4.f, 6.5f),
    WALL(-6.f, 0.f, -6.5f, 6.f, 4.f, -6.f),
    WALL(-6.f, 0.f, 6.f, -1.f, 4.f, 6.5f),
    WALL(1.f, 0.f, 6.f, 6.f, 4.f, 6.5f),
    WALL(-1.f, 2.5f, 6.f, 1.f, 4.f, 6.5f),
};
static const KEK_Brush HALL_PLAIN[] = {
    FLOOR(-6.f, -0.5f, -6.f, 6.f, 0.f, 6.f, 6),
    CEILING(-6.f, 4.f, -6.f, 6.f, 4.5f, 6.f),
};
/* The floor of the doorway to the corridor, which is the hall's, coloured
   as the corridor's floor it continues. */
static const KEK_Brush HALL_DOORWAY[] = {
    FLOOR(-1.f, -0.5f, 6.f, 1.f, 0.f, 6.5f, 24),
};

/* The corridor: 2 wide, north from the hall, four steps of 0.25 up to the
   level of the second room. */
static const KEK_Brush CORRIDOR_WALLS[] = {
    WALL(-1.5f, 0.f, 6.5f, -1.f, 4.f, 13.5f),
    WALL(1.f, 0.f, 6.5f, 1.5f, 4.f, 13.5f),
};
static const KEK_Brush CORRIDOR_PLAIN[] = {
    FLOOR(-1.f, -0.5f, 6.5f, 1.f, 0.f, 10.f, 24),
    BRUSH(-1.f, -0.5f, 10.f, 1.f, 0.25f, 10.5f, 7, 0),
    BRUSH(-1.f, -0.5f, 10.5f, 1.f, 0.5f, 11.f, 7, 0),
    BRUSH(-1.f, -0.5f, 11.f, 1.f, 0.75f, 11.5f, 7, 0),
    BRUSH(-1.f, -0.5f, 11.5f, 1.f, 1.f, 12.f, 7, 0),
    FLOOR(-1.f, 0.5f, 12.f, 1.f, 1.f, 13.5f, 24),
    CEILING(-1.f, 3.5f, 6.5f, 1.f, 4.f, 13.5f),
};

/* The second room: 16 x 12, floor at 1, 6 high. */
static const KEK_Brush ROOM_WALLS[] = {
    WALL(-8.5f, 0.5f, 13.5f, -1.f, 7.f, 14.f),
    WALL(1.f, 0.5f, 13.5f, 8.5f, 7.f, 14.f),
    WALL(-1.f, 3.5f, 13.5f, 1.f, 7.f, 14.f),
    WALL(-8.5f, 0.5f, 26.f, 8.5f, 7.f, 26.5f),
    WALL(-8.5f, 0.5f, 14.f, -8.f, 7.f, 26.f),
    WALL(8.f, 0.5f, 14.f, 8.5f, 7.f, 26.f),
    WALL(-4.f, 1.f, 17.f, -3.f, 7.f, 18.f),
    WALL(-4.f, 1.f, 22.f, -3.f, 7.f, 23.f),
};
static const KEK_Brush ROOM_PLAIN[] = {
    FLOOR(-8.f, 0.5f, 14.f, 8.f, 1.f, 26.f, 2),
    CEILING(-8.f, 7.f, 14.f, 8.f, 7.5f, 26.f),
    /* Low enough to step onto. */
    BRUSH(-1.f, 1.f, 19.f, 0.f, 1.3f, 20.f, 7, 0),
    /* Too high to step onto, low enough to jump onto. */
    BRUSH(3.f, 1.f, 20.f, 7.f, 1.9f, 25.f, 42, 0),
};
static const KEK_Brush ROOM_DOORWAY[] = {
    FLOOR(-1.f, 0.5f, 13.5f, 1.f, 1.f, 14.f, 24),
};

/* Rooms in the order of GAME_ROOM_*: walls, plain brushes, the doorway's
   floor, then the volume. The wall texture is filled in at build. */
static const KEK_LevelRoomDesc GAME_ROOMS[] = {
    {{{HALL_WALLS, COUNT(HALL_WALLS), KEK_TEXTURE_HANDLE_INVALID, GAME_WALL_REPEAT},
      {HALL_PLAIN, COUNT(HALL_PLAIN), KEK_TEXTURE_HANDLE_INVALID, 0.f},
      {HALL_DOORWAY, COUNT(HALL_DOORWAY), KEK_TEXTURE_HANDLE_INVALID, 0.f}},
     /* The hall, and the doorway north out of it, as high as the corridor
        it opens onto: the lintel's face the corridor sees is in the
        portal. */
     {BOX(-6.f, 0.f, -6.f, 6.f, 4.f, 6.f), BOX(-1.f, 0.f, 6.f, 1.f, 3.5f, 6.5f)}, 2},
    {{{CORRIDOR_WALLS, COUNT(CORRIDOR_WALLS), KEK_TEXTURE_HANDLE_INVALID, GAME_WALL_REPEAT},
      {CORRIDOR_PLAIN, COUNT(CORRIDOR_PLAIN), KEK_TEXTURE_HANDLE_INVALID, 0.f}},
     {BOX(-1.f, 0.f, 6.5f, 1.f, 3.5f, 13.5f)}, 1},
    {{{ROOM_WALLS, COUNT(ROOM_WALLS), KEK_TEXTURE_HANDLE_INVALID, GAME_WALL_REPEAT},
      {ROOM_PLAIN, COUNT(ROOM_PLAIN), KEK_TEXTURE_HANDLE_INVALID, 0.f},
      {ROOM_DOORWAY, COUNT(ROOM_DOORWAY), KEK_TEXTURE_HANDLE_INVALID, 0.f}},
     /* The room, and the doorway south out of it. */
     {BOX(-8.f, 1.f, 14.f, 8.f, 7.f, 26.f), BOX(-1.f, 1.f, 13.5f, 1.f, 3.5f, 14.f)}, 2},
};

/* At the corridor's two ends, where its volume meets the doorways', each the
   corridor's whole opening. */
static const KEK_LevelPortalDesc GAME_PORTALS[] = {
    {BOX(-1.f, 0.f, 6.5f, 1.f, 3.5f, 6.5f), {GAME_ROOM_HALL, GAME_ROOM_CORRIDOR}, 0},
    {BOX(-1.f, 1.f, 13.5f, 1.f, 3.5f, 13.5f), {GAME_ROOM_CORRIDOR, GAME_ROOM_SECOND}, 0},
};

KEK_LevelError game_level_build(KEK_Level* level, KEK_engine* e) {
    KEK_LevelRoomDesc rooms[COUNT(GAME_ROOMS)];
    KEK_LevelDesc desc;

    /* The walls' texture is a handle, known only once the engine is up. */
    for (uint16_t r = 0; r < COUNT(GAME_ROOMS); ++r) {
        rooms[r] = GAME_ROOMS[r];
        rooms[r].models[0].texture = kek_default_texture_handle(e);
    }
    desc.rooms = rooms;
    desc.rooms_count = COUNT(GAME_ROOMS);
    desc.portals = GAME_PORTALS;
    desc.portals_count = COUNT(GAME_PORTALS);
    desc.spawn = (KEK_FVec3){0.f, 0.f, -4.f};
    desc.spawn_yaw = 0.f;
    return kek_level_build(e, level, &desc);
}
