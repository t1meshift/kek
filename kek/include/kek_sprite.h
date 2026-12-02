#ifndef KEK_SPRITE_H
#define KEK_SPRITE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek.h"
#include "kek_anim.h"
#include "kek_level.h"
#include "kek_math.h"
#include "kek_texture.h"

/* Sprites in the world: a picture from an atlas at a point, scaled by its
   distance, hidden by what is nearer, shaded and fogged as the room it is in
   is, played by clips. What Doom drew its things with, and what a barrel, a
   puff of dust, a spark, a muzzle flash, a pickup or an enemy standing in
   front of a corridor want: a model for each of them would be a transform,
   a clip and a triangle's setup per face, and a sprite is one scaled copy
   of a rectangle of pixels at one depth, with no divide per pixel.

   A KEK_SpriteSet is the pictures, loaded from a .ksf (kek_file_sprite.h)
   and kept by the game, as a level is kept: a value the game owns, with its
   frames, clips and events in fixed tables, and the atlas it names, a KIF
   loaded by name and so shared with whatever else loaded that path, in the
   arena, where it lives by arena marks. A set whose mark was released
   draws nothing, as a level's models do not: its atlas handle is stale.
   A KEK_Sprite is one of the things standing in the world, an array of them
   the game's, as KEK_Entity's is (kek_entity.h): which sprite, where, which
   way it faces, its clip, and a few flags. What it means to the game lives
   in the game's own struct at the same index.

       static KEK_SpriteSet set;
       static KEK_Sprite dust[8];
       kek_file_sprite_load(e, "dust.ksf", &set);
       kek_sprite_init(&dust[0], &set, 0, position);
       dust[0].flags = KEK_SPRITE_DITHER_50;
       ...per update:
       n = kek_sprite_step(dust, 8, dt, events, 8);
       ...per render, after kek_level_draw, before kek_3d_draw_sky:
       kek_sprite_draw_level(e, dust, 8, &level);

   How a sprite is drawn:

   - At one depth, the pivot's. The picture is scaled by the distance of its
     pivot as the projection scales it, so every pixel of it is as far as
     that: a divide a sprite and none a pixel, nearest sampling, stepped in
     fixed point. A sprite stands for something with some depth, so it is put
     a quarter of its width nearer than its pivot for the depth test: its
     feet are not lost in the floor they stand on, and it stands clear of the
     wall behind it as far as a body would.
   - Hidden by what is nearer. The depth test is the rasteriser's, on the
     same buffer: a pixel is drawn where its depth is nearer than the one
     there, and an opaque sprite writes its own, so nothing needs sorting
     among the opaque ones and a sprite hides what is behind it as a
     triangle does. The transparent index of its set is skipped.
   - UPRIGHT sprites stand on the world's vertical, whatever way the camera
     looks: a barrel, a tree, a grunt, a pickup. Its height on screen is that
     of its top and bottom points as the camera sees them, so a camera looking
     down on it sees it foreshortened, but it stays upright on screen: it
     does not lean as a real standing thing would under a pitched camera
     (Build's limit too). FACING sprites are a rectangle square to the screen
     at the pivot, whatever the camera does: sparks, smoke, flashes.
   - Shaded as its room is: one row of the shading table for the whole
     picture, from the brightness of the light in force (kek_level_light_room
     sets it, kek_sprite_draw_level does); the direction of the light is not
     looked at, a sprite having no side to turn from it, so a room's
     brightness is a sprite's, as that of a face turned to the light is a
     model's. KEK_SPRITE_FULLBRIGHT, and kek_3d_set_fullbright, leave it at
     the colour of the picture.
   - Fogged as the engine's fog is, from the distance of the pivot, one value
     for the whole picture, dithered as the world's is: in colour fog a share
     of its pixels are the fog colour, in dissolving fog (KEK_FOG_DISSOLVE) a
     share are left out, colour and depth, for the sky to fill. A sprite
     whose fog is complete is dropped, as a triangle is.
   - Clipped to the frame and the scissor (kek_3d_set_scissor), and not drawn
     at all when its pivot is behind the near plane or beyond the far one:
     a sprite is not cut by the near plane, it goes.

   Draw after the world and before the sky (kek_3d_draw_sky), which fills
   what is still empty, and before the HUD. The view has to be begun.

   Frames. A sprite's clips (KEK_AnimClip, as a model's) count steps, and
   each step of a clip shown from `directions` views has one frame per view:
   the clip's frame for step s and direction d is first_frame + s * directions
   + d, within the sprite's frames. A clip of 1 direction is the same
   whichever way the camera looks. A clip of 8 is Doom's: the frame drawn is
   the one for the side of the sprite the camera sees, from kek_sprite_direction.
   Views of the right side of something that is a mirror of the left need
   no art: a frame points at the same pixels as another with its mirror flag,
   which the draw steps through backwards. */

