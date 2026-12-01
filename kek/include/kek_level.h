#ifndef KEK_LEVEL_H
#define KEK_LEVEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_brush.h"
#include "kek_collide.h"
#include "kek_model.h"
#include "kek_texture.h"

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

/* A level: rooms joined by portals, the boxes they are solid with, and where
   the player starts. What a frame costs is what can be seen from the camera,
   not the whole level: the rooms are walked at run time from the one the
   camera is in, through every open portal that shows on screen, narrowing
   the part of the screen a room can show in at each step, as Descent, Build
   and Tomb Raider did. No PVS and no level compiler: a level is drawn as soon
   as it is built.

   A room is its brushes, built into a model per group as
   kek_brush_model_joined builds them, each side cut at the corners of every
   brush in the level that lies on its edges, so that no seam between groups
   or rooms cracks; and a volume of one to KEK_LEVEL_ROOM_BOXES boxes that says
   what is inside it: an L-shaped room is two. A room need not be convex,
   since the depth buffer sorts inside one, and nothing inside a room hides
   anything: a pillar does not stop the room behind it from being drawn.

   A portal is an axis-aligned rectangle where two rooms meet, a doorway:
   flat on one axis, on a face of a box of each room's volume. A closed portal
   stops visibility, so a shut door hides what is behind it for nothing; the
   door itself is the game's, an entity and a box it moves.

   One rule for whoever writes a level: everything that can be seen from
   inside a room is that room's own or is seen through one of its portals;
   otherwise it can vanish when the portal is off screen. A wall is as thick
   as its brush, so a doorway is a short tunnel, and its jambs, lintel and
   floor have to belong to one side. The simplest way to keep the rule: every
   room has walls of its own, back to back with its neighbour's, a hole
   through both, and the portal where the two walls meet, a box of each
   room's volume reaching it through its half of the hole. Where one wall is
   shared, it is one room's, the tunnel too; the portal goes at the tunnel's
   far end, as large as the other room's opening there, so that the face of
   the lintel the other room sees is inside it; and a floor that runs under
   the doorway is split there. The template's level.c does that.

   Memory: KEK_Level is the application's, a static or a member of its scene,
   as long as the level lives; it is about 50 KB at these limits, so not a
   local. Everything in it is a fixed-size array with indices, no pointers,
   the shape .klf will store. The rooms' models are in the engine's arena:
   take a kek_arena_mark before building and release it with the level. The
   limits are part of the API, as KEK_BRUSH_MODEL_MAX is: 128 rooms, two
   portals a room on average, a thousand boxes to collide with. Raising them
   costs the struct's memory, not frame time: the walk visits only what it
   sees. */

#define KEK_LEVEL_ROOMS_MAX 128u
#define KEK_LEVEL_PORTALS_MAX 256u
#define KEK_LEVEL_SOLIDS_MAX 1024u
/* Brush groups a room has, each its own model: textured walls, plain floors
   and as many more as it needs a texture for. */
#define KEK_LEVEL_ROOM_MODELS 4u
/* Boxes in a room's volume. */
#define KEK_LEVEL_ROOM_BOXES 4u

/* No room: what kek_level_locate returns for a point outside every volume. */
#define KEK_LEVEL_ROOM_NONE 0xFFFFu

/* How far a point may be off a face and still be on it, when a portal is
   checked against the volumes and when a camera crosses one: brush corners
   land within a thousandth of a unit of where they were put. */
#define KEK_LEVEL_EPSILON (1.f / 1024.f)

/* ---- What a level is built from ---- */

/* Brushes drawn as one model, textured or in their own colours as
   kek_brush_model draws them. Every brush is also solid. */
typedef struct KEK_LevelBrushes {
    const KEK_Brush* brushes;
    uint16_t count;              /* 0: no group */
    KEK_TextureHandle texture;   /* KEK_TEXTURE_HANDLE_INVALID: each brush its colour */
    float repeat;                /* world units per repeat of the texture */
} KEK_LevelBrushes;

