#include "kek_brush.h"

#include <float.h>
#include "kek.h"
#include "kek_internal.h"

/* A brush's corners, numbered as the default cube's: bit pattern by position
   rather than by index, see kek_brush_corner_. */
static const uint8_t KEK_BRUSH_CORNER_X_[8] = {0, 0, 1, 1, 0, 0, 1, 1};
static const uint8_t KEK_BRUSH_CORNER_Y_[8] = {0, 1, 1, 0, 0, 1, 1, 0};
static const uint8_t KEK_BRUSH_CORNER_Z_[8] = {0, 0, 0, 0, 1, 1, 1, 1};

/* Two triangles a side, in the order of the KEK_BRUSH_* bits, wound as the
   default cube's faces are: clockwise from outside. */
static const uint8_t KEK_BRUSH_SIDE_FACES_[6][2][3] = {
    {{2, 6, 7}, {2, 7, 3}}, /* +x */
    {{0, 4, 5}, {0, 5, 1}}, /* -x */
    {{6, 2, 1}, {6, 1, 5}}, /* +y */
    {{3, 7, 4}, {3, 4, 0}}, /* -y */
    {{7, 6, 5}, {7, 5, 4}}, /* +z */
    {{2, 3, 0}, {2, 0, 1}}, /* -z */
};

static int kek_brush_valid_(const KEK_Brush* b) {
    const KEK_AABB* box = &b->box;
    /* Written so that NaN fails: a finite min strictly below a finite max. */
    return box->min.x >= -FLT_MAX && box->max.x <= FLT_MAX && box->min.x < box->max.x
        && box->min.y >= -FLT_MAX && box->max.y <= FLT_MAX && box->min.y < box->max.y
        && box->min.z >= -FLT_MAX && box->max.z <= FLT_MAX && box->min.z < box->max.z;
}

static unsigned kek_brush_sides_(const KEK_Brush* b) {
    return b->sides ? (b->sides & KEK_BRUSH_ALL) : KEK_BRUSH_ALL;
}

static KEK_FVec3 kek_brush_corner_(const KEK_AABB* box, int corner) {
    return (KEK_FVec3){
        KEK_BRUSH_CORNER_X_[corner] ? box->max.x : box->min.x,
        KEK_BRUSH_CORNER_Y_[corner] ? box->max.y : box->min.y,
        KEK_BRUSH_CORNER_Z_[corner] ? box->max.z : box->min.z
    };
}

/* World-space planar mapping: the two axes in the side's plane, v running
   down so a texture stands upright on a wall. */
static KEK_FVec2 kek_brush_uv_(KEK_FVec3 p, int side, float repeat) {
    switch (side) {
        case 0: case 1: return (KEK_FVec2){p.z / repeat, -p.y / repeat};
        case 2: case 3: return (KEK_FVec2){p.x / repeat, p.z / repeat};
        default: return (KEK_FVec2){p.x / repeat, -p.y / repeat};
    }
}

KEK_ModelHandle kek_brush_model(KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                KEK_TextureHandle texture, float repeat) {
    int textured;
    unsigned valid = 0, faces = 0, flags;
    uint16_t vert = 0, face = 0;
    size_t mark;
    KEK_FVec3* positions;
    KEK_ModelHandle handle;
    KEK_model* m;

    if (!e || !brushes || count == 0 || count > KEK_BRUSH_MODEL_MAX) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    textured = kek_texture_get(e, texture) != 0;
    if (textured && !(repeat > 0.f && repeat <= FLT_MAX)) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    for (uint16_t i = 0; i < count; ++i) {
        if (kek_brush_valid_(&brushes[i])) {
            unsigned sides = kek_brush_sides_(&brushes[i]);
            ++valid;
            for (int s = 0; s < 6; ++s) {
                faces += (sides >> s) & 1u ? 2u : 0u;
            }
        }
    }
    if (!valid || !faces) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    flags = KEK_MODEL_WIDE_VERTS | KEK_MODEL_FACE_COLORS | (textured ? KEK_MODEL_FACE_UVS : 0u);
    handle = kek_model_create(e, (uint16_t)(valid * 8u), (uint16_t)faces,
                              (uint16_t)(textured ? faces * 3u : 0u), flags);
    m = kek_model_get(e, handle);
    if (!m) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* The float corners only live long enough to be quantised. */
    mark = kek_arena_temp_mark(&e->arena);
    positions = (KEK_FVec3*)kek_arena_temp(&e->arena, (size_t)m->verts_count * sizeof(KEK_FVec3));
    if (!positions) {
        kek_model_destroy(e, handle);
        return KEK_MODEL_HANDLE_INVALID;
    }

    for (uint16_t i = 0; i < count; ++i) {
        const KEK_Brush* b = &brushes[i];
        unsigned sides;
        if (!kek_brush_valid_(b)) {
            continue;
        }
        sides = kek_brush_sides_(b);
        for (int c = 0; c < 8; ++c) {
            positions[vert + c] = kek_brush_corner_(&b->box, c);
        }
        for (int s = 0; s < 6; ++s) {
            if (!((sides >> s) & 1u)) {
                continue;
            }
            for (int t = 0; t < 2; ++t) {
                const uint8_t* tri = KEK_BRUSH_SIDE_FACES_[s][t];
                m->faces[face] = (KEK_model_face){
                    (uint16_t)(vert + tri[0]), (uint16_t)(vert + tri[1]), (uint16_t)(vert + tri[2])
                };
                m->face_colors[face] = b->color;
                if (textured) {
                    uint16_t uv = (uint16_t)(face * 3u);
                    for (int k = 0; k < 3; ++k) {
                        m->uvs[uv + k] = kek_brush_uv_(kek_brush_corner_(&b->box, tri[k]), s, repeat);
                    }
                    m->face_uvs[face] = (KEK_model_face_uv){uv, (uint16_t)(uv + 1u), (uint16_t)(uv + 2u)};
                }
                ++face;
            }
        }
        vert = (uint16_t)(vert + 8u);
    }

    kek_model_quantise(m, positions);
    kek_arena_temp_release(&e->arena, mark);
    m->texture = textured ? texture : KEK_TEXTURE_HANDLE_INVALID;
    m->owns_texture = 0;
    return handle;
}