#define KEK_SPRITE_SPRITES_MAX 16u
#define KEK_SPRITE_FRAMES_MAX 256u
#define KEK_SPRITE_CLIPS_MAX 64u
#define KEK_SPRITE_EVENTS_MAX 64u
/* The views of a clip with sides: Doom's eight. */
#define KEK_SPRITE_DIRECTIONS 8u

/* KEK_SpriteDef.flags, and an instance's orientation to start from. */
#define KEK_SPRITE_DEF_FACING 1u

/* KEK_SpriteFrame.flags */
#define KEK_SPRITE_FRAME_MIRROR 1u

/* A rectangle of the atlas, on the 4-pixel grid every frame is laid out on
   (x, y, w and h are all multiples of 4, so that a later atlas of half the
   size can halve them), and where the sprite's point is in it. */
typedef struct KEK_SpriteFrame {
    uint16_t x, y, w, h;      /* pixels of the atlas */
    /* The point the sprite is placed by, in the rectangle's own pixels as
       the atlas has them, before any mirroring: 0..w and 0..h, the far edge
       included. The feet of a thing that stands, its centre for an effect. */
    int16_t pivot_x, pivot_y;
    uint8_t flags;            /* KEK_SPRITE_FRAME_* */
} KEK_SpriteFrame;

/* One named sprite of a set: its frames, clips and events are runs of the
   set's tables. */
typedef struct KEK_SpriteDef {
    char name[KEK_ANIM_NAME];  /* NUL-terminated */
    float pixels_per_metre;    /* how large a pixel of its art is in the world, above 0 */
    uint8_t flags;             /* KEK_SPRITE_DEF_* */
    uint16_t first_frame, frames_count;   /* into the set's frames */
    uint16_t first_clip, clips_count;     /* into the set's clips */
    uint16_t first_event, events_count;   /* into the set's events */
} KEK_SpriteDef;

typedef struct KEK_SpriteSet {
    KEK_TextureHandle atlas;   /* KEK_TEXTURE_HANDLE_INVALID for a set that is not loaded */
    uint16_t atlas_width, atlas_height;   /* what the frames were laid out for */
    uint8_t transparent;       /* the palette index that is not drawn */
    uint16_t sprites_count, frames_count, clips_count, events_count;
    KEK_SpriteDef sprites[KEK_SPRITE_SPRITES_MAX];
    KEK_SpriteFrame frames[KEK_SPRITE_FRAMES_MAX];
    /* A clip's first_frame is within its sprite's frames, its first_event
       within its sprite's events, as a sprite's table (kek_sprite_table)
       presents them. directions[i] is the views of clip i, 1 or 8. */
    KEK_AnimClip clips[KEK_SPRITE_CLIPS_MAX];
    uint8_t directions[KEK_SPRITE_CLIPS_MAX];
    KEK_AnimClipEvent events[KEK_SPRITE_EVENTS_MAX];
} KEK_SpriteSet;

/* Not drawn by anybody: kept in the array, stepped, not drawn. */
#define KEK_SPRITE_HIDDEN 1u
/* Drawn at the colour of its art whatever the light: a muzzle flash, a
   spark, a lamp. Fog still takes it. */
#define KEK_SPRITE_FULLBRIGHT 2u
/* Translucent, by a dither in screen space as the fog's is: one pixel in two
   (a checkerboard) or one in four of its pixels are drawn and the rest left
   as they were, since the engine has no blending. Such a sprite tests depth
   and does not write it, so what is behind shows through the pixels it
   leaves and nothing is hidden by it; draw them in any order. Both: one
   in four. */
#define KEK_SPRITE_DITHER_50 4u
#define KEK_SPRITE_DITHER_25 8u
/* The orientation (KEK_SPRITE_DEF_FACING of the sprite) overridden. Both:
   FACING. */
#define KEK_SPRITE_UPRIGHT 16u
#define KEK_SPRITE_FACING 32u

/* In no room: drawn whatever the level saw. KEK_LEVEL_ROOM_NONE and
   KEK_ENTITY_NO_ROOM are the same value. */
#define KEK_SPRITE_NO_ROOM 0xFFFFu