typedef struct KEK_LevelRoomDesc {
    KEK_LevelBrushes models[KEK_LEVEL_ROOM_MODELS];
    /* The inside of the room: where its air is, not its walls. Boxes may
       touch and overlap, inside a room and between rooms; where two rooms'
       volumes overlap, which one a point is in is decided by where it came
       from (kek_level_track). */
    KEK_AABB volume[KEK_LEVEL_ROOM_BOXES];
    uint8_t volume_count;        /* 1 to KEK_LEVEL_ROOM_BOXES */
    /* 1: open to the sky, a room without a ceiling (the section on fog and
       sky below); 0, closed, is what a level without it has. */
    uint8_t sky;
} KEK_LevelRoomDesc;

typedef struct KEK_LevelPortalDesc {
    /* min equals max on the axis the portal faces, and neither of the other
       two: the rectangle of the doorway. */
    KEK_AABB rect;
    uint16_t rooms[2];           /* either order */
    uint8_t closed;
} KEK_LevelPortalDesc;

/* ---- Light ----

   A level is lit by point lights baked into its geometry when the map is
   built, not at run time: kek_level_bake_light traces every light against
   the level's own brushes and writes a brightness byte per vertex, and the
   rooms' models carry those bytes (KEK_MODEL_VERTEX_SHADE). Drawing them
   costs the same with one light as with fifty, shadows included. A level
   tool (the template's exporter) bakes and writes the result into .klf
   (kek_file_level.h); a level built in C bakes at load and hands the result
   to kek_level_build the same way. Without it a level is drawn by the
   engine's one directional light, as before.

   What a vertex gets, on the scale kek_3d_set_light's ambient is on (0 the
   darkest row of the shading table, 1 the colour as it is):

       ambient + sum over lights of
           brightness * (1 - d / radius) * max(0, cos) * seen

   with d the distance to the light, cos the angle between the side's
   normal and the way to the light, and seen the share of
   KEK_LEVEL_LIGHT_SAMPLES points on a ball of KEK_LEVEL_LIGHT_SIZE round
   the light that a straight line from the vertex reaches without passing
   through a brush (kek_ray_aabbs): soft shadows, the light a small ball
   rather than a point. Linear falloff, as Quake's lights had: it reaches 0
   at the radius, so a light costs nothing beyond it, and with four shading
   levels a gradient steps evenly. No bounced light: with four levels it
   would mostly move a side by a fraction of one.

   A vertex is shaded once, so a side needs vertices across it for light to
   vary across it: brush sides are cut on a grid fixed in the world
   (kek_brush_model_lit), every KEK_LEVEL_GRID units unless the lighting
   says otherwise. Only a side the light varies across is cut: the bake
   evaluates every point the cut would have, and when they all come within
   KEK_LEVEL_EVEN of each other (the same shade at every corner, no shadow
   across it) the side stays whole. That decision is float arithmetic, which
   x87 and SSE builds do not agree on to the last bit, so it is made once,
   by the bake, and stored: the build and the loader read the cuts and never
   decide them again, so a model's vertex count always matches its bytes.

   Models standing in the level take their room's light: the bake samples
   the lights in the middle of each box of a room's volume, a unit above its
   floor where things stand (half way up a lower box), and gives the
   room a direction (where most of the light comes from), a brightness (the
   ambient plus all of it, for a face turned to it) and an ambient (for a
   face turned away), which kek_level_light_room hands to kek_3d_set_light
   and kek_3d_set_light_brightness; kek_entity_draw_level does it before
   each entity. */

#define KEK_LEVEL_LIGHTS_MAX 256u
/* The cut's step, in world units, 4 metres when a unit is a metre: rooms of
   the template's size (12 x 12) get three cells a side. At 2 the bench's
   lit rooms had 5,588 triangles against 1,776 unlit and drew at 1.75 times
   the unlit frame on the emulated Pentium 100; at 4 they have 3,268, and
   the template's rooms look the same, the pools of light and the shadows
   of the pillars where they were, a little coarser at their edges. Light
   that changes faster than a cell is lost; a level that wants it finer sets
   KEK_LevelLighting.grid. A multiple of 0.25, so every grid point lands
   exactly on the same spot in every model. */
