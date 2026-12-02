#ifndef KEK_FILE_SPRITE_H
#define KEK_FILE_SPRITE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_macro.h"
#include "kek_sprite.h"

/* KSF, a sprite set: named sprites of frames cut from one atlas, with clips
   over them (docs/formats.md). The atlas is a KIF of its own, named here by
   path and loaded through kek_file_image_load, so that it is shared with
   whatever else names that path, a model or another set. */

typedef struct KEK_FileSprite_Header {
    char magic[4];            /* "KSPR" */
    uint16_t version;         /* 1 */
    uint16_t sprites_count;   /* 1..KEK_SPRITE_SPRITES_MAX */
    uint16_t atlas_width;     /* what the frames are laid out for: a power of two, 4..1024 */
    uint16_t atlas_height;
    uint8_t transparent;      /* the palette index that is not drawn */
    uint8_t atlas_name_size;  /* bytes of the path that follows, its NUL included */
    uint8_t reserved[2];
} KEK_FileSprite_Header;

/* Then the atlas's path, then for each sprite one of these followed by its
   frames, its clips and its events. */
typedef struct KEK_FileSprite_Sprite {
    char name[16];            /* NUL-terminated, NUL-padded, not empty, unique in the file */
    float pixels_per_metre;   /* finite, above 0, at most 4096 */
    uint8_t flags;            /* KEK_FILESPRITE_FACING */
    uint8_t reserved0;
    uint16_t frames_count;    /* at least 1 */
    uint16_t clips_count;
    uint16_t events_count;
    uint8_t reserved1[4];
} KEK_FileSprite_Sprite;

#define KEK_FILESPRITE_FACING 1u

typedef struct KEK_FileSprite_Frame {
    uint16_t x, y, w, h;      /* multiples of 4, inside the atlas */
    int16_t pivot_x, pivot_y; /* 0..w and 0..h */
    uint8_t flags;            /* KEK_FILESPRITE_MIRROR */
    uint8_t reserved0;
    uint16_t reserved1;
} KEK_FileSprite_Frame;

#define KEK_FILESPRITE_MIRROR 1u

/* The same fields as KMF's clip (KEK_FileModel_Clip), its byte 25 being the
   views. frames_count counts steps; the frames it covers are
   first_frame .. first_frame + frames_count * directions - 1. */
typedef struct KEK_FileSprite_Clip {
    char name[16];            /* NUL-terminated, NUL-padded */
    uint16_t first_frame;     /* within the sprite's frames */
    uint16_t frames_count;    /* steps, at least 1 */
    float fps;                /* above 0, at most 1000 */
    uint8_t flags;            /* KEK_FILESPRITE_CLIP_LOOP */
    uint8_t directions;       /* 1 or 8 */
    uint16_t first_event;     /* within the sprite's events */
    uint16_t events_count;
    uint16_t reserved;
} KEK_FileSprite_Clip;

#define KEK_FILESPRITE_CLIP_LOOP 1u

typedef struct KEK_FileSprite_Event {
    char name[16];            /* NUL-terminated, NUL-padded */
    uint16_t frame;           /* a step of the clip whose range holds this event */
    uint16_t reserved;
} KEK_FileSprite_Event;

/* Read with one read each, so the layout is the format. Has to keep matching
   scripts/sprite_to_ksf.py: KSF_HEADER_STRUCT = "<4sHHHHBB2x",
   KSF_SPRITE_STRUCT = "<16sfBxHHH4x", KSF_FRAME_STRUCT = "<HHHHhhBx2x",
   KSF_CLIP_STRUCT = "<16sHHfBBHH2x", KSF_EVENT_STRUCT = "<16sH2x".
   See docs/formats.md. */
