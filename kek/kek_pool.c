#include <stdint.h>
#include <string.h>
#include "kek.h"
#include "kek_internal.h"
#include "kek_pool.h"
#include "kek_model.h"
#include "kek_texture.h"

static KEK_ModelHandle kek_pool_make_model_handle(uint16_t index, uint16_t generation) {
    return ((uint32_t)generation << 16) | ((uint32_t)index + 1u);
}

static KEK_TextureHandle kek_pool_make_texture_handle(uint16_t index, uint16_t generation) {
    return ((uint32_t)generation << 16) | ((uint32_t)index + 1u);
}

static uint16_t kek_pool_model_index(KEK_ModelHandle handle) {
    return (uint16_t)((handle & 0xFFFFu) - 1u);
}

static uint16_t kek_pool_texture_index(KEK_TextureHandle handle) {
    return (uint16_t)((handle & 0xFFFFu) - 1u);
}

static uint16_t kek_pool_generation(uint32_t handle) {
    return (uint16_t)(handle >> 16);
}

/* A model's arrays, one after another in one block, each on an alignment
   boundary. Offsets into the block; absent arrays take no room. Every count
   is 16 bits, so no size here comes near wrapping. */
typedef struct KEK_ModelLayout_ {
    size_t faces;
    size_t colors;
    size_t uvs;
    size_t face_uvs;
    size_t frames;
    size_t clips;
    size_t events;
    size_t tags;
    size_t tag_frames;
    size_t shades;
    size_t total;
} KEK_ModelLayout_;

static size_t kek_pool_array_size_(size_t count, size_t element) {
    return KEK_MEMORY_ROUND_(count * element);
}

/* Counts are 16 bits; the vertex array of an animated model is frames times
   vertices, under 2^32, so nothing here wraps a size_t of 32 bits. */
static void kek_pool_model_layout_(uint16_t verts_count, uint16_t faces_count, uint16_t uvs_count, unsigned flags,
                                   uint16_t frames_count, uint16_t clips_count, uint16_t events_count,
                                   uint16_t tags_count, KEK_ModelLayout_* out) {
    int has_uvs = (flags & KEK_MODEL_FACE_UVS) != 0;
    size_t vertex = (flags & KEK_MODEL_WIDE_VERTS) ? sizeof(KEK_model_vertex_wide) : sizeof(KEK_model_vertex);

    out->faces = kek_pool_array_size_((size_t)verts_count * frames_count, vertex);
    out->colors = out->faces + kek_pool_array_size_(faces_count, sizeof(KEK_model_face));
    out->uvs = out->colors + ((flags & KEK_MODEL_FACE_COLORS) ? kek_pool_array_size_(faces_count, 1u) : 0);
    out->face_uvs = out->uvs + (has_uvs ? kek_pool_array_size_(uvs_count, sizeof(KEK_FVec2)) : 0);
    out->frames = out->face_uvs + (has_uvs ? kek_pool_array_size_(faces_count, sizeof(KEK_model_face_uv)) : 0);
    out->clips = out->frames + (frames_count > 1 ? kek_pool_array_size_(frames_count, sizeof(KEK_model_frame)) : 0);
    out->events = out->clips + kek_pool_array_size_(clips_count, sizeof(KEK_model_clip));
    out->tags = out->events + kek_pool_array_size_(events_count, sizeof(KEK_model_event));
    out->tag_frames = out->tags + kek_pool_array_size_(tags_count, sizeof(KEK_model_tag));
    out->shades = out->tag_frames
                  + kek_pool_array_size_((size_t)tags_count * frames_count, sizeof(KEK_model_tag_frame));
    out->total = out->shades + ((flags & KEK_MODEL_VERTEX_SHADE) ? kek_pool_array_size_(verts_count, 1u) : 0);
}

static int kek_pool_free_model_slot_(const KEK_engine* e, uint16_t* out_index) {
    for (uint16_t i = 0; i < e->model_pool.capacity; ++i) {
        if (!e->model_pool.slots[i].used) {
            *out_index = i;
            return 1;
        }
    }
    return 0;
}