#define KEK_LEVEL_GRID 4.f
/* How far apart, in brightness out of 255, a side's points may be and the
   side still count as lit evenly: under a twelfth of a shading level, which
   the dither cannot show. */
#define KEK_LEVEL_EVEN 4
/* The soft shadow: lines to this many points on a ball this wide round each
   light, for every vertex and light. */
#define KEK_LEVEL_LIGHT_SAMPLES 14
#define KEK_LEVEL_LIGHT_SIZE 0.25f

typedef struct KEK_LevelLight {
    KEK_FVec3 position;          /* in the air, more than KEK_LEVEL_LIGHT_SIZE from any brush */
    /* What a surface facing it from close by gets: 1 lights it fully on its
       own, more saturates a wider patch. At least 0. */
    float brightness;
    float radius;                /* where it has faded to nothing; above 0 */
} KEK_LevelLight;

/* What the bake is given besides the geometry. */
typedef struct KEK_LevelLighting {
    const KEK_LevelLight* lights;
    uint16_t lights_count;       /* at most KEK_LEVEL_LIGHTS_MAX */
    float ambient;               /* 0..1, everywhere, before any light */
    float grid;                  /* the cut's step; 0 for KEK_LEVEL_GRID */
} KEK_LevelLighting;

/* A room's light for the models in it, as kek_3d_set_light and
   kek_3d_set_light_brightness take it. */
typedef struct KEK_LevelRoomLight {
    KEK_FVec3 direction;         /* where the light travels; zero for none */
    float ambient;
    float brightness;
} KEK_LevelRoomLight;

/* What the bake makes and kek_level_build takes. Every array is the
   caller's: a static, the arena's temporaries, a loader's staging.
   cuts: a byte a brush, every room's groups' brushes in room and group order
   (as .klf lists them), the sides cut on the grid in KEK_BRUSH_* bits.
   shades: a brightness a vertex, every room's groups' models' vertices in
   the same order, each model's in its own order (kek_brush_model_lit).
   rooms: a light a room.
   For the bake each count is the room its array has, and comes back as what
   it used. */
typedef struct KEK_LevelBaked {
    float grid;
    uint8_t* cuts;
    uint32_t cuts_count;
    uint8_t* shades;
    uint32_t shades_count;
    KEK_LevelRoomLight* rooms;
    uint16_t rooms_count;
} KEK_LevelBaked;

typedef struct KEK_LevelDesc {
    const KEK_LevelRoomDesc* rooms;
    uint16_t rooms_count;
    const KEK_LevelPortalDesc* portals;
    uint16_t portals_count;
    KEK_FVec3 spawn;             /* where the player's feet start */
    float spawn_yaw;
    /* The bake's result, or null for a level lit by the engine's light. */
    const KEK_LevelBaked* baked;
} KEK_LevelDesc;

/* ---- The level ---- */

/* A part of the screen, in pixels, x0 <= x < x1 and y0 <= y < y1: empty when
   either range is. */
typedef struct KEK_LevelRect {
    int32_t x0, y0, x1, y1;
} KEK_LevelRect;

typedef struct KEK_LevelRoom {
    KEK_ModelHandle models[KEK_LEVEL_ROOM_MODELS]; /* KEK_MODEL_HANDLE_INVALID where no group */
    KEK_AABB volume[KEK_LEVEL_ROOM_BOXES];
    uint8_t volume_count;
    /* Its portals: room_portals[portals_first] onwards, portals_count of
       them. */
    uint16_t portals_first;
    uint16_t portals_count;
    /* The baked light for the models in it, when lit is 1. */
    KEK_LevelRoomLight light;
    uint8_t lit;
    /* Open to the sky (KEK_LevelRoomDesc.sky), 0 or 1. A game may change it
       at run time, a roof torn off. */
    uint8_t sky;
} KEK_LevelRoom;

