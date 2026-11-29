/*
The level: a hall, a corridor with stairs up, and a second room with pillars,
a box to step onto and a platform to jump onto. Y is up, a unit is about a
metre, the player is 1.6 tall and steps up 0.35.

Every room is two lists of brushes: walls, drawn with a texture mapped in
world space, and plain brushes (floors, ceilings, stairs, platforms) drawn in
their own palette colour. To change the level, change the boxes; collision
follows by itself.
*/
#include <kek_texture.h>
#include <kek_3d.h>
#include "level.h"

/* A brush from its two corners, its colour and the sides to build. */
#define BRUSH(x0, y0, z0, x1, y1, z1, color, sides) \
    {{{(x0), (y0), (z0)}, {(x1), (y1), (z1)}}, (color), (sides)}

#define WALL(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 7, 0)
/* Floors and ceilings are only ever seen from one side. */
#define FLOOR(x0, y0, z0, x1, y1, z1, color) BRUSH(x0, y0, z0, x1, y1, z1, color, KEK_BRUSH_POS_Y)
#define CEILING(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 8, KEK_BRUSH_NEG_Y)

#define GAME_WALL_REPEAT 2.f /* world units per repeat of the wall texture */

typedef struct GAME_RoomDef {
    const KEK_Brush* walls;
    uint16_t walls_count;
    const KEK_Brush* plain;
    uint16_t plain_count;
} GAME_RoomDef;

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

/* The corridor: 2 wide, north from the hall, four steps of 0.25 up to the
   level of the second room. */
static const KEK_Brush CORRIDOR_WALLS[] = {
    WALL(-1.5f, 0.f, 6.5f, -1.f, 4.f, 13.5f),
    WALL(1.f, 0.f, 6.5f, 1.5f, 4.f, 13.5f),
};
/* Its floors run under both doorways: the wall slabs leave a gap there. */
static const KEK_Brush CORRIDOR_PLAIN[] = {
    FLOOR(-1.f, -0.5f, 6.f, 1.f, 0.f, 10.f, 24),
    BRUSH(-1.f, -0.5f, 10.f, 1.f, 0.25f, 10.5f, 7, 0),
    BRUSH(-1.f, -0.5f, 10.5f, 1.f, 0.5f, 11.f, 7, 0),
    BRUSH(-1.f, -0.5f, 11.f, 1.f, 0.75f, 11.5f, 7, 0),
    BRUSH(-1.f, -0.5f, 11.5f, 1.f, 1.f, 12.f, 7, 0),
    FLOOR(-1.f, 0.5f, 12.f, 1.f, 1.f, 14.f, 24),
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

#define COUNT(a) (uint16_t)(sizeof(a) / sizeof((a)[0]))

static const GAME_RoomDef GAME_ROOMS[] = {
    {HALL_WALLS, COUNT(HALL_WALLS), HALL_PLAIN, COUNT(HALL_PLAIN)},
    {CORRIDOR_WALLS, COUNT(CORRIDOR_WALLS), CORRIDOR_PLAIN, COUNT(CORRIDOR_PLAIN)},
    {ROOM_WALLS, COUNT(ROOM_WALLS), ROOM_PLAIN, COUNT(ROOM_PLAIN)},
};

int game_level_add_solid(GAME_Level* level, KEK_AABB box) {
    if (level->solids_count >= GAME_LEVEL_MAX_SOLIDS) {
        return 0;
    }
    level->solids[level->solids_count++] = box;
    return 1;
}

static int game_level_add_model_(GAME_Level* level, KEK_ModelHandle model) {
    if (model == KEK_MODEL_HANDLE_INVALID || level->models_count >= GAME_LEVEL_MAX_MODELS) {
        return 0;
    }
    level->models[level->models_count++] = model;
    return 1;
}

static int game_level_add_brushes_(GAME_Level* level, KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                   KEK_TextureHandle texture) {
    if (!count) {
        return 1;
    }
    if (!game_level_add_model_(level, kek_brush_model(e, brushes, count, texture, GAME_WALL_REPEAT))) {
        return 0;
    }
    for (uint16_t i = 0; i < count; ++i) {
        if (!game_level_add_solid(level, brushes[i].box)) {
            return 0;
        }
    }
    return 1;
}

int game_level_build(GAME_Level* level, KEK_engine* e) {
    KEK_TextureHandle walls = kek_default_texture_handle(e);

    level->models_count = 0;
    level->solids_count = 0;
    level->spawn = (KEK_FVec3){0.f, 0.f, -4.f};
    level->spawn_yaw = 0.f;

    for (int r = 0; r < (int)(sizeof GAME_ROOMS / sizeof GAME_ROOMS[0]); ++r) {
        const GAME_RoomDef* room = &GAME_ROOMS[r];
        if (!game_level_add_brushes_(level, e, room->walls, room->walls_count, walls)
            || !game_level_add_brushes_(level, e, room->plain, room->plain_count, KEK_TEXTURE_HANDLE_INVALID)) {
            return 0;
        }
    }
    return 1;
}

void game_level_draw(const GAME_Level* level, KEK_engine* e) {
    static const KEK_Transform3D identity = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    KEK_TextureWarpMode warp = kek_texture_get_warp_mode(e);

    kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT);
    for (int i = 0; i < level->models_count; ++i) {
        KEK_model* m = kek_model_get(e, level->models[i]);
        if (m) {
            kek_3d_draw_model(e, m, identity);
        }
    }
    kek_texture_set_warp_mode(e, warp);
}
