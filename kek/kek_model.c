#include <stddef.h>
#include "kek_model.h"
#include "kek_math.h"
#include "kek_texture.h"

/* The unit cube around the origin: every corner is at one end of the box or
   the other, so quantising loses nothing. */
static KEK_model_vertex kek_cube_verts_[] = {
    {  0,   0,   0},
    {  0, 255,   0},
    {255, 255,   0},
    {255,   0,   0},
    {  0,   0, 255},
    {  0, 255, 255},
    {255, 255, 255},
    {255,   0, 255}
};

static KEK_model_face kek_cube_faces_[] = {
    {2, 6, 7},
    {2, 7, 3},

    {0, 4, 5},
    {0, 5, 1},

    {6, 2, 1},
    {6, 1, 5},

    {3, 7, 4},
    {3, 4, 0},

    {7, 6, 5},
    {7, 5, 4},

    {2, 3, 0},
    {2, 0, 1}
};

static uint8_t kek_cube_colors_[] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};

static KEK_FVec2 kek_cube_uvs_[] = {
    {0.f, 0.f},
    {1.f, 0.f},
    {1.f, 1.f},
    {0.f, 1.f}
};

/* Each side's two faces split the texture along its diagonal. */
static KEK_model_face_uv kek_cube_face_uvs_[] = {
    {0, 1, 2}, {0, 2, 3},
    {0, 1, 2}, {0, 2, 3},
    {0, 1, 2}, {0, 2, 3},
    {0, 1, 2}, {0, 2, 3},
    {0, 1, 2}, {0, 2, 3},
    {0, 1, 2}, {0, 2, 3}
};

KEK_model KEK_CUBE_MODEL = {
    .verts = kek_cube_verts_,
    .scale = {1.f / 255.f, 1.f / 255.f, 1.f / 255.f},
    .offset = {-0.5f, -0.5f, -0.5f},
    .faces = kek_cube_faces_,
    .face_colors = kek_cube_colors_,
    .uvs = kek_cube_uvs_,
    .face_uvs = kek_cube_face_uvs_,
    /* Texture handles only exist once a pool does; kek_pool_init hands the
       cloned cube the default texture's handle. */
    .texture = KEK_TEXTURE_HANDLE_INVALID,
    .owns_texture = 0,
    .verts_count = 8,
    .faces_count = 12,
    .colors_count = 12,
    .uvs_count = 4,
    .face_uvs_count = 12
};

/* One axis: the step and the start, from the least and greatest coordinate,
   for steps 0..most. */
static void kek_model_axis_(float least, float greatest, float most, float* out_scale, float* out_offset) {
    float extent = greatest - least;

    *out_offset = least;
    *out_scale = extent > 0.f ? extent / most : 0.f;
}

/* The step nearest value, 0..most, written so that NaN fails the first
   test. Wide steps in double: a float's 24 bits are too few to round a
   position near the top of a large box to the nearest of 65,536 steps.
   Byte steps stay in float, as they always were, so no model a file or a
   game already has moves by a step. */
static uint16_t kek_model_step_(float value, float offset, float scale, float most) {
    double step;

    if (!(scale > 0.f)) {
        return 0;
    }
    if (most > 255.f) {
        step = ((double)value - (double)offset) / (double)scale + 0.5;
    } else {
        /* Through a float variable: on x87 the expression is computed wider,
           and only the assignment rounds it back to what it used to be. */
        float narrow = (value - offset) / scale + 0.5f;
        step = (double)narrow;
    }
    if (!(step >= 0.)) {
        return 0;
    }
    return step >= (double)most ? (uint16_t)most : (uint16_t)step;
}

/* The box around the coordinates that are numbers, one axis at a time, so a
   NaN anywhere — first included — leaves the others' box as it is. */
static void kek_model_extend_(float value, int* found, float* least, float* greatest) {
    if (value != value) {
        return;
    }
    if (!*found) {
        *least = *greatest = value;
        *found = 1;
    } else if (value < *least) {
        *least = value;
    } else if (value > *greatest) {
        *greatest = value;
    }
}

/* 0 in a model built by hand means one frame. */
static uint16_t kek_model_frames_(const KEK_model* model) {
    return model->frames_count ? model->frames_count : 1u;
}

void kek_model_quantise_frame(KEK_model* model, uint16_t frame, const KEK_FVec3* positions) {
    KEK_FVec3 least = {0.f, 0.f, 0.f}, greatest = {0.f, 0.f, 0.f};
    KEK_model_frame box;
    int found_x = 0, found_y = 0, found_z = 0;
    float most;
    size_t base;
    uint16_t i;

    if (!model || !positions || (!model->verts && !model->verts_wide) || frame >= kek_model_frames_(model)
        || (frame > 0 && !model->frames)) {
        return;
    }
    most = model->verts_wide ? 65535.f : 255.f;
    base = (size_t)frame * model->verts_count;

    for (i = 0; i < model->verts_count; ++i) {
        kek_model_extend_(positions[i].x, &found_x, &least.x, &greatest.x);
        kek_model_extend_(positions[i].y, &found_y, &least.y, &greatest.y);
        kek_model_extend_(positions[i].z, &found_z, &least.z, &greatest.z);
    }
    kek_model_axis_(least.x, greatest.x, most, &box.scale.x, &box.offset.x);
    kek_model_axis_(least.y, greatest.y, most, &box.scale.y, &box.offset.y);
    kek_model_axis_(least.z, greatest.z, most, &box.scale.z, &box.offset.z);
    if (frame == 0) {
        model->scale = box.scale;
        model->offset = box.offset;
    }
    if (model->frames) {
        model->frames[frame] = box;
    }

    for (i = 0; i < model->verts_count; ++i) {
        uint16_t x = kek_model_step_(positions[i].x, box.offset.x, box.scale.x, most);
        uint16_t y = kek_model_step_(positions[i].y, box.offset.y, box.scale.y, most);
        uint16_t z = kek_model_step_(positions[i].z, box.offset.z, box.scale.z, most);
        if (model->verts_wide) {
            model->verts_wide[base + i] = (KEK_model_vertex_wide){x, y, z};
        } else {
            model->verts[base + i] = (KEK_model_vertex){(uint8_t)x, (uint8_t)y, (uint8_t)z};
        }
    }
}

void kek_model_quantise(KEK_model* model, const KEK_FVec3* positions) {
    kek_model_quantise_frame(model, 0, positions);
}

KEK_model_frame kek_model_frame_box(const KEK_model* model, uint16_t frame) {
    KEK_model_frame box;
    if (model->frames && frame < kek_model_frames_(model)) {
        return model->frames[frame];
    }
    box.scale = model->scale;
    box.offset = model->offset;
    return box;
}

KEK_FVec3 kek_model_position(const KEK_model* model, uint16_t index) {
    float x, y, z;

    if (model->verts_wide) {
        KEK_model_vertex_wide v = model->verts_wide[index];
        x = (float)v.x;
        y = (float)v.y;
        z = (float)v.z;
    } else {
        KEK_model_vertex v = model->verts[index];
        x = (float)v.x;
        y = (float)v.y;
        z = (float)v.z;
    }
    return (KEK_FVec3){
        model->offset.x + model->scale.x * x,
        model->offset.y + model->scale.y * y,
        model->offset.z + model->scale.z * z
    };
}
