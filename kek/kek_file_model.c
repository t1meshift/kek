#include <string.h>
#include "kek_file_model.h"
#include "kek_file_image.h"
#include "kek_math.h"
#include "kek_pool.h"
#include "kek_internal.h"

/* A zero-size read is a failure, not a trivially satisfied success: kek_asset_read
   returns 0 for a stream with no vtable, and 0 == 0 would report that out_data
   had been filled. Every caller already guards its count, so this refuses a call
   that should not happen rather than changing one that does. */
static int kek_file_model_read_exact(KEK_AssetStream* stream, void* out_data, size_t size) {
    return size > 0 && kek_asset_read(stream, out_data, size) == size;
}

/* Reads past count records the model has no use for. Read rather than seek:
   a short file then fails here, as it would reading them, and a stream without
   seek still loads. */
static int kek_file_model_skip_normals(KEK_AssetStream* stream, uint16_t count) {
    KEK_FileModel_Normal scratch[16];

    while (count > 0) {
        uint16_t n = count < 16u ? count : 16u;
        if (!kek_file_model_read_exact(stream, scratch, sizeof(scratch[0]) * n)) {
            return 0;
        }
        count = (uint16_t)(count - n);
    }
    return 1;
}

/* A name field: NUL-terminated within its 16 bytes. */
static int kek_file_model_name_ok_(const char name[16]) {
    return memchr(name, '\0', 16) != 0;
}

/* Version 2's tail: frames 1 onward, then clips, then events, into a model
   made with room for them. vertices is the staging for one frame's floats,
   already used for frame 0. Clips must lie within the frames and their
   events within the events, with every event on a frame of its clip; fps
   above 0 and at most 1000, finite. A version 1 file has one frame and no
   clips, and this reads nothing. */
static int kek_file_model_read_animation_(KEK_AssetStream* stream, KEK_model* m,
                                          const KEK_FileModel_AnimHeader* anim, KEK_FileModel_Vertex* vertices) {
    for (uint16_t f = 1; f < anim->frames_count; ++f) {
        if (!kek_file_model_read_exact(stream, vertices, sizeof(vertices[0]) * m->verts_count)) {
            return 0;
        }
        kek_model_quantise_frame(m, f, vertices);
    }
    for (uint16_t i = 0; i < anim->clips_count; ++i) {
        KEK_FileModel_Clip c;
        KEK_model_clip* out = &m->clips[i];
        if (!kek_file_model_read_exact(stream, &c, sizeof(c)) || !kek_file_model_name_ok_(c.name)
            || c.frames_count == 0 || (uint32_t)c.first_frame + c.frames_count > anim->frames_count
            || !(c.fps > 0.f && c.fps <= 1000.f)
            || (uint32_t)c.first_event + c.events_count > anim->events_count) {
            return 0;
        }
        memcpy(out->name, c.name, sizeof(out->name));
        out->first_frame = c.first_frame;
        out->frames_count = c.frames_count;
        out->fps = c.fps;
        out->flags = (uint8_t)(c.flags & KEK_FILEMODEL_CLIP_LOOP ? KEK_MODEL_CLIP_LOOP : 0u);
        out->first_event = c.first_event;
        out->events_count = c.events_count;
    }
    for (uint16_t i = 0; i < anim->events_count; ++i) {
        KEK_FileModel_Event ev;
        if (!kek_file_model_read_exact(stream, &ev, sizeof(ev)) || !kek_file_model_name_ok_(ev.name)) {
            return 0;
        }
        memcpy(m->events[i].name, ev.name, sizeof(m->events[i].name));
        m->events[i].frame = ev.frame;
    }
    for (uint16_t i = 0; i < anim->clips_count; ++i) {
        const KEK_model_clip* c = &m->clips[i];
        for (uint16_t j = 0; j < c->events_count; ++j) {
            if (m->events[c->first_event + j].frame >= c->frames_count) {
                return 0;
            }
        }
    }
    return 1;
}

