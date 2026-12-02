/*
The level, and the program that writes it: game_level_export, run by the
build, writes everything below to assets/level.klf, which the game loads.
Edit this file and build; the game picks the new level up without being
rebuilt itself.

    game_level_export <path/to/level.klf>

A hall, a corridor with stairs up, and a second room open to the sky, with
pillars, a box to step onto and a platform to jump onto. Y is up, a unit is about a metre, the
player is 1.6 tall and steps up 0.35.

Every room is lists of brushes, each list one model: walls, drawn with a
texture mapped in world space, and plain brushes (floors, ceilings, stairs,
platforms) drawn in their own palette colour. Then its volume, the boxes of
air it is made of, which say what room the camera and everything else is in.
Last, whether it is open to the sky: a room without a ceiling, whose fog
dissolves into the sky rather than fading to the fog colour. Rooms meet at portals, the doorways, which is all the engine looks through
when it decides what to draw. To change the level, change the boxes;
collision follows by itself.

A doorway is a tunnel as long as its wall is thick. The tunnel belongs to the
room whose wall it is: in its volume as a box of its own, and its floor in a
list of its own, cut from the corridor's floor that runs under it. The portal
is at the tunnel's corridor end and as large as the corridor's opening, so
nothing of one room is seen from the other except through it (kek_level.h
has the rule).

Then the instances: whatever the game places in the level, by class name
(level.h says what each class means to the game), with a model from the
file's table of paths or none, a transform, the room it is in and two
integers for the game.

Textures and models are named by path, as the asset provider resolves them:
the file stores paths, not handles, and the loader loads each once.
*/
#include <stdio.h>
#include <string.h>
#include <kek_file_level.h>
#include "level.h"
#include "platform_assets_fs.h"

/* A brush from its two corners, its colour and the sides to build. */
#define BRUSH(x0, y0, z0, x1, y1, z1, color, sides) \
    {{{(x0), (y0), (z0)}, {(x1), (y1), (z1)}}, (color), (sides)}

#define WALL(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 7, 0)
/* Floors and ceilings are only ever seen from one side. */
#define FLOOR(x0, y0, z0, x1, y1, z1, color) BRUSH(x0, y0, z0, x1, y1, z1, color, KEK_BRUSH_POS_Y)
#define CEILING(x0, y0, z0, x1, y1, z1) BRUSH(x0, y0, z0, x1, y1, z1, 8, KEK_BRUSH_NEG_Y)
#define BOX(x0, y0, z0, x1, y1, z1) {{(x0), (y0), (z0)}, {(x1), (y1), (z1)}}

#define GAME_WALL_REPEAT 2.f /* world units per repeat of the wall texture */
#define GAME_PI 3.14159265f

#define COUNT(a) (uint16_t)(sizeof(a) / sizeof((a)[0]))

/* The tables of paths, and indices into them. */
static const char* const GAME_TEXTURES[] = {"wall.kif"};
#define TEXTURE_WALL 0u
#define NO_TEXTURE KEK_FILE_LEVEL_NONE
static const char* const GAME_MODELS[] = {"grunt.kmf"};
#define MODEL_GRUNT 0u
#define NO_MODEL KEK_FILE_LEVEL_NONE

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

/* The second room: 16 x 12, floor at 1, walls 6 high and no ceiling, open
   to the sky. Nothing covers the pixels above its walls, so the sky fills
   them (kek_3d_draw_sky in game.c). Its walls are the tallest thing around:
   from inside, nothing of the level stands above them to be seen over the
   top, which only a portal would show. */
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
    /* Low enough to step onto. */
    BRUSH(-1.f, 1.f, 19.f, 0.f, 1.3f, 20.f, 7, 0),
    /* Too high to step onto, low enough to jump onto. */
    BRUSH(3.f, 1.f, 20.f, 7.f, 1.9f, 25.f, 42, 0),
};
static const KEK_Brush ROOM_DOORWAY[] = {
    FLOOR(-1.f, 0.5f, 13.5f, 1.f, 1.f, 14.f, 24),
};

/* Rooms in the order of GAME_ROOM_*: walls, plain brushes, the doorway's
   floor, then the volume and its count, then 1 for open to the sky or 0
   for a roof. A group is brushes, a count, a texture from GAME_TEXTURES or
   NO_TEXTURE, and the texture's repeat. */