typedef struct KEK_Sprite {
    /* Null: an empty slot, skipped by every pass. The set has to live as
       long as the sprite is drawn: it is not copied. */
    const KEK_SpriteSet* set;
    uint16_t sprite;           /* index in the set's sprites */
    KEK_FVec3 position;        /* where the pivot is, in the world */
    /* The way it faces, for picking among 8 views: radians about Y, as the
       rotation.y of a model standing there, so that what faces along its
       local +Z (a model's front) faces along (-sin yaw, 0, cos yaw). */
    float yaw;
    float scale;               /* 1 is the size of the art; above 0 */
    KEK_AnimState anim;
    uint8_t flags;             /* KEK_SPRITE_* */
    /* The level room it is in, kept up to date by the game with
       kek_level_locate as it moves, for kek_sprite_draw_seen and _level;
       KEK_SPRITE_NO_ROOM after init. */
    uint16_t room;
} KEK_Sprite;

/* An event with the sprite it came from: its index in the array stepped. */
typedef struct KEK_SpriteEvent {
    uint16_t sprite;
    KEK_AnimEvent event;
} KEK_SpriteEvent;

/* The sprite's index in the set, or -1 for none of that name. */
int kek_sprite_set_find(const KEK_SpriteSet* set, const char* name);

/* A sprite's clips and events as kek_anim plays them (kek_anim_table.h):
   a view into the set, for as long as the set lives. All zero for a sprite
   the set does not have. A clip's steps are what frames_count counts. */
KEK_AnimTable kek_sprite_table(const KEK_SpriteSet* set, uint16_t sprite);

/* Sets up a sprite: that one of the set at the position, facing along +Z,
   at scale 1, playing clip 0 from its start (a sprite without clips shows
   frame 0), no flags, in no room. */
void kek_sprite_init(KEK_Sprite* sprite, const KEK_SpriteSet* set, uint16_t index, KEK_FVec3 position);

/* Plays the sprite's clip of that name from its start. Returns 0, changing
   nothing, for a clip it does not have. */
int kek_sprite_play(KEK_Sprite* sprite, const char* clip);

/* Advances every sprite's clip by dt seconds, as kek_anim_table_step does one.
   Writes the events passed over, sprite by sprite in array order, up to
   max_events in all, and returns how many it wrote. A clip that does not
   loop stops on its last frame and sets anim.finished: a puff of dust is
   removed by the game then, by clearing its set. */
int kek_sprite_step(KEK_Sprite* sprites, uint16_t count, float dt, KEK_SpriteEvent* events, int max_events);

/* Which of the eight views of something at position facing along yaw the
   camera at camera sees, 0..7, going round it from the front:

       0 front   1 front-left   2 left   3 back-left
       4 back    5 back-right   6 right  7 front-right

   "Left" is the thing's own left: what its left side is, as seen from the
   camera. Each view takes the 45 degrees round its own direction. The
   camera's height does not matter. A camera exactly over it sees 0.
   Views 5, 6 and 7 are the mirror images of 3, 2 and 1. */
int kek_sprite_direction(KEK_FVec3 position, float yaw, KEK_FVec3 camera);

/* The index in set->frames of the frame the sprite shows when seen from
   direction, 0..7: its clip's frame for the step it is on, in that view, or
   frame 0 of a sprite without clips. direction is ignored by a clip of one
   view. -1 for an empty slot or a sprite the set does not have. */
int kek_sprite_frame(const KEK_Sprite* sprite, int direction);

/* Draws every sprite that is not hidden and not empty, as above. A sprite
   whose set's atlas does not resolve (released with its mark) is skipped. */
void kek_sprite_draw(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count);

/* kek_sprite_draw, skipping every sprite whose room was not seen: seen is a
   byte per room, rooms of them, as kek_level_see fills KEK_Level.seen.
       kek_level_draw(e, &level);
       kek_sprite_draw_seen(e, dust, 8, level.seen, level.rooms_count);
   A sprite in KEK_SPRITE_NO_ROOM, or in a room past rooms, is drawn. A null
   seen draws them all. */
void kek_sprite_draw_seen(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count, const uint8_t* seen,
                          uint16_t rooms);

/* kek_sprite_draw_seen with the level's seen rooms, each sprite lit by its
   room's baked light (kek_level_light_room) and fogged by its room's mode
   (kek_level_fog_room), as kek_entity_draw_level does: a barrel in a dark
   corridor is dark, a tree in the open dissolves into the sky. A sprite in
   no room, or in one without baked light, takes the light as it was set;
   the engine's light and fog mode are put back as they were afterwards. A
   null level draws them all, as kek_sprite_draw. Sprites keep to the
   scissor the caller has set, as the entity pass does, not to the part of
   the screen their room was seen in. */
void kek_sprite_draw_level(KEK_engine* e, const KEK_Sprite* sprites, uint16_t count, const KEK_Level* level);

#ifdef __cplusplus
}
#endif

#endif // KEK_SPRITE_H