/* The file is staged whole before any of it reaches the model, because it has
   to be validated — face indices against the vertex count, UV indices against
   the UV count — first. The staging is temporaries off the top of the arena,
   sized by the header: kek_file_model_load takes a mark before this runs and
   releases to it after, on every path out. The texture load nested in here
   takes its pixels from the low end and never touches them. */
static KEK_ModelHandle kek_file_model_load_(KEK_engine *e, const char *path) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileModel_Header hdr;
    KEK_FileModel_AnimHeader anim = {1, 0, 0, 0};
    KEK_ModelHandle model_handle;
    KEK_model* out_model;
    KEK_FileModel_Vertex* vertices;
    KEK_FileModel_UV* uvs;
    KEK_FileModel_Face* faces;
    char texture_name[256];
    size_t texture_name_size;
    unsigned model_flags = 0;

    if (!e->assets || !path) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (!e->assets->stat(e->assets, path, &info) || info.size < sizeof(hdr)) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (!e->assets->open(e->assets, path, &stream)) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (!kek_file_model_read_exact(&stream, &hdr, sizeof(hdr))) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* No upper limits: every count is a uint16_t, and what the arena cannot
       hold is refused where the staging or the model is taken. */
    if (hdr.magic[0] != 'K' || hdr.magic[1] != 'M' || hdr.magic[2] != 'D' || hdr.magic[3] != 'L' ||
        (hdr.version != 1 && hdr.version != 2) ||
        hdr.vertices_count == 0 || hdr.faces_count == 0) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }
    if (hdr.version == 2 &&
        (!kek_file_model_read_exact(&stream, &anim, sizeof(anim)) || anim.frames_count == 0)) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    vertices = (KEK_FileModel_Vertex*)kek_arena_temp(&e->arena, sizeof(vertices[0]) * hdr.vertices_count);
    uvs = (KEK_FileModel_UV*)kek_arena_temp(&e->arena, sizeof(uvs[0]) * hdr.uv_count);
    faces = (KEK_FileModel_Face*)kek_arena_temp(&e->arena, sizeof(faces[0]) * hdr.faces_count);
    if (!vertices || !uvs || !faces) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    texture_name_size = hdr.texture_name_size;
    if (texture_name_size > 0) {
        if (texture_name_size > sizeof(texture_name)) {
            kek_asset_close(&stream);
            return KEK_MODEL_HANDLE_INVALID;
        }
        if (!kek_file_model_read_exact(&stream, texture_name, texture_name_size)) {
            kek_asset_close(&stream);
            return KEK_MODEL_HANDLE_INVALID;
        }
        if (texture_name[texture_name_size - 1] != '\0') {
            kek_asset_close(&stream);
            return KEK_MODEL_HANDLE_INVALID;
        }
    }

    if (!kek_file_model_read_exact(&stream, vertices, sizeof(vertices[0]) * hdr.vertices_count)) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* Normals are in the format for smooth shading, which the engine does not
       do: their indices are still checked below, but the normals themselves
       are not kept. */
    if (!kek_file_model_skip_normals(&stream, hdr.normals_count)) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (hdr.uv_count > 0 &&
        !kek_file_model_read_exact(&stream, uvs, sizeof(uvs[0]) * hdr.uv_count)) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    if (!kek_file_model_read_exact(&stream, faces, sizeof(faces[0]) * hdr.faces_count)) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* The UVs are kept as the file has them, all uv_count of them, and each
       face keeps its three indices into them. */
    if ((hdr.flags & KEK_FILEMODEL_HAS_FACE_COLORS) != 0) {
        model_flags |= KEK_MODEL_FACE_COLORS;
    }
    if ((hdr.flags & KEK_FILEMODEL_HAS_TEXTURE) != 0) {
        model_flags |= KEK_MODEL_FACE_UVS;
    }
    model_handle = kek_model_create_animated(e, hdr.vertices_count, hdr.faces_count, hdr.uv_count, model_flags,
                                             anim.frames_count, anim.clips_count, anim.events_count);
    out_model = kek_model_get(e, model_handle);
    if (model_handle == KEK_MODEL_HANDLE_INVALID || !out_model) {
        kek_asset_close(&stream);
        return KEK_MODEL_HANDLE_INVALID;
    }

    kek_model_quantise(out_model, vertices);
    out_model->colors_count = 0;
    out_model->face_uvs_count = 0;
    out_model->texture = KEK_TEXTURE_HANDLE_INVALID;
    out_model->owns_texture = 0;

    for (uint16_t i = 0; i < hdr.faces_count; ++i) {
        for (uint16_t j = 0; j < 3; ++j) {
            if (faces[i].v[j].vertex >= hdr.vertices_count) {
                kek_asset_close(&stream);
                kek_model_destroy(e, model_handle);
                return KEK_MODEL_HANDLE_INVALID;
            }
            if ((hdr.flags & KEK_FILEMODEL_HAS_TEXTURE) != 0 &&
                faces[i].v[j].uv != KEK_FILEMODEL_INDEX_NONE &&
                faces[i].v[j].uv >= hdr.uv_count) {
                kek_asset_close(&stream);
                kek_model_destroy(e, model_handle);
                return KEK_MODEL_HANDLE_INVALID;
            }
            if (faces[i].v[j].normal != KEK_FILEMODEL_INDEX_NONE &&
                faces[i].v[j].normal >= hdr.normals_count) {
                kek_asset_close(&stream);
                kek_model_destroy(e, model_handle);
                return KEK_MODEL_HANDLE_INVALID;
            }
        }

        out_model->faces[i] = (KEK_model_face) {
            .a = faces[i].v[0].vertex,
            .b = faces[i].v[1].vertex,
            .c = faces[i].v[2].vertex
        };
    }

    if ((hdr.flags & KEK_FILEMODEL_HAS_FACE_COLORS) != 0) {
        if (!kek_file_model_read_exact(&stream, out_model->face_colors, hdr.faces_count)) {
            kek_asset_close(&stream);
            kek_model_destroy(e, model_handle);
            return KEK_MODEL_HANDLE_INVALID;
        }
        out_model->colors_count = hdr.faces_count;
    }

    if (!kek_file_model_read_animation_(&stream, out_model, &anim, vertices)) {
        kek_asset_close(&stream);
        kek_model_destroy(e, model_handle);
        return KEK_MODEL_HANDLE_INVALID;
    }

    if ((hdr.flags & KEK_FILEMODEL_HAS_TEXTURE) != 0) {
        KEK_TextureHandle texture_handle;

        if (texture_name_size == 0) {
            kek_asset_close(&stream);
            kek_model_destroy(e, model_handle);
            return KEK_MODEL_HANDLE_INVALID;
        }

        /* KEK_FILEMODEL_INDEX_NONE is KEK_MODEL_UV_NONE, so a corner without
           a UV stays without one. */
        if (hdr.uv_count > 0) {
            memcpy(out_model->uvs, uvs, sizeof(uvs[0]) * hdr.uv_count);
        }
        for (uint16_t i = 0; i < hdr.faces_count; ++i) {
            out_model->face_uvs[i] = (KEK_model_face_uv) {
                .a = faces[i].v[0].uv,
                .b = faces[i].v[1].uv,
                .c = faces[i].v[2].uv
            };
        }
        out_model->face_uvs_count = hdr.faces_count;

        texture_handle = kek_file_image_load(e, texture_name);
        if (texture_handle == KEK_TEXTURE_HANDLE_INVALID) {
            kek_asset_close(&stream);
            kek_model_destroy(e, model_handle);
            return KEK_MODEL_HANDLE_INVALID;
        }
        /* The model loaded this texture, so the model releases it. */
        out_model->texture = texture_handle;
        out_model->owns_texture = 1;
    }

    kek_asset_close(&stream);
    return model_handle;
}

KEK_ModelHandle kek_file_model_load(KEK_engine *e, const char *path) {
    size_t mark;
    KEK_ModelHandle handle;

    if (!e) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    mark = kek_arena_temp_mark(&e->arena);
    handle = kek_file_model_load_(e, path);
    kek_arena_temp_release(&e->arena, mark);
    return handle;
}
