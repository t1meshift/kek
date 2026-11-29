/*
A model as the engine draws it, without a window: load one .kmf (and the .kif
it names), draw it from several sides, write the views as one PNG and print
what the engine made of it. This is the check for a model coming out of
Blender: its own renderer shows a smooth, full-colour, right-handed picture,
which says nothing about how the model looks at 320x200 in 256 colours, flat
shaded, quantised to a byte an axis.

    game_model_view MODEL.kmf [--out PATH] [--views N] [--pitch DEG] [--scale N]
                              [--light X,Y,Z] [--ambient A] [--bg INDEX]

  MODEL.kmf      a path; its texture is looked up in the same directory
  --out PATH     the contact sheet, default model.png
  --views N      views around the model, 1..8, default 8, four to a row; the
                 first looks at its front, the side facing +Z, then every
                 360/N degrees, round to its right (+X) first
  --pitch DEG    camera elevation, default 20; 90 looks straight down
  --scale N      every pixel as an N x N square, default 1
  --light X,Y,Z  where the light travels, default 0.4,-1,0.6 (the template's)
  --ambient A    0..1, default 0.45 (the template's)
  --bg INDEX     palette index behind the model, default 24 (a mid grey)

The camera frames the model's box whatever its size; the box's dimensions
are printed, so scale is read from the numbers, not the picture. Each view is
labelled with where the camera is.
*/
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <kek.h>
#include <kek_2d.h>
#include <kek_3d.h>
#include <kek_file_model.h>
#include <kek_model.h>
#include <kek_texture.h>
#include "platform_assets_fs.h"
#include "png_write.h"

#define MV_W 320
#define MV_H 200
#define MV_MAX_VIEWS 8
#define MV_COLUMNS 4
#define MV_PATH_MAX 1024
#define MV_PI 3.14159265f

/* Room for a large model and a 1024x1024 texture with the loader's staging. */
static unsigned char MV_MEMORY[KEK_MEMORY_SIZE(MV_W, MV_H) + (size_t)4u * 1024u * 1024u];
static KEK_engine MV_ENGINE;
static FS_AssetProvider MV_ASSETS;
static uint8_t MV_SHEET[(size_t)MV_W * MV_COLUMNS * MV_H * 2];
static char MV_ROOT[MV_PATH_MAX];

static int mv_parse_vec3_(const char* s, KEK_FVec3* out) {
    char* end;
    out->x = strtof(s, &end);
    if (*end != ',') return 0;
    out->y = strtof(end + 1, &end);
    if (*end != ',') return 0;
    out->z = strtof(end + 1, &end);
    return *end == '\0';
}

static void mv_usage_(const char* argv0) {
    (void)fprintf(stderr,
                  "usage: %s MODEL.kmf [--out PATH] [--views N] [--pitch DEG] [--scale N]\n"
                  "          [--light X,Y,Z] [--ambient A] [--bg INDEX]\n"
                  "See the comment at the top of model_view.c.\n",
                  argv0);
}

/* The engine applies Euler X, then Y, then Z; a camera that turns by yaw and
   then tilts by pitch needs converting, as in the template's player.c. At
   pitch 0 it looks along (-sin yaw, 0, cos yaw). */
static KEK_FVec3 mv_rotation_(float yaw, float pitch) {
    float cy = cosf(yaw), sy = sinf(yaw);
    float cp = cosf(pitch), sp = sinf(pitch);
    float horizontal = sqrtf(cy * cy + sy * sy * sp * sp);
    return (KEK_FVec3){atan2f(sp, cy * cp), atan2f(sy * cp, horizontal), atan2f(sy * sp, cy)};
}

/* Where a view's camera sits, for its label. A model's front faces +Z (what
   obj_to_kmf --right-handed makes of Blender's front), so its own right is
   +X. Angle 0 is in front; the camera goes round to the model's right first. */
static const char* mv_side_name_(float angle_deg) {
    static const char* names[8] = {
        "front +Z", "front-right", "right +X", "back-right",
        "back -Z", "back-left", "left -X", "front-left"
    };
    int sector = (int)floorf((angle_deg + 22.5f) / 45.f) & 7;
    return names[sector];
}