static int kek_pool_free_texture_slot_(const KEK_engine* e, uint16_t* out_index) {
    for (uint16_t i = 0; i < e->texture_pool.capacity; ++i) {
        if (!e->texture_pool.slots[i].used) {
            *out_index = i;
            return 1;
        }
    }
    return 0;
}

/* The slot goes back without its storage: that is the arena's to take, by
   kek_arena_free or by a release. The generation moves on either way, which is
   what makes every handle to what was here stale. */
static void kek_pool_retire_model_slot_(KEK_ModelPoolSlot* slot) {
    memset(&slot->model, 0, sizeof(slot->model));
    slot->model.texture = KEK_TEXTURE_HANDLE_INVALID;
    slot->used = 0;
    slot->generation += 1;
}

static void kek_pool_retire_texture_slot_(KEK_TexturePoolSlot* slot) {
    memset(&slot->texture, 0, sizeof(slot->texture));
    slot->name = 0;
    slot->used = 0;
    slot->generation += 1;
}

int kek_pool_init(KEK_engine* e, uint16_t models, uint16_t textures) {
    KEK_TextureHandle default_texture;
    KEK_ModelHandle default_model;
    KEK_model* mdl;

    e->model_pool.slots = (KEK_ModelPoolSlot*)kek_arena_take(&e->arena, (size_t)models * sizeof(KEK_ModelPoolSlot));
    e->texture_pool.slots = (KEK_TexturePoolSlot*)kek_arena_take(&e->arena, (size_t)textures * sizeof(KEK_TexturePoolSlot));
    e->model_pool.capacity = models;
    e->texture_pool.capacity = textures;
    e->default_texture = KEK_TEXTURE_HANDLE_INVALID;
    e->default_cube_model = KEK_MODEL_HANDLE_INVALID;
    if (!e->model_pool.slots || !e->texture_pool.slots) {
        return 0;
    }

    for (uint16_t i = 0; i < models; ++i) {
        memset(&e->model_pool.slots[i], 0, sizeof(e->model_pool.slots[i]));
        e->model_pool.slots[i].model.texture = KEK_TEXTURE_HANDLE_INVALID;
        e->model_pool.slots[i].generation = 1;
    }
    for (uint16_t i = 0; i < textures; ++i) {
        memset(&e->texture_pool.slots[i], 0, sizeof(e->texture_pool.slots[i]));
        e->texture_pool.slots[i].generation = 1;
    }

    /* Blocks start here, and the defaults are the first of them. Once they
       are in, the floor moves over them too, so no release takes them. */
    e->arena.floor = e->arena.low;
    default_texture = kek_texture_clone(e, &KEK_DEFAULT_TEXTURE);
    default_model = kek_model_clone(e, &KEK_CUBE_MODEL);
    mdl = kek_model_get(e, default_model);
    if (default_texture == KEK_TEXTURE_HANDLE_INVALID || !mdl) {
        return 0;
    }
    /* kek_texture_destroy refuses the default texture, and the default cube
       is never destroyed either. */
    mdl->texture = default_texture;
    e->default_texture = default_texture;
    e->default_cube_model = default_model;
    e->arena.floor = e->arena.low;
    return 1;
}

void kek_pool_release(KEK_engine* e, KEK_ArenaMark mark) {
    for (uint16_t i = 0; i < e->model_pool.capacity; ++i) {
        KEK_ModelPoolSlot* slot = &e->model_pool.slots[i];
        if (slot->used && kek_arena_block_after(slot->block, mark)) {
            kek_pool_retire_model_slot_(slot);
        }
    }

    for (uint16_t i = 0; i < e->texture_pool.capacity; ++i) {
        KEK_TexturePoolSlot* slot = &e->texture_pool.slots[i];
        if (slot->used && kek_arena_block_after(slot->block, mark)) {
            kek_pool_retire_texture_slot_(slot);
        }
    }
}

/* name_size bytes of name, its NUL included, go after the pixels in the same
   block; 0 for a texture without one. */