static const KEK_FileLevelRoom GAME_ROOMS[] = {
    {{{HALL_WALLS, COUNT(HALL_WALLS), TEXTURE_WALL, GAME_WALL_REPEAT},
      {HALL_PLAIN, COUNT(HALL_PLAIN), NO_TEXTURE, 0.f},
      {HALL_DOORWAY, COUNT(HALL_DOORWAY), NO_TEXTURE, 0.f}},
     /* The hall, and the doorway north out of it, as high as the corridor
        it opens onto: the lintel's face the corridor sees is in the
        portal. */
     {BOX(-6.f, 0.f, -6.f, 6.f, 4.f, 6.f), BOX(-1.f, 0.f, 6.f, 1.f, 3.5f, 6.5f)}, 2, 0},
    {{{CORRIDOR_WALLS, COUNT(CORRIDOR_WALLS), TEXTURE_WALL, GAME_WALL_REPEAT},
      {CORRIDOR_PLAIN, COUNT(CORRIDOR_PLAIN), NO_TEXTURE, 0.f}},
     {BOX(-1.f, 0.f, 6.5f, 1.f, 3.5f, 13.5f)}, 1, 0},
    {{{ROOM_WALLS, COUNT(ROOM_WALLS), TEXTURE_WALL, GAME_WALL_REPEAT},
      {ROOM_PLAIN, COUNT(ROOM_PLAIN), NO_TEXTURE, 0.f},
      {ROOM_DOORWAY, COUNT(ROOM_DOORWAY), NO_TEXTURE, 0.f}},
     /* The room, and the doorway south out of it. */
     {BOX(-8.f, 1.f, 14.f, 8.f, 7.f, 26.f), BOX(-1.f, 1.f, 13.5f, 1.f, 3.5f, 14.f)}, 2,
     /* Open to the sky: no ceiling, so its fog dissolves into the sky and
        the sky is drawn whenever it is seen. */
     1},
};

/* At the corridor's two ends, where its volume meets the doorways', each the
   corridor's whole opening. */
static const KEK_LevelPortalDesc GAME_PORTALS[] = {
    {BOX(-1.f, 0.f, 6.5f, 1.f, 3.5f, 6.5f), {GAME_ROOM_HALL, GAME_ROOM_CORRIDOR}, 0},
    {BOX(-1.f, 1.f, 13.5f, 1.f, 3.5f, 13.5f), {GAME_ROOM_CORRIDOR, GAME_ROOM_SECOND}, 0},
};

/* The lights, baked into the level when it is written: a brightness per
   vertex, shadows included, which costs nothing to draw however many there
   are. A light is a position, a brightness (1 lights a wall it faces from
   close by fully) and a radius it fades to nothing over. Keep them in the
   air, clear of every brush by a quarter. Models in a room (grunts,
   pickups) take a light the bake works out for the room from these.
   GAME_AMBIENT is what a corner no light reaches gets, 0 being the darkest
   shade the palette has. */
#define GAME_AMBIENT 0.08f
static const KEK_LevelLight GAME_LIGHTS[] = {
    /* The hall: off to one side, so it falls away across the floor. */
    {{-2.5f, 3.f, -2.5f}, 1.5f, 11.f},
    /* Halfway up the corridor's stairs. */
    {{0.f, 3.f, 10.5f}, 1.f, 6.f},
    /* The second room: low and east of its pillars, which throw their
       shadows across the floor onto the west wall. */
    {{0.5f, 3.5f, 20.f}, 1.6f, 13.f},
};

/* What the bake makes, written into the file with the level: which brush
   sides it cut, a brightness per vertex, each room's light. */
static uint8_t GAME_CUTS[KEK_LEVEL_SOLIDS_MAX];
static uint8_t GAME_SHADES[262144];
static KEK_LevelRoomLight GAME_ROOM_LIGHTS[KEK_LEVEL_ROOMS_MAX];

/* An instance: class, model, position, rotation, scale, room, params. */
#define INSTANCE(name, model, x, y, z, yaw, sx, sy, sz, room, p0, p1) \
    {name, {{(x), (y), (z)}, {0.f, (yaw), 0.f}, {(sx), (sy), (sz)}}, (model), (room), {(p0), (p1)}}
/* A grunt at x, y, z patrolling to px, pz, in quarters of a unit
   (GAME_LEVEL_STEPS_PER_UNIT); the game turns it to face its way. */
#define GRUNT(x, y, z, px, pz, room) \
    INSTANCE(GAME_CLASS_GRUNT, MODEL_GRUNT, x, y, z, 0.f, 1.f, 1.f, 1.f, room, px, pz)
#define POTION(x, y, z, room) INSTANCE(GAME_CLASS_POTION, NO_MODEL, x, y, z, 0.f, 1.f, 1.f, 1.f, room, 0, 0)
#define PICKUP(x, y, z, room) INSTANCE(GAME_CLASS_PICKUP, NO_MODEL, x, y, z, 0.f, 1.f, 1.f, 1.f, room, 0, 0)

