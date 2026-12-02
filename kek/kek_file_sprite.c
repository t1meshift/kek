#include <string.h>
#include "kek_file_sprite.h"
#include "kek_file_image.h"
#include "kek_internal.h"

/* The largest pixels_per_metre: art at a pixel per 1/4096 of a metre is
   already finer than anything a 320x200 frame can show. */
#define KEK_FILE_SPRITE_PPM_MAX 4096.f

static int kek_file_sprite_read_(KEK_AssetStream* stream, void* out, size_t size) {
    return size > 0 && kek_asset_read(stream, out, size) == size;
}

/* A name field: NUL-terminated within its 16 bytes. */
static int kek_file_sprite_name_ok_(const char name[16]) {
    return memchr(name, '\0', 16) != 0;
}

static int kek_file_sprite_finite_(float v) {
    return v == v && v - v == 0.f;
}

static int kek_file_sprite_pow2_(uint16_t v) {
    return v >= 4u && v <= 1024u && (v & (v - 1u)) == 0u;
}

/* One sprite's frames, clips and events after its header, into the set's
   tables from where the set's counts stand; its def is filled in and the
   counts moved on only when all of it is good. */
static KEK_FileSpriteError kek_file_sprite_read_sprite_(KEK_AssetStream* stream, KEK_SpriteSet* set,
                                                        const KEK_FileSprite_Sprite* in) {
    KEK_SpriteDef* def = &set->sprites[set->sprites_count];
    const uint16_t frame0 = set->frames_count, clip0 = set->clips_count, event0 = set->events_count;

    if (!kek_file_sprite_name_ok_(in->name) || in->name[0] == '\0'
        || !(kek_file_sprite_finite_(in->pixels_per_metre) && in->pixels_per_metre > 0.f
             && in->pixels_per_metre <= KEK_FILE_SPRITE_PPM_MAX)
        || in->frames_count == 0) {
        return KEK_FILESPRITE_BAD_SPRITE;
    }
    for (uint16_t i = 0; i < set->sprites_count; ++i) {
        if (strncmp(set->sprites[i].name, in->name, KEK_ANIM_NAME) == 0) {
            return KEK_FILESPRITE_BAD_SPRITE;
        }
    }
    if (in->frames_count > KEK_SPRITE_FRAMES_MAX - frame0 || in->clips_count > KEK_SPRITE_CLIPS_MAX - clip0
        || in->events_count > KEK_SPRITE_EVENTS_MAX - event0) {
        return KEK_FILESPRITE_TOO_MANY;
    }

    for (uint16_t i = 0; i < in->frames_count; ++i) {
        KEK_FileSprite_Frame f;
        KEK_SpriteFrame* out = &set->frames[frame0 + i];

        if (!kek_file_sprite_read_(stream, &f, sizeof f)) {
            return KEK_FILESPRITE_TRUNCATED;
        }
        /* The 4-pixel grid is for a later atlas of half the size, which
           divides every rectangle by two and then by two again. */
        if (f.w == 0 || f.h == 0 || ((f.x | f.y | f.w | f.h) & 3u) != 0
            || (uint32_t)f.x + f.w > set->atlas_width || (uint32_t)f.y + f.h > set->atlas_height
            || f.pivot_x < 0 || f.pivot_x > (int)f.w || f.pivot_y < 0 || f.pivot_y > (int)f.h) {
            return KEK_FILESPRITE_BAD_FRAME;
        }
        out->x = f.x;
        out->y = f.y;
        out->w = f.w;
        out->h = f.h;
        out->pivot_x = f.pivot_x;
        out->pivot_y = f.pivot_y;
        out->flags = (uint8_t)(f.flags & KEK_FILESPRITE_MIRROR ? KEK_SPRITE_FRAME_MIRROR : 0u);
    }

    for (uint16_t i = 0; i < in->clips_count; ++i) {
        KEK_FileSprite_Clip c;
        KEK_AnimClip* out = &set->clips[clip0 + i];

        if (!kek_file_sprite_read_(stream, &c, sizeof c)) {
            return KEK_FILESPRITE_TRUNCATED;
        }
        if (!kek_file_sprite_name_ok_(c.name) || c.frames_count == 0
            || (c.directions != 1 && c.directions != KEK_SPRITE_DIRECTIONS)
            || (uint32_t)c.first_frame + (uint32_t)c.frames_count * c.directions > in->frames_count
            || !(c.fps > 0.f && c.fps <= 1000.f)
            || (uint32_t)c.first_event + c.events_count > in->events_count) {
            return KEK_FILESPRITE_BAD_CLIP;
        }
        memcpy(out->name, c.name, sizeof out->name);
        out->first_frame = c.first_frame;
        out->frames_count = c.frames_count;
        out->fps = c.fps;
        out->flags = (uint8_t)(c.flags & KEK_FILESPRITE_CLIP_LOOP ? KEK_ANIM_CLIP_LOOP : 0u);
        out->first_event = c.first_event;
        out->events_count = c.events_count;
        set->directions[clip0 + i] = c.directions;
    }

    for (uint16_t i = 0; i < in->events_count; ++i) {
        KEK_FileSprite_Event ev;

        if (!kek_file_sprite_read_(stream, &ev, sizeof ev)) {
            return KEK_FILESPRITE_TRUNCATED;
        }
        if (!kek_file_sprite_name_ok_(ev.name)) {
            return KEK_FILESPRITE_BAD_EVENT;
        }
        memcpy(set->events[event0 + i].name, ev.name, sizeof ev.name);
        set->events[event0 + i].frame = ev.frame;
    }
    /* An event is on a step its clip has. */
    for (uint16_t i = 0; i < in->clips_count; ++i) {
        const KEK_AnimClip* c = &set->clips[clip0 + i];
        for (uint16_t j = 0; j < c->events_count; ++j) {
            if (set->events[event0 + c->first_event + j].frame >= c->frames_count) {
                return KEK_FILESPRITE_BAD_EVENT;
            }
        }
    }

    memcpy(def->name, in->name, sizeof def->name);
    def->pixels_per_metre = in->pixels_per_metre;
    def->flags = (uint8_t)(in->flags & KEK_FILESPRITE_FACING ? KEK_SPRITE_DEF_FACING : 0u);
    def->first_frame = frame0;
    def->frames_count = in->frames_count;
    def->first_clip = clip0;
    def->clips_count = in->clips_count;
    def->first_event = event0;
    def->events_count = in->events_count;
    set->frames_count = (uint16_t)(frame0 + in->frames_count);
    set->clips_count = (uint16_t)(clip0 + in->clips_count);
    set->events_count = (uint16_t)(event0 + in->events_count);
    ++set->sprites_count;
    return KEK_FILESPRITE_OK;
}

