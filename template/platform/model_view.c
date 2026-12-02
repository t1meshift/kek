/*
A model as the engine draws it, without a window: load one .kmf (and the .kif
it names), draw it from several sides, write the views as one PNG and print
what the engine made of it. This is the check for a model coming out of
Blender: its own renderer shows a smooth, full-colour, right-handed picture,
which says nothing about how the model looks at 320x200 in 256 colours, flat
shaded, quantised to a byte an axis.

    game_model_view MODEL.kmf [--out PATH] [--views N] [--pitch DEG] [--scale N]
                              [--light X,Y,Z] [--ambient A] [--bg INDEX] [--clip NAME]
                              [--attach TAG=HELD.kmf] [--palette FILE.kpf]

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
  --clip NAME    a clip as a filmstrip instead: every frame left to right,
                 seen from the front-right on the first row and from the
                 right on the second, framed once for the whole clip so
                 nothing jumps. Frames carrying events are labelled with them
  --attach TAG=HELD.kmf
                 draws HELD.kmf (beside MODEL.kmf) on the model's tag TAG on
                 every frame, as kek_entity_draw does: a weapon in a hand
  --palette FILE.kpf
                 loads a .kpf (KPAL) palette and its precomputed shading table
                 before drawing; default is the engine's VGA palette

The camera frames the model's box whatever its size; the box's dimensions
are printed, so scale is read from the numbers, not the picture. Each view is
labelled with where the camera is. Frames, clips and events are listed.
*/
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <kek.h>
#include <kek_2d.h>
#include <kek_3d.h>
#include <kek_anim.h>
#include <kek_file_model.h>
#include <kek_file_palette.h>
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
/* A clip's filmstrip: tiles the middle half of a frame wide, up to this many. */
#define MV_TILE_W (MV_W / 2)
#define MV_MAX_TILES 24

/* Room for a large model and a 1024x1024 texture with the loader's staging. */
static unsigned char MV_MEMORY[KEK_MEMORY_SIZE(MV_W, MV_H) + (size_t)4u * 1024u * 1024u];
static KEK_engine MV_ENGINE;
static FS_AssetProvider MV_ASSETS;
static uint8_t MV_SHEET[(size_t)MV_TILE_W * MV_MAX_TILES * MV_H * 2];
static char MV_ROOT[MV_PATH_MAX];
/* What --attach hangs on the model, and on which tag; -1 for nothing. */
static KEK_model* MV_HELD;
static int MV_HELD_TAG = -1;

/* Vertex i of frame f where the engine puts it. */
static KEK_FVec3 mv_frame_position_(const KEK_model* m, uint16_t f, uint16_t i) {
    KEK_model_frame box = kek_model_frame_box(m, f);
    size_t at = (size_t)f * m->verts_count + i;
    float x, y, z;
    if (m->verts_wide) {
        x = m->verts_wide[at].x; y = m->verts_wide[at].y; z = m->verts_wide[at].z;
    } else {
        x = m->verts[at].x; y = m->verts[at].y; z = m->verts[at].z;
    }
    return (KEK_FVec3){box.offset.x + box.scale.x * x, box.offset.y + box.scale.y * y,
                       box.offset.z + box.scale.z * z};
}