int main(int argc, char** argv) {
    KEK_engine* e = &MV_ENGINE;
    const char* model_path = NULL;
    const char* out = "model.png";
    const char* name;
    long views = 8;
    float pitch_deg = 20.f;
    long scale = 1;
    KEK_FVec3 light = {0.4f, -1.f, 0.6f};
    float ambient = 0.45f;
    long bg = 24;
    KEK_ModelHandle handle;
    KEK_model* m;
    KEK_texture* tex;
    KEK_FVec3 lo, hi, size, center;
    float radius, distance;
    int rows;
    size_t sheet_w, sheet_h;
    uint8_t rgb[768];
    unsigned textured_faces = 0;

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
            mv_usage_(argv[0]);
            return 0;
        }
        if (arg[0] != '-') {
            model_path = arg;
            continue;
        }
        if (!value) {
            mv_usage_(argv[0]);
            return 2;
        }
        ++i;
        if (!strcmp(arg, "--out")) {
            out = value;
        } else if (!strcmp(arg, "--views")) {
            views = strtol(value, NULL, 10);
        } else if (!strcmp(arg, "--pitch")) {
            pitch_deg = strtof(value, NULL);
        } else if (!strcmp(arg, "--scale")) {
            scale = strtol(value, NULL, 10);
        } else if (!strcmp(arg, "--light")) {
            if (!mv_parse_vec3_(value, &light)) {
                (void)fprintf(stderr, "--light wants X,Y,Z: %s\n", value);
                return 2;
            }
        } else if (!strcmp(arg, "--ambient")) {
            ambient = strtof(value, NULL);
        } else if (!strcmp(arg, "--bg")) {
            bg = strtol(value, NULL, 10);
        } else {
            mv_usage_(argv[0]);
            return 2;
        }
    }
    if (!model_path || views < 1 || views > MV_MAX_VIEWS || scale < 1 || scale > 8 || bg < 0 || bg > 255
        || !(pitch_deg >= -89.f && pitch_deg <= 90.f)) {
        mv_usage_(argv[0]);
        return 2;
    }

    /* The provider glues root and name together: split the path at its last
       separator, so the texture the model names is found beside it. */
    name = strrchr(model_path, '/');
    if (!name) {
        name = strrchr(model_path, '\\');
    }
    if (name) {
        size_t len = (size_t)(name - model_path) + 1;
        if (len >= sizeof MV_ROOT) {
            (void)fprintf(stderr, "path too long\n");
            return 2;
        }
        memcpy(MV_ROOT, model_path, len);
        MV_ROOT[len] = '\0';
        ++name;
    } else {
        MV_ROOT[0] = '\0';
        name = model_path;
    }

    if (!kek_init(e, &(KEK_desc){ .width = MV_W, .height = MV_H }, MV_MEMORY, sizeof MV_MEMORY)) {
        (void)fprintf(stderr, "kek_init failed\n");
        return 1;
    }
    fs_asset_provider_init(&MV_ASSETS, MV_ROOT);
    e->assets = &MV_ASSETS.base;

    handle = kek_file_model_load(e, name);
    m = kek_model_get(e, handle);
    if (!m) {
        (void)fprintf(stderr, "could not load %s: missing, not a KMF, or its texture did not load\n", model_path);
        return 1;
    }
    tex = kek_texture_get(e, m->texture);

    /* The box, from the stored steps, as the engine has it. */
    lo = kek_model_position(m, 0);
    hi = lo;
    for (uint16_t i = 1; i < m->verts_count; ++i) {
        KEK_FVec3 p = kek_model_position(m, i);
        lo.x = p.x < lo.x ? p.x : lo.x;
        lo.y = p.y < lo.y ? p.y : lo.y;
        lo.z = p.z < lo.z ? p.z : lo.z;
        hi.x = p.x > hi.x ? p.x : hi.x;
        hi.y = p.y > hi.y ? p.y : hi.y;
        hi.z = p.z > hi.z ? p.z : hi.z;
    }
    size = (KEK_FVec3){hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    center = (KEK_FVec3){(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    radius = 0.5f * sqrtf(size.x * size.x + size.y * size.y + size.z * size.z);
    if (!(radius > 0.f)) {
        radius = 1.f;
    }
    for (uint16_t i = 0; m->face_uvs && i < m->faces_count; ++i) {
        if (m->face_uvs[i].a != KEK_MODEL_UV_NONE) {
            ++textured_faces;
        }
    }

    (void)printf("model     %s\n", model_path);
    (void)printf("triangles %u\n", (unsigned)m->faces_count);
    (void)printf("vertices  %u\n", (unsigned)m->verts_count);
    (void)printf("uvs       %u (%u faces textured)\n", (unsigned)m->uvs_count, textured_faces);
    (void)printf("colours   %s\n", m->face_colors ? "per face" : "none");
    if (tex) {
        (void)printf("texture   %ux%u%s\n", (unsigned)tex->width, (unsigned)tex->height,
                     ((tex->width & (tex->width - 1u)) || (tex->height & (tex->height - 1u)))
                         ? "  (not powers of two: slow path)" : "");
    } else {
        (void)printf("texture   none\n");
    }
    (void)printf("box       x %.3f..%.3f  y %.3f..%.3f  z %.3f..%.3f\n", lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
    (void)printf("size      %.3f x %.3f x %.3f (x, y, z)\n", size.x, size.y, size.z);
    (void)printf("step      %.4f x %.4f x %.4f (a byte an axis)\n", m->scale.x, m->scale.y, m->scale.z);

    kek_3d_set_light(e, light, ambient);
    kek_3d_set_fog(e, 0.f, 0.f);

    rows = (int)((views + MV_COLUMNS - 1) / MV_COLUMNS);
    sheet_w = (size_t)MV_W * (size_t)(views < MV_COLUMNS ? views : MV_COLUMNS);
    sheet_h = (size_t)MV_H * (size_t)rows;
    memset(MV_SHEET, (int)bg, sizeof MV_SHEET);

    for (long v = 0; v < views; ++v) {
        float angle_deg = 360.f * (float)v / (float)views;
        float angle = angle_deg * MV_PI / 180.f;
        /* The camera sits along (sin a, cos a) from the centre and looks back
           along (-sin a, -cos a): the engine's yaw for that is pi - a. */
        float yaw = MV_PI - angle;
        float pitch = pitch_deg * MV_PI / 180.f;
        KEK_camera camera = KEK_DEFAULT_CAMERA;
        float half_fov = camera.fov * 0.5f * MV_PI / 180.f;
        char label[32];
        size_t ox = (size_t)(v % MV_COLUMNS) * MV_W;
        size_t oy = (size_t)(v / MV_COLUMNS) * MV_H;

        /* Far enough back that the box's sphere fits the view's height:
           the camera's fov is vertical, and at 320x200 the narrower one. */
        distance = radius / sinf(half_fov) * 1.05f;
        camera.position = (KEK_FVec3){
            center.x + sinf(angle) * cosf(pitch) * distance,
            center.y + sinf(pitch) * distance,
            center.z + cosf(angle) * cosf(pitch) * distance
        };
        /* Looking back at the centre: down by the elevation. */
        camera.rotation = mv_rotation_(yaw, -pitch);
        camera.near_plane = distance * 0.01f;
        camera.far_plane = distance * 4.f;

        kek_flush_buffers(e);
        kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, e->h}, (uint8_t)bg);
        if (kek_3d_begin_view(e, &camera)) {
            kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT);
            kek_3d_draw_model(e, m, (KEK_Transform3D){{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
        }
        (void)snprintf(label, sizeof label, "%s", mv_side_name_(angle_deg));
        kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){4, 4}, label, 15);

        for (int y = 0; y < MV_H; ++y) {
            memcpy(MV_SHEET + (oy + (size_t)y) * sheet_w + ox, e->fb + (size_t)y * MV_W, MV_W);
        }
    }

    for (int i = 0; i < 256; ++i) {
        KEK_palette_item c = e->palette[i];
        rgb[i * 3 + 0] = (uint8_t)((unsigned)c.r << 2 | (unsigned)c.r >> 4);
        rgb[i * 3 + 1] = (uint8_t)((unsigned)c.g << 2 | (unsigned)c.g >> 4);
        rgb[i * 3 + 2] = (uint8_t)((unsigned)c.b << 2 | (unsigned)c.b >> 4);
    }
    if (!png_write_indexed(out, MV_SHEET, (uint32_t)sheet_w, (uint32_t)sheet_h, (uint32_t)scale, rgb)) {
        (void)fprintf(stderr, "could not write %s\n", out);
        return 1;
    }
    (void)printf("sheet     %s (%lu views)\n", out, views);
    return 0;
}