static KEK_TextureHandle kek_pool_texture_alloc_(KEK_engine* e, uint16_t width, uint16_t height, const char* name,
                                                 size_t name_size) {
    KEK_TexturePoolSlot* slot;
    uint16_t index;
    size_t pixels = (size_t)width * height;
    size_t block;
    uint8_t* data;

    /* pixels is under 2^32 and a name a string in memory, so the sum only
       wraps for a size_t of 32 bits and a name of gigabytes; refused all the
       same. */
    if (!e || name_size > (size_t)-1 - pixels || !kek_pool_free_texture_slot_(e, &index)) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    data = (uint8_t*)kek_arena_alloc(&e->arena, pixels + name_size, &block);
    if (!data) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    memset(data, 0, pixels);

    slot = &e->texture_pool.slots[index];
    slot->texture.data = data;
    slot->texture.width = width;
    slot->texture.height = height;
    slot->name = 0;
    if (name_size) {
        memcpy(data + pixels, name, name_size);
        slot->name = (const char*)(data + pixels);
    }
    slot->block = block;
    slot->used = 1;
    return kek_pool_make_texture_handle(index, slot->generation);
}

KEK_TextureHandle kek_texture_create(KEK_engine* e, uint16_t width, uint16_t height) {
    return kek_pool_texture_alloc_(e, width, height, 0, 0);
}

KEK_TextureHandle kek_pool_texture_create_named(KEK_engine* e, uint16_t width, uint16_t height, const char* name) {
    if (!name || !name[0]) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    return kek_pool_texture_alloc_(e, width, height, name, strlen(name) + 1u);
}

/* A scan of the table and a string compare a slot: once a load, against
   reading a file, and the table holds 64 by default. */
KEK_TextureHandle kek_pool_texture_find(KEK_engine* e, const char* name) {
    if (!e || !name) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    for (uint16_t i = 0; i < e->texture_pool.capacity; ++i) {
        const KEK_TexturePoolSlot* slot = &e->texture_pool.slots[i];
        if (slot->used && slot->name && strcmp(slot->name, name) == 0) {
            return kek_pool_make_texture_handle(i, slot->generation);
        }
    }
    return KEK_TEXTURE_HANDLE_INVALID;
}

KEK_TextureHandle kek_texture_clone(KEK_engine* e, const KEK_texture* source) {
    KEK_TextureHandle handle;
    KEK_texture* texture;

    if (!source || !source->data) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    handle = kek_texture_create(e, source->width, source->height);
    texture = kek_texture_get(e, handle);
    if (!texture) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    memcpy(texture->data, source->data, (size_t)source->width * source->height);
    return handle;
}

KEK_texture* kek_texture_get(KEK_engine* e, KEK_TextureHandle handle) {
    KEK_TexturePoolSlot* slot;
    uint16_t index;

    if (!e || handle == KEK_TEXTURE_HANDLE_INVALID) {
        return 0;
    }

    index = kek_pool_texture_index(handle);
    if (index >= e->texture_pool.capacity) {
        return 0;
    }

    slot = &e->texture_pool.slots[index];
    if (!slot->used || slot->generation != kek_pool_generation(handle)) {
        return 0;
    }

    return &slot->texture;
}

void kek_pool_texture_discard(KEK_engine* e, KEK_TextureHandle handle) {
    KEK_TexturePoolSlot* slot;

    if (!e || handle == e->default_texture || (e->target_active && handle == e->target_handle)
        || !kek_texture_get(e, handle)) {
        return;
    }

    slot = &e->texture_pool.slots[kek_pool_texture_index(handle)];
    kek_arena_free(&e->arena, slot->block);
    kek_pool_retire_texture_slot_(slot);
}

/* A named texture is refused: whoever else loaded the same path holds this
   handle too, and nothing here can know who that is. */
void kek_texture_destroy(KEK_engine* e, KEK_TextureHandle handle) {
    if (!e || !kek_texture_get(e, handle) || e->texture_pool.slots[kek_pool_texture_index(handle)].name) {
        return;
    }
    kek_pool_texture_discard(e, handle);
}

KEK_ModelHandle kek_model_create(KEK_engine* e, uint16_t verts_count, uint16_t faces_count, uint16_t uvs_count,
                                 unsigned flags) {
    return kek_model_create_animated(e, verts_count, faces_count, uvs_count, flags, 1, 0, 0, 0);
}