typedef struct KEK_LevelPortal {
    KEK_AABB rect;
    /* rooms[0] is on the side of lower coordinates along axis, rooms[1] on
       the side of higher ones, whichever order the desc gave them in. */
    uint16_t rooms[2];
    uint8_t axis;                /* 0 x, 1 y, 2 z */
    /* Set and cleared by the game at run time, a door shutting and opening.
       Closed portals stop visibility; the camera is tracked through them all
       the same, since a camera that got through went through. */
    uint8_t closed;
} KEK_LevelPortal;

typedef struct KEK_Level {
    KEK_LevelRoom rooms[KEK_LEVEL_ROOMS_MAX];
    uint16_t rooms_count;
    KEK_LevelPortal portals[KEK_LEVEL_PORTALS_MAX];
    uint16_t portals_count;
    /* Portal indices, room by room: each portal is listed under both. */
    uint16_t room_portals[2u * KEK_LEVEL_PORTALS_MAX];

    /* Every brush's box, then whatever kek_level_add_solid adds: the array
       to hand kek_move_aabb and kek_ray_aabbs. A linear pass, until a level
       outgrows it. */
    KEK_AABB solids[KEK_LEVEL_SOLIDS_MAX];
    uint32_t solids_count;

    KEK_FVec3 spawn;
    float spawn_yaw;
    uint16_t spawn_room;         /* the room the spawn is in, or KEK_LEVEL_ROOM_NONE */

    /* The camera's room, tracked from frame to frame by kek_level_see. Set it
       to KEK_LEVEL_ROOM_NONE after moving the camera somewhere it did not
       walk to, if a teleport lands where volumes overlap; otherwise the
       volumes find it anyway. */
    uint16_t camera_room;
    KEK_FVec3 camera_at;

    /* What the last kek_level_see found: seen[r] is 1 for a room that can
       show, and rects[r] the part of the screen it can show in, which a debug
       overlay can outline. seen_count rooms in all. */
    uint8_t seen[KEK_LEVEL_ROOMS_MAX];
    KEK_LevelRect rects[KEK_LEVEL_ROOMS_MAX];
    uint16_t seen_count;
    /* 1: every room is seen and drawn, as if there were no portals. For
       measuring what visibility saves, and for finding out whether a room
       that is missing is missing because of it. */
    uint8_t see_all;

    /* Which room or portal kek_level_build stopped at. */
    uint16_t error_index;
} KEK_Level;

typedef enum KEK_LevelError {
    KEK_LEVEL_OK = 0,
    /* More rooms, portals or solids than the limits, or rooms or portals
       given as a null array with a count. */
    KEK_LEVEL_TOO_MANY,
    /* A room with no volume or more boxes than KEK_LEVEL_ROOM_BOXES, a box
       not finite or with min above max, a group with brushes past
       KEK_BRUSH_MODEL_MAX, a null array or a repeat not above 0 with a
       texture. error_index is the room. */
    KEK_LEVEL_BAD_ROOM,
    /* A portal not flat on exactly one axis, not finite, with a room out of
       range or twice, or not on a face of a box of each room's volume.
       error_index is the portal. */
    KEK_LEVEL_BAD_PORTAL,
    /* A model could not be built: the arena or the handle table is full,
       none of a group's brushes had min below max, or the group passed
       kek_brush_model's other limits. error_index is the room. */
    KEK_LEVEL_NO_MEMORY,
    /* Light that does not fit the geometry: for kek_level_build, baked cuts
       or room lights not one a brush and one a room, a cut past
       KEK_BRUSH_ALL, a grid not above 0, a room light not finite, or shades
       not exactly the vertices the cuts make; for the bake, lighting out of
       range (a light not finite, a radius not above 0, a brightness below 0,
       an ambient outside 0..1, more than KEK_LEVEL_LIGHTS_MAX), or a side
       the grid cuts into more than kek_brush_model_lit takes. error_index
       (or the bake's *out_index) is the room, or the light. */
    KEK_LEVEL_BAD_LIGHT
} KEK_LevelError;