static KEK_FileSpriteError kek_file_sprite_load_(KEK_engine* e, KEK_AssetStream* stream, KEK_SpriteSet* set) {
    KEK_FileSprite_Header hdr;
    char atlas_name[256];
    KEK_ArenaMark mark;
    KEK_TextureHandle atlas;
    const KEK_texture* texture;
    uint16_t sprites;

    if (!kek_file_sprite_read_(stream, &hdr, sizeof hdr)) {
        return KEK_FILESPRITE_TRUNCATED;
    }
    if (memcmp(hdr.magic, "KSPR", 4) != 0 || hdr.version != 1 || hdr.sprites_count == 0
        || hdr.sprites_count > KEK_SPRITE_SPRITES_MAX || !kek_file_sprite_pow2_(hdr.atlas_width)
        || !kek_file_sprite_pow2_(hdr.atlas_height) || hdr.atlas_name_size < 2) {
        return KEK_FILESPRITE_BAD_HEADER;
    }
    if (!kek_file_sprite_read_(stream, atlas_name, hdr.atlas_name_size)) {
        return KEK_FILESPRITE_TRUNCATED;
    }
    if (atlas_name[hdr.atlas_name_size - 1] != '\0' || atlas_name[0] == '\0') {
        return KEK_FILESPRITE_BAD_HEADER;
    }
    set->atlas_width = hdr.atlas_width;
    set->atlas_height = hdr.atlas_height;
    set->transparent = hdr.transparent;

    sprites = hdr.sprites_count;
    for (uint16_t i = 0; i < sprites; ++i) {
        KEK_FileSprite_Sprite s;
        KEK_FileSpriteError error;

        if (!kek_file_sprite_read_(stream, &s, sizeof s)) {
            return KEK_FILESPRITE_TRUNCATED;
        }
        error = kek_file_sprite_read_sprite_(stream, set, &s);
        if (error != KEK_FILESPRITE_OK) {
            return error;
        }
    }

    /* Last, so that every refusal above is made before the arena is touched.
       The atlas is shared by name; one that was not there before and is not
       what the file was laid out for is given back by releasing to a mark
       taken before it. */
    mark = kek_arena_mark(e);
    atlas = kek_file_image_load(e, atlas_name);
    texture = kek_texture_get(e, atlas);
    if (!texture) {
        return KEK_FILESPRITE_NO_ATLAS;
    }
    if (texture->width != hdr.atlas_width || texture->height != hdr.atlas_height) {
        kek_arena_release(e, mark);
        return KEK_FILESPRITE_ATLAS_SIZE;
    }
    set->atlas = atlas;
    return KEK_FILESPRITE_OK;
}

KEK_FileSpriteError kek_file_sprite_load(KEK_engine* e, const char* path, KEK_SpriteSet* set) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileSpriteError error;

    if (!set) {
        return KEK_FILESPRITE_NO_FILE;
    }
    memset(set, 0, sizeof(*set));
    if (!e || !path || !e->assets || !e->assets->stat(e->assets, path, &info)
        || !e->assets->open(e->assets, path, &stream)) {
        return KEK_FILESPRITE_NO_FILE;
    }
    error = kek_file_sprite_load_(e, &stream, set);
    kek_asset_close(&stream);
    if (error != KEK_FILESPRITE_OK) {
        memset(set, 0, sizeof(*set));
    }
    return error;
}