/* The box around frames [first, first + count). */
static void mv_box_(const KEK_model* m, uint16_t first, uint16_t count, KEK_FVec3* lo, KEK_FVec3* hi) {
    *lo = *hi = mv_frame_position_(m, first, 0);
    for (uint16_t f = first; f < first + count; ++f) {
        for (uint16_t i = 0; i < m->verts_count; ++i) {
            KEK_FVec3 p = mv_frame_position_(m, f, i);
            lo->x = p.x < lo->x ? p.x : lo->x; lo->y = p.y < lo->y ? p.y : lo->y; lo->z = p.z < lo->z ? p.z : lo->z;
            hi->x = p.x > hi->x ? p.x : hi->x; hi->y = p.y > hi->y ? p.y : hi->y; hi->z = p.z > hi->z ? p.z : hi->z;
        }
    }
    /* What hangs: its tag on every frame, grown by the reach of the held
       model from its origin, whichever way the tag turns it. */
    if (MV_HELD && MV_HELD_TAG >= 0) {
        float reach = 0.f;
        for (uint16_t i = 0; i < MV_HELD->verts_count; ++i) {
            KEK_FVec3 p = mv_frame_position_(MV_HELD, 0, i);
            float d = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
            reach = d > reach ? d : reach;
        }
        for (uint16_t f = first; f < first + count; ++f) {
            KEK_Transform3D at;
            if (kek_anim_tag_at(m, f, (uint16_t)MV_HELD_TAG,
                                (KEK_Transform3D){{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}}, &at)) {
                KEK_FVec3 p = at.position;
                lo->x = p.x - reach < lo->x ? p.x - reach : lo->x;
                lo->y = p.y - reach < lo->y ? p.y - reach : lo->y;
                lo->z = p.z - reach < lo->z ? p.z - reach : lo->z;
                hi->x = p.x + reach > hi->x ? p.x + reach : hi->x;
                hi->y = p.y + reach > hi->y ? p.y + reach : hi->y;
                hi->z = p.z + reach > hi->z ? p.z + reach : hi->z;
            }
        }
    }
}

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
                  "          [--light X,Y,Z] [--ambient A] [--bg INDEX] [--clip NAME]\n"
                  "          [--attach TAG=HELD.kmf] [--palette FILE.kpf]\n"
                  "See the comment at the top of model_view.c.\n",
                  argv0);
}