/* Checks the whole desc, then builds each room's groups into models in the
   engine's arena and copies every brush's box into solids. Nothing is built
   unless the desc is good, so the error codes before KEK_LEVEL_NO_MEMORY
   cost no memory. On failure rooms_count is 0, the level draws nothing and
   error_index says where; models built before an arena ran out stay until
   the caller's arena mark is released. The camera starts lost
   (KEK_LEVEL_ROOM_NONE), found by the volumes on the first kek_level_see.

   With desc->baked, every group is built with kek_brush_model_lit, cut as
   the bake said and shaded with its bytes, and each room takes its light;
   the counts are checked against the geometry before anything is built. */
KEK_LevelError kek_level_build(KEK_engine* e, KEK_Level* level, const KEK_LevelDesc* desc);

/* Bakes lighting into desc's geometry: decides which sides are cut, shades
   every vertex, lights every room (the model at the top of this section).
   Pure computation, no engine and no I/O, so a level tool runs it as well
   as a game at load; desc->baked and the portals are not looked at.
   out's arrays need a byte a brush, a light a room and a byte a vertex of
   the cut models, counts in, counts out (KEK_LevelBaked); out->grid is
   set. KEK_LEVEL_TOO_MANY when an array is short (out->shades_count then
   says how many it needed, when it got that far) or the desc is past the
   limits; KEK_LEVEL_BAD_ROOM for a room kek_level_build would refuse for
   its shape; KEK_LEVEL_BAD_LIGHT as that says. *out_index, when given,
   says which room or light.

   Time: every vertex traces KEK_LEVEL_LIGHT_SAMPLES lines to each light
   within reach, each against every brush, and every side is shaded once
   more to decide its cut. The template's level takes well under a second
   on a desktop; it is the level tool's time, not the game's. */
KEK_LevelError kek_level_bake_light(const KEK_LevelDesc* desc, const KEK_LevelLighting* lighting,
                                    KEK_LevelBaked* out, uint16_t* out_index);

/* Sets the engine's light (kek_3d_set_light, kek_3d_set_light_brightness)
   to the room's baked light. Returns 0, changing nothing, for a room that
   has none or is out of range: what is drawn there keeps whatever light
   was set. */
int kek_level_light_room(KEK_engine* e, const KEK_Level* level, uint16_t room);

/* Adds a solid box, for props that block. Returns 0 when solids is full. */
int kek_level_add_solid(KEK_Level* level, KEK_AABB box);

/* The room whose volume holds p, boxes inclusive: hint first, then rooms in
   order, so where volumes overlap or touch the hint wins. KEK_LEVEL_ROOM_NONE
   when p is in none, or not finite. This is how an entity's room is found:
   its feet, with the room it was in as the hint, once an update. */
uint16_t kek_level_locate(const KEK_Level* level, KEK_FVec3 p, uint16_t hint);

/* The room something in room `room` at `from` is in after moving to `to`:
   through every portal the segment crosses, in order along it, up to eight a
   move, open or closed. If `to` is not in the volume of the room that leaves,
   it went through a wall or teleported, and the volumes decide
   (kek_level_locate with that room as the hint). From KEK_LEVEL_ROOM_NONE it
   is kek_level_locate. KEK_LEVEL_ROOM_NONE when `to` is outside every
   volume. */
uint16_t kek_level_track(const KEK_Level* level, uint16_t room, KEK_FVec3 from, KEK_FVec3 to);