KEK_ModelHandle kek_model_create_animated(KEK_engine* e, uint16_t verts_count, uint16_t faces_count,
                                          uint16_t uvs_count, unsigned flags, uint16_t frames_count,
                                          uint16_t clips_count, uint16_t events_count, uint16_t tags_count) {
    KEK_ModelPoolSlot* slot;
    KEK_ModelLayout_ layout;
    KEK_model* mdl;
    uint16_t index;
    size_t block;
    unsigned char* data;
    int has_uvs = (flags & KEK_MODEL_FACE_UVS) != 0;

    if (!e || frames_count == 0 || tags_count > KEK_MODEL_TAGS_MAX || !kek_pool_free_model_slot_(e, &index)) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    kek_pool_model_layout_(verts_count, faces_count, uvs_count, flags, frames_count, clips_count, events_count,
                           tags_count, &layout);
    data = (unsigned char*)kek_arena_alloc(&e->arena, layout.total, &block);
    if (!data) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    memset(data, 0, layout.total);

    slot = &e->model_pool.slots[index];
    mdl = &slot->model;
    /* Every offset in the layout is on an alignment boundary, and so is the
       block, which is what makes these casts sound. */
    if (flags & KEK_MODEL_WIDE_VERTS) {
        mdl->verts = 0;
        mdl->verts_wide = (KEK_model_vertex_wide*)data;
    } else {
        mdl->verts = (KEK_model_vertex*)data;
        mdl->verts_wide = 0;
    }
    mdl->scale = (KEK_FVec3){ 0.f, 0.f, 0.f };
    mdl->offset = (KEK_FVec3){ 0.f, 0.f, 0.f };
    mdl->faces = (KEK_model_face*)(data + layout.faces);
    mdl->face_colors = (flags & KEK_MODEL_FACE_COLORS) ? data + layout.colors : 0;
    mdl->uvs = has_uvs ? (KEK_FVec2*)(data + layout.uvs) : 0;
    mdl->face_uvs = has_uvs ? (KEK_model_face_uv*)(data + layout.face_uvs) : 0;
    mdl->texture = KEK_TEXTURE_HANDLE_INVALID;
    mdl->verts_count = verts_count;
    mdl->faces_count = faces_count;
    mdl->colors_count = (flags & KEK_MODEL_FACE_COLORS) ? faces_count : 0;
    mdl->uvs_count = has_uvs ? uvs_count : 0;
    mdl->face_uvs_count = has_uvs ? faces_count : 0;
    mdl->frames_count = frames_count;
    mdl->frames = frames_count > 1 ? (KEK_model_frame*)(data + layout.frames) : 0;
    mdl->clips = clips_count ? (KEK_model_clip*)(data + layout.clips) : 0;
    mdl->clips_count = clips_count;
    mdl->events = events_count ? (KEK_model_event*)(data + layout.events) : 0;
    mdl->events_count = events_count;
    mdl->tags = tags_count ? (KEK_model_tag*)(data + layout.tags) : 0;
    mdl->tag_frames = tags_count ? (KEK_model_tag_frame*)(data + layout.tag_frames) : 0;
    mdl->tags_count = tags_count;
    mdl->shades = (flags & KEK_MODEL_VERTEX_SHADE) ? data + layout.shades : 0;
    slot->block = block;
    slot->used = 1;
    return kek_pool_make_model_handle(index, slot->generation);
}