static int mv_split_path_(const char* path, char* root, size_t root_size, const char** out_name) {
    const char* name = strrchr(path, '/');
    if (!name) {
        name = strrchr(path, '\\');
    }
    if (name) {
        size_t len = (size_t)(name - path) + 1u;
        if (len >= root_size) {
            return 0;
        }
        memcpy(root, path, len);
        root[len] = '\0';
        *out_name = name + 1;
    } else {
        root[0] = '\0';
        *out_name = path;
    }
    return 1;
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

/* Draws one frame of the model into the engine's frame, the camera at
   angle_deg round it and pitch_deg up, far enough for a sphere of radius
   about centre to fit. */
static void mv_render_(KEK_engine* e, KEK_model* m, uint16_t frame, KEK_FVec3 center, float radius,
                       float angle_deg, float pitch_deg, uint8_t bg) {
    float angle = angle_deg * MV_PI / 180.f;
    /* The camera sits along (sin a, cos a) from the centre and looks back
       along (-sin a, -cos a): the engine's yaw for that is pi - a. */
    float yaw = MV_PI - angle;
    float pitch = pitch_deg * MV_PI / 180.f;
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    float half_fov = camera.fov * 0.5f * MV_PI / 180.f;
    /* Far enough back that the sphere fits the view's height: the camera's
       fov is vertical, and at 320x200 the narrower one. */
    float distance = radius / sinf(half_fov) * 1.05f;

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
    kek_2d_rect(e, (KEK_IVec2){0, 0}, (KEK_IVec2){e->w, e->h}, bg);
    if (kek_3d_begin_view(e, &camera)) {
        kek_texture_set_warp_mode(e, KEK_TEXTURE_WARP_REPEAT);
        const KEK_Transform3D at_origin = {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
        KEK_Transform3D held;
        kek_3d_draw_model_frame(e, m, frame, at_origin);
        if (MV_HELD && MV_HELD_TAG >= 0 && kek_anim_tag_at(m, frame, (uint16_t)MV_HELD_TAG, at_origin, &held)) {
            kek_3d_draw_model(e, MV_HELD, held);
        }
    }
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
    const char* clip_name = NULL;
    const char* attach = NULL;
    const char* palette_path = NULL;
    KEK_ModelHandle handle;
    KEK_model* m;
    KEK_texture* tex;
    KEK_FVec3 lo, hi, size, center;
    float radius;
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
        } else if (!strcmp(arg, "--clip")) {
            clip_name = value;
        } else if (!strcmp(arg, "--attach")) {
            attach = value;
        } else if (!strcmp(arg, "--palette")) {
            palette_path = value;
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
    if (!mv_split_path_(model_path, MV_ROOT, sizeof MV_ROOT, &name)) {
        (void)fprintf(stderr, "path too long\n");
        return 2;
    }

    if (!kek_init(e, &(KEK_desc){ .width = MV_W, .height = MV_H }, MV_MEMORY, sizeof MV_MEMORY)) {
        (void)fprintf(stderr, "kek_init failed\n");
        return 1;
    }
    fs_asset_provider_init(&MV_ASSETS, MV_ROOT);
    e->assets = &MV_ASSETS.base;

    if (palette_path) {
        char pal_root[MV_PATH_MAX];
        const char* pal_name = NULL;
        FS_AssetProvider pal_assets;
        int loaded;

        if (!mv_split_path_(palette_path, pal_root, sizeof pal_root, &pal_name)) {
            (void)fprintf(stderr, "palette path too long\n");
            return 2;
        }
        fs_asset_provider_init(&pal_assets, pal_root);
        e->assets = &pal_assets.base;
        loaded = kek_file_palette_load(e, pal_name);
        e->assets = &MV_ASSETS.base;
        if (!loaded && pal_root[0] == '\0' && MV_ROOT[0] != '\0') {
            loaded = kek_file_palette_load(e, pal_name);
        }
        if (!loaded) {
            (void)fprintf(stderr, "could not load palette %s\n", palette_path);
            return 1;
        }
    }

    handle = kek_file_model_load(e, name);
    m = kek_model_get(e, handle);
    if (!m) {
        (void)fprintf(stderr, "could not load %s: missing, not a KMF, or its texture did not load\n", model_path);
        return 1;
    }
    tex = kek_texture_get(e, m->texture);

    if (attach) {
        char tag[KEK_MODEL_CLIP_NAME];
        const char* held = strchr(attach, '=');
        size_t len = held ? (size_t)(held - attach) : 0;
        if (!held || len == 0 || len >= sizeof tag) {
            (void)fprintf(stderr, "--attach wants TAG=HELD.kmf: %s\n", attach);
            return 2;
        }
        memcpy(tag, attach, len);
        tag[len] = '\0';
        MV_HELD_TAG = kek_anim_find_tag(m, tag);
        MV_HELD = kek_model_get(e, kek_file_model_load(e, held + 1));
        if (MV_HELD_TAG < 0 || !MV_HELD) {
            (void)fprintf(stderr, "%s: no tag %s in %s, or %s did not load\n", attach, tag, model_path, held + 1);
            return 1;
        }
        m = kek_model_get(e, handle);   /* not moved by a load, but pointers are not kept across one */
    }

    /* The box of frame 0, from the stored steps, as the engine has it. */
    mv_box_(m, 0, 1, &lo, &hi);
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
    if (palette_path) {
        (void)printf("palette   %s\n", palette_path);
    }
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
    (void)printf("step      %.4f x %.4f x %.4f (%s an axis)\n", m->scale.x, m->scale.y, m->scale.z,
                 m->verts_wide ? "two bytes" : "a byte");
    (void)printf("frames    %u (%lu bytes of vertices)\n", (unsigned)(m->frames_count ? m->frames_count : 1u),
                 (unsigned long)((size_t)(m->frames_count ? m->frames_count : 1u) * m->verts_count
                                 * (m->verts_wide ? 6u : 3u)));
    for (uint16_t c = 0; c < m->clips_count; ++c) {
        const KEK_model_clip* k = &m->clips[c];
        (void)printf("clip      %-15s frames %u..%u, %g fps%s", k->name, (unsigned)k->first_frame,
                     (unsigned)(k->first_frame + k->frames_count - 1u), (double)k->fps,
                     (k->flags & KEK_MODEL_CLIP_LOOP) ? ", loops" : ", once");
        for (uint16_t j = 0; j < k->events_count; ++j) {
            const KEK_model_event* ev = &m->events[k->first_event + j];
            (void)printf("%s%s@%u", j ? " " : "; events ", ev->name, (unsigned)ev->frame);
        }
        (void)printf("\n");
    }
    for (uint16_t t = 0; t < m->tags_count; ++t) {
        KEK_model_tag_frame rest = m->tag_frames[t];
        (void)printf("tag       %-15s at %.3f, %.3f, %.3f on frame 0%s\n", m->tags[t].name, rest.position.x,
                     rest.position.y, rest.position.z, (int)t == MV_HELD_TAG ? ", holding --attach" : "");
    }

    kek_3d_set_light(e, light, ambient);
    kek_3d_set_fog(e, 0.f, 0.f);

    if (clip_name) {
        /* Filmstrip: every frame of the clip, two rows of half-width tiles,
           framed once for the whole clip. */
        int ci = kek_anim_find_clip(m, clip_name);
        const KEK_model_clip* k;
        if (ci < 0) {
            (void)fprintf(stderr, "no clip %s in %s\n", clip_name, model_path);
            return 1;
        }
        k = &m->clips[ci];
        if (k->frames_count > MV_MAX_TILES) {
            (void)fprintf(stderr, "clip %s has %u frames; the filmstrip shows at most %d\n", clip_name,
                          (unsigned)k->frames_count, MV_MAX_TILES);
            return 1;
        }
        mv_box_(m, k->first_frame, k->frames_count, &lo, &hi);
        size = (KEK_FVec3){hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
        center = (KEK_FVec3){(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        radius = 0.5f * sqrtf(size.x * size.x + size.y * size.y + size.z * size.z);
        if (!(radius > 0.f)) {
            radius = 1.f;
        }
        sheet_w = (size_t)MV_TILE_W * k->frames_count;
        sheet_h = (size_t)MV_H * 2;
        memset(MV_SHEET, (int)bg, sizeof MV_SHEET);
        for (int r = 0; r < 2; ++r) {
            for (uint16_t f = 0; f < k->frames_count; ++f) {
                char label[40];
                int n = snprintf(label, sizeof label, "%u", (unsigned)f);
                for (uint16_t j = 0; j < k->events_count; ++j) {
                    const KEK_model_event* ev = &m->events[k->first_event + j];
                    if (ev->frame == f && n > 0 && (size_t)n < sizeof label) {
                        n += snprintf(label + n, sizeof label - (size_t)n, " %s", ev->name);
                    }
                }
                mv_render_(e, m, (uint16_t)(k->first_frame + f), center, radius, r ? 90.f : 35.f, pitch_deg,
                           (uint8_t)bg);
                kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){MV_W / 4 + 3, 4}, label, 15);
                for (int y = 0; y < MV_H; ++y) {
                    memcpy(MV_SHEET + ((size_t)r * MV_H + (size_t)y) * sheet_w + (size_t)f * MV_TILE_W,
                           e->fb + (size_t)y * MV_W + MV_W / 4, MV_TILE_W);
                }
            }
        }
        views = 0;
    } else {
        rows = (int)((views + MV_COLUMNS - 1) / MV_COLUMNS);
        sheet_w = (size_t)MV_W * (size_t)(views < MV_COLUMNS ? views : MV_COLUMNS);
        sheet_h = (size_t)MV_H * (size_t)rows;
        memset(MV_SHEET, (int)bg, sizeof MV_SHEET);
    }

    for (long v = 0; v < views; ++v) {
        float angle_deg = 360.f * (float)v / (float)views;
        char label[32];
        size_t ox = (size_t)(v % MV_COLUMNS) * MV_W;
        size_t oy = (size_t)(v / MV_COLUMNS) * MV_H;

        mv_render_(e, m, 0, center, radius, angle_deg, pitch_deg, (uint8_t)bg);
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