static const KEK_FileLevelInstance GAME_INSTANCES[] = {
    /* In the middle of the hall, turned to show two faces. */
    INSTANCE(GAME_CLASS_PYRAMID, NO_MODEL, 0.f, 0.f, 0.f, GAME_PI / 4.f, 1.5f, 2.f, 1.5f, GAME_ROOM_HALL, 0, 0),
    /* One pacing the far side of the hall, from x -4 to 4; another across
       the second room, from x 6 to -6. */
    GRUNT(-4.f, 0.f, 4.5f, 16, 18, GAME_ROOM_HALL),
    GRUNT(6.f, 1.f, 16.f, -24, 64, GAME_ROOM_SECOND),
    /* Five cubes: two in the hall, one at the top of the stairs, one on the
       platform, one in the far corner. */
    PICKUP(3.f, 1.f, 3.f, GAME_ROOM_HALL),
    PICKUP(-3.f, 1.f, 3.f, GAME_ROOM_HALL),
    PICKUP(0.f, 2.f, 13.f, GAME_ROOM_CORRIDOR),
    PICKUP(5.f, 2.6f, 22.5f, GAME_ROOM_SECOND),
    PICKUP(-6.f, 2.f, 24.f, GAME_ROOM_SECOND),
    /* Three potions on the floor: in the hall by the pyramid, which hides
       part of it from the spawn; in the corridor just inside its doorway,
       whose jamb hides part of it; in the open second room. */
    POTION(1.2f, 0.f, 0.9f, GAME_ROOM_HALL),
    POTION(0.85f, 0.f, 7.2f, GAME_ROOM_CORRIDOR),
    POTION(-1.5f, 1.f, 16.5f, GAME_ROOM_SECOND),
};

int main(int argc, char** argv) {
    static const char* const errors[] = {"ok", "cannot open the file", "bad header", "bad section",
                                         "too many", "bad texture", "bad model", "bad room", "bad brush",
                                         "bad portal", "bad spawn", "bad instance", "no memory",
                                         "write failed", "bad light"};
    static const char* const bake_errors[] = {"ok", "too many", "bad room", "bad portal", "no memory",
                                              "bad light"};
    FS_AssetProvider provider;
    KEK_FileLevelDesc desc;
    KEK_FileLevelError error;
    KEK_LevelLighting lighting;
    KEK_LevelBaked baked;
    KEK_LevelError bake_error;
    uint16_t index = 0;

    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s <path/to/level.klf>\n", argv[0]);
        return 2;
    }
    /* No root: the path is used as given. */
    fs_asset_provider_init(&provider, "");

    memset(&desc, 0, sizeof(desc));
    desc.textures = GAME_TEXTURES;
    desc.textures_count = COUNT(GAME_TEXTURES);
    desc.models = GAME_MODELS;
    desc.models_count = COUNT(GAME_MODELS);
    desc.rooms = GAME_ROOMS;
    desc.rooms_count = COUNT(GAME_ROOMS);
    desc.portals = GAME_PORTALS;
    desc.portals_count = COUNT(GAME_PORTALS);
    desc.instances = GAME_INSTANCES;
    desc.instances_count = COUNT(GAME_INSTANCES);
    desc.spawn = (KEK_FVec3){0.f, 0.f, -4.f};
    desc.spawn_yaw = 0.f;

    /* The bake, then the file with its result: the loader reads which sides
       were cut and never decides it again (kek_level.h says why). */
    memset(&lighting, 0, sizeof(lighting));
    lighting.lights = GAME_LIGHTS;
    lighting.lights_count = COUNT(GAME_LIGHTS);
    lighting.ambient = GAME_AMBIENT;
    lighting.grid = KEK_LEVEL_GRID;
    memset(&baked, 0, sizeof(baked));
    baked.cuts = GAME_CUTS;
    baked.cuts_count = COUNT(GAME_CUTS);
    baked.shades = GAME_SHADES;
    baked.shades_count = (uint32_t)sizeof(GAME_SHADES);
    baked.rooms = GAME_ROOM_LIGHTS;
    baked.rooms_count = COUNT(GAME_ROOM_LIGHTS);
    bake_error = kek_file_level_bake(&desc, &lighting, &baked, &index);
    if (bake_error != KEK_LEVEL_OK) {
        (void)fprintf(stderr, "%s: baking the light: %s at %u\n", argv[0],
                      (size_t)bake_error < sizeof(bake_errors) / sizeof(bake_errors[0]) ? bake_errors[bake_error]
                                                                                        : "error",
                      (unsigned)index);
        return 1;
    }
    desc.lighting = &lighting;
    desc.baked = &baked;

    error = kek_file_level_write(&provider.base, argv[1], &desc, &index);
    if (error != KEK_FILE_LEVEL_OK) {
        (void)fprintf(stderr, "%s: %s: %s at %u\n", argv[0], argv[1],
                      (size_t)error < sizeof(errors) / sizeof(errors[0]) ? errors[error] : "error",
                      (unsigned)index);
        return 1;
    }
    return 0;
}