KEK_ModelHandle kek_model_clone(KEK_engine* e, const KEK_model* source) {
    KEK_ModelHandle handle;
    KEK_model* mdl;
    unsigned flags = 0;
    uint16_t colors_count, face_uvs_count, uvs_count, frames_count, clips_count, events_count, tags_count;

    if (!source || (!source->verts && !source->verts_wide) || !source->faces) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    if (source->verts_wide) {
        flags |= KEK_MODEL_WIDE_VERTS;
    }
    colors_count = source->face_colors ? source->colors_count : 0;
    face_uvs_count = source->face_uvs && source->uvs ? source->face_uvs_count : 0;
    uvs_count = face_uvs_count > 0 ? source->uvs_count : 0;
    /* Every per-face array is sized by faces_count, here and in the source. */
    if (colors_count > source->faces_count || face_uvs_count > source->faces_count) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    if (colors_count > 0) {
        flags |= KEK_MODEL_FACE_COLORS;
    }
    if (face_uvs_count > 0) {
        flags |= KEK_MODEL_FACE_UVS;
    }
    if (source->shades) {
        flags |= KEK_MODEL_VERTEX_SHADE;
    }

    /* A clone has the source's frames, clips and events; a hand-built source
       without frames has the one. */
    frames_count = source->frames_count && source->frames ? source->frames_count : 1;
    clips_count = source->clips ? source->clips_count : 0;
    events_count = source->events ? source->events_count : 0;
    /* Tags need both arrays; a count past the limit is refused by the create. */
    tags_count = source->tags && source->tag_frames ? source->tags_count : 0;
    handle = kek_model_create_animated(e, source->verts_count, source->faces_count, uvs_count, flags,
                                       frames_count, clips_count, events_count, tags_count);
    mdl = kek_model_get(e, handle);
    if (!mdl) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (source->verts_wide) {
        memcpy(mdl->verts_wide, source->verts_wide,
               sizeof(mdl->verts_wide[0]) * source->verts_count * frames_count);
    } else {
        memcpy(mdl->verts, source->verts, sizeof(mdl->verts[0]) * source->verts_count * frames_count);
    }
    if (frames_count > 1) {
        memcpy(mdl->frames, source->frames, sizeof(mdl->frames[0]) * frames_count);
    }
    if (clips_count) {
        memcpy(mdl->clips, source->clips, sizeof(mdl->clips[0]) * clips_count);
    }
    if (events_count) {
        memcpy(mdl->events, source->events, sizeof(mdl->events[0]) * events_count);
    }
    if (tags_count) {
        memcpy(mdl->tags, source->tags, sizeof(mdl->tags[0]) * tags_count);
        memcpy(mdl->tag_frames, source->tag_frames, sizeof(mdl->tag_frames[0]) * tags_count * frames_count);
    }
    memcpy(mdl->faces, source->faces, sizeof(mdl->faces[0]) * source->faces_count);
    mdl->scale = source->scale;
    mdl->offset = source->offset;
    if (colors_count > 0) {
        memcpy(mdl->face_colors, source->face_colors, colors_count);
    }
    if (face_uvs_count > 0) {
        memcpy(mdl->uvs, source->uvs, sizeof(mdl->uvs[0]) * uvs_count);
        memcpy(mdl->face_uvs, source->face_uvs, sizeof(mdl->face_uvs[0]) * face_uvs_count);
    }
    if (source->shades) {
        memcpy(mdl->shades, source->shades, source->verts_count);
    }
    mdl->colors_count = colors_count;
    mdl->face_uvs_count = face_uvs_count;
    /* The same texture: a model never destroys one, so sharing it is safe. */
    mdl->texture = source->texture;
    return handle;
}

KEK_model* kek_model_get(KEK_engine* e, KEK_ModelHandle handle) {
    KEK_ModelPoolSlot* slot;
    uint16_t index;

    if (!e || handle == KEK_MODEL_HANDLE_INVALID) {
        return 0;
    }

    index = kek_pool_model_index(handle);
    if (index >= e->model_pool.capacity) {
        return 0;
    }

    slot = &e->model_pool.slots[index];
    if (!slot->used || slot->generation != kek_pool_generation(handle)) {
        return 0;
    }

    return &slot->model;
}

void kek_model_destroy(KEK_engine* e, KEK_ModelHandle handle) {
    KEK_ModelPoolSlot* slot;

    if (!e || handle == e->default_cube_model || !kek_model_get(e, handle)) {
        return;
    }

    slot = &e->model_pool.slots[kek_pool_model_index(handle)];
    kek_arena_free(&e->arena, slot->block);
    kek_pool_retire_model_slot_(slot);
}

KEK_TextureHandle kek_default_texture_handle(KEK_engine* e) {
    if (!e) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    return e->default_texture;
}

KEK_ModelHandle kek_default_cube_model_handle(KEK_engine* e) {
    if (!e) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    return e->default_cube_model;
}