/* Decides what the current view can see: tracks the camera's room from where
   it was at the last call to where kek_3d_begin_view put it, then walks the
   portals from that room, filling seen, rects and seen_count. Returns
   seen_count; 0 without a view.

   The walk is a work list, not recursion: a room is queued when the part of
   the screen it can show in grows, and that part is the box around all the
   ways in, so a room reachable by several paths is drawn once and walked
   again only when a new path shows more of it. A rectangle grows by whole
   pixels and never shrinks, which bounds the walk; past
   KEK_LEVEL_ROOMS_MAX * 16 steps it gives up and sees every room.

   The hard cases, each drawing more rather than less:
   - A camera closer to a portal than the near plane, standing in a doorway
     or just in front of it, sees through it to the whole of its own part of
     the screen.
   - A portal partly behind the camera counts for the part in front of it,
     cut a little short of the camera so that nothing near enough to be cut
     by the near plane is lost; wholly behind, it shows nothing.
   - A portal seen edge-on is a line, and every portal's rectangle has two
     pixels added on each side, more than the rasteriser's rounding.
   - A camera outside every volume (inside a wall, outside the level) sees
     every room, and camera_room becomes KEK_LEVEL_ROOM_NONE until it comes
     back.
   A view into a render target (a mirror) is another camera position: call
   it for that view too, and the tracking falls back on the volumes for the
   jump. */
uint16_t kek_level_see(KEK_engine* e, KEK_Level* level);

/* ---- Fog and the sky ----

   A room is open to the sky (KEK_LevelRoom.sky) when it has no ceiling, so
   that the sky (kek_3d_draw_sky) is what lies behind its far walls. Two
   things follow from the flag.

   Fog. An open room's models are drawn with KEK_FOG_DISSOLVE, so that
   distance there dissolves into the sky; a closed room's with
   KEK_FOG_COLOR, so that it fades to the fog colour, which a game sets to
   something that suits its interiors. Dissolving a closed room would show
   the sky through its walls, since the sky fills every pixel left empty and
   behind a room's last wall nothing is drawn. The fog's start, end and
   colour stay the game's (kek_3d_set_fog); the level picks only the mode.

   The mode follows the room a thing is in, not the room the camera is in.
   A closed room seen through a portal from an open one is colour-fogged:
   from a courtyard, a hall far down a corridor fades into the fog colour,
   a dark doorway, rather than showing the sky through its far wall. An
   open room seen from a closed one dissolves, and the sky fills it. Neither
   is exact where rooms overlap on screen: a room seen through a portal is
   drawn whole, not cut to the portal, so where an open room's wall beside a
   doorway dissolves, the room beyond the doorway can show through the
   holes instead of the sky, in its own fog. The share of holes is the fog's
   at that depth, and it is only near a doorway seen from far.

   The sky's scan. kek_level_sky_seen says whether a room seen this frame is
   open; when none is, no pixel can be left for the sky (as long as the
   level is closed where it should be), and a game skips kek_3d_draw_sky
   and its scan of the depth buffer, 3.3 ms on a Pentium 100. */

/* Sets the engine's fog mode for something in the room: KEK_FOG_DISSOLVE
   for an open room, KEK_FOG_COLOR for a closed one. Returns 0, changing
   nothing, for a room out of range (KEK_LEVEL_ROOM_NONE). */
int kek_level_fog_room(KEK_engine* e, const KEK_Level* level, uint16_t room);

/* Whether a room the last kek_level_see (or kek_level_draw) saw is open to
   the sky: 1 when the sky may show this frame. 0 for a null level or none
   seen. A camera outside every volume sees every room, and so the sky if
   any room is open. */
int kek_level_sky_seen(const KEK_Level* level);

/* kek_level_see, then every model of every room seen, in room order, under
   KEK_TEXTURE_WARP_REPEAT and in its room's fog mode (kek_level_fog_room),
   putting the warp mode and the fog mode back after. Needs a view begun. */
void kek_level_draw(KEK_engine* e, KEK_Level* level);

#ifdef __cplusplus
}
#endif

#endif // KEK_LEVEL_H