KEK_STATIC_ASSERT_DECL(ksf_header_size, sizeof(KEK_FileSprite_Header) == 16);
KEK_STATIC_ASSERT_DECL(ksf_header_magic, offsetof(KEK_FileSprite_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(ksf_header_version, offsetof(KEK_FileSprite_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(ksf_header_sprites, offsetof(KEK_FileSprite_Header, sprites_count) == 6);
KEK_STATIC_ASSERT_DECL(ksf_header_width, offsetof(KEK_FileSprite_Header, atlas_width) == 8);
KEK_STATIC_ASSERT_DECL(ksf_header_height, offsetof(KEK_FileSprite_Header, atlas_height) == 10);
KEK_STATIC_ASSERT_DECL(ksf_header_transparent, offsetof(KEK_FileSprite_Header, transparent) == 12);
KEK_STATIC_ASSERT_DECL(ksf_header_name_size, offsetof(KEK_FileSprite_Header, atlas_name_size) == 13);
KEK_STATIC_ASSERT_DECL(ksf_header_reserved, offsetof(KEK_FileSprite_Header, reserved) == 14);

KEK_STATIC_ASSERT_DECL(ksf_sprite_size, sizeof(KEK_FileSprite_Sprite) == 32);
KEK_STATIC_ASSERT_DECL(ksf_sprite_ppm, offsetof(KEK_FileSprite_Sprite, pixels_per_metre) == 16);
KEK_STATIC_ASSERT_DECL(ksf_sprite_flags, offsetof(KEK_FileSprite_Sprite, flags) == 20);
KEK_STATIC_ASSERT_DECL(ksf_sprite_frames, offsetof(KEK_FileSprite_Sprite, frames_count) == 22);
KEK_STATIC_ASSERT_DECL(ksf_sprite_clips, offsetof(KEK_FileSprite_Sprite, clips_count) == 24);
KEK_STATIC_ASSERT_DECL(ksf_sprite_events, offsetof(KEK_FileSprite_Sprite, events_count) == 26);
KEK_STATIC_ASSERT_DECL(ksf_sprite_reserved, offsetof(KEK_FileSprite_Sprite, reserved1) == 28);

KEK_STATIC_ASSERT_DECL(ksf_frame_size, sizeof(KEK_FileSprite_Frame) == 16);
KEK_STATIC_ASSERT_DECL(ksf_frame_w, offsetof(KEK_FileSprite_Frame, w) == 4);
KEK_STATIC_ASSERT_DECL(ksf_frame_pivot, offsetof(KEK_FileSprite_Frame, pivot_x) == 8);
KEK_STATIC_ASSERT_DECL(ksf_frame_flags, offsetof(KEK_FileSprite_Frame, flags) == 12);

KEK_STATIC_ASSERT_DECL(ksf_clip_size, sizeof(KEK_FileSprite_Clip) == 32);
KEK_STATIC_ASSERT_DECL(ksf_clip_first_frame, offsetof(KEK_FileSprite_Clip, first_frame) == 16);
KEK_STATIC_ASSERT_DECL(ksf_clip_frames, offsetof(KEK_FileSprite_Clip, frames_count) == 18);
KEK_STATIC_ASSERT_DECL(ksf_clip_fps, offsetof(KEK_FileSprite_Clip, fps) == 20);
KEK_STATIC_ASSERT_DECL(ksf_clip_flags, offsetof(KEK_FileSprite_Clip, flags) == 24);
KEK_STATIC_ASSERT_DECL(ksf_clip_directions, offsetof(KEK_FileSprite_Clip, directions) == 25);
KEK_STATIC_ASSERT_DECL(ksf_clip_first_event, offsetof(KEK_FileSprite_Clip, first_event) == 26);
KEK_STATIC_ASSERT_DECL(ksf_clip_events, offsetof(KEK_FileSprite_Clip, events_count) == 28);
KEK_STATIC_ASSERT_DECL(ksf_clip_name_fits, sizeof(((KEK_FileSprite_Clip*)0)->name) == KEK_ANIM_NAME);

KEK_STATIC_ASSERT_DECL(ksf_event_size, sizeof(KEK_FileSprite_Event) == 20);
KEK_STATIC_ASSERT_DECL(ksf_event_frame, offsetof(KEK_FileSprite_Event, frame) == 16);
KEK_STATIC_ASSERT_DECL(ksf_event_name_fits, sizeof(((KEK_FileSprite_Event*)0)->name) == KEK_ANIM_NAME);
KEK_STATIC_ASSERT_DECL(ksf_sprite_name_fits, sizeof(((KEK_FileSprite_Sprite*)0)->name) == KEK_ANIM_NAME);

/* Why a load failed, as docs/formats.md lists the refusals. */
typedef enum KEK_FileSpriteError {
    KEK_FILESPRITE_OK = 0,
    KEK_FILESPRITE_NO_FILE,     /* no engine, provider, path or file, or one that cannot be opened */
    KEK_FILESPRITE_TRUNCATED,   /* the file ends before what its counts say */
    KEK_FILESPRITE_BAD_HEADER,  /* magic, version, a count of sprites that is none or too many, an atlas
                                   that is not a power of two between 4 and 1024, an atlas path with no
                                   NUL or none */
    KEK_FILESPRITE_TOO_MANY,    /* more frames, clips or events in all than the set has room for */
    KEK_FILESPRITE_BAD_SPRITE,  /* a name that is empty, has no NUL or is taken, a size that is not a
                                   number above 0 and at most 4096, or no frames */
    KEK_FILESPRITE_BAD_FRAME,   /* a rectangle off the 4-pixel grid, empty or outside the atlas, or a
                                   pivot outside it */
    KEK_FILESPRITE_BAD_CLIP,    /* a name with no NUL, no steps, views other than 1 or 8, frames or
                                   events past the sprite's, an fps that is not in (0, 1000] */
    KEK_FILESPRITE_BAD_EVENT,   /* a name with no NUL, or a step its clip does not have */
    KEK_FILESPRITE_NO_ATLAS,    /* the atlas does not load as a KIF */
    KEK_FILESPRITE_ATLAS_SIZE   /* the atlas is not the size the file was laid out for */
} KEK_FileSpriteError;

/* Loads a sprite set into *set, which the game owns: its sprites, frames,
   clips and events are copied in, and the atlas it names is loaded by name
   (kek_file_image_load), so it is shared with whatever else loaded that path
   and lives by arena marks, not by this call: take the mark before it, as
   for a level, and a release takes the atlas and leaves the set stale, which
   then draws nothing (kek_sprite.h). The set is cleared to nothing (its
   atlas KEK_TEXTURE_HANDLE_INVALID) first and when the load fails, and the
   arena is left as it was: an atlas the load read and then refused because
   of its size is given back.

   The loader never destroys the atlas, and never keeps the set: a second
   load of the same file into another set shares the atlas. */
KEK_FileSpriteError kek_file_sprite_load(KEK_engine* e, const char* path, KEK_SpriteSet* set);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_SPRITE_H
