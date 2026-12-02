/* How long the rasterisers take, scene by scene, at 320x200.

   Plain C99 over the library and nothing else: timing is clock(), so the same
   file builds for the target and runs under an emulator or on the machine.
   Under DJGPP it is uclock() instead, which reads the timer chip to the
   microsecond: DOS's clock() ticks every 55 ms, which is a tenth of what a
   change to the span loop moves.
   Each scene draws the same frames every round, clearing the frame first, and
   the fastest of the rounds is reported: on a desktop the slower ones are
   other processes, not the code.

   Each scene also prints a checksum of its last frame and how many pixels it
   painted, so a change meant to be invisible can be seen to be, and one that
   is not can be measured. --dump writes those last frames, one after another,
   raw, for comparing two builds byte by byte.

       kek_bench_raster [frames] [--dump FILE] [--assets DIR]

   DIR holds cat.kmf and Dingus.kif (bench/assets/); without it the scenes that
   draw the cat are skipped.

   frames per round, default 100.

   Built against a kek with KEK_PROFILE (kek_profile.h), each scene is drawn
   once more after its rounds, frames frames again, and what the profiler
   counted and timed in them is printed under its line, a frame on average:
   where its triangles went, the pixel loops it ran, the level's walk and
   the stages' times by the same clock as the rounds. The rounds' own times
   then include the profiler's counting and clock reads, so compare them
   only with another profiled build. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "kek.h"
#include "kek_2d.h"
#include "kek_3d.h"
#include "kek_asset_memory.h"
#include "kek_file_model.h"
#include "kek_level.h"
#include "kek_model.h"
#include "kek_texture.h"

#define BENCH_W 320
#define BENCH_H 200
#define BENCH_ROUNDS 5

#ifdef __DJGPP__
/* _CRT0_FLAG_LOCK_MEMORY: every page present from the start, or 86Box can
   return from an INT with the stack moved, depending on the binary's
   layout; the reason is beside the same line in
   template/platform/dos/main_dos.c. <crt0.h> hides all of itself under strict
   C99, hence the number. */
int _crt0_startup_flags = 0x1000;

/* <time.h> declares these only outside strict C99, which is how this builds. */
typedef long long uclock_t;
uclock_t uclock(void);
#define BENCH_SECONDS() ((double)uclock() / 1193180.)
#define BENCH_TICKS() ((uint32_t)uclock())
#define BENCH_TICKS_PER_SECOND 1193180.f
#else
#define BENCH_SECONDS() ((double)clock() / (double)CLOCKS_PER_SEC)
#define BENCH_TICKS() ((uint32_t)clock())
#define BENCH_TICKS_PER_SECOND ((float)CLOCKS_PER_SEC)
#endif

/* The profiler's clock: the rounds' own. */
static uint32_t bench_ticks(void* context) {
    (void)context;
    return BENCH_TICKS();
}

/* Room for the cat, its 256x256 texture, the staging to load them, the
   rooms in a row twice, lit and not, and the sky's six faces. */
static unsigned char memory[KEK_MEMORY_SIZE(BENCH_W, BENCH_H) + (size_t)640u * 1024u];
static KEK_engine e;
static KEK_model flat_cube;

static KEK_3D_ProjectedVertex vertex(int x, int y, float z, float u, float v, float shade) {
    KEK_3D_ProjectedVertex p;
    p.screen.x = x;
    p.screen.y = y;
    p.depth = z;
    p.inv_z = 1.f / z;
    p.u_over_z = u / z;
    p.v_over_z = v / z;
    p.shade = shade;
    p.fog = 0.f;
    return p;
}

/* The screen as two triangles receding to the right, near on the left and far
   on the right, so the perspective divide has something to do; the frame
   number shifts the depth so no two frames are the same. */
static void screen_quad(int frame, int textured, float shade_far) {
    float near_z = 1.f + (float)(frame % 8) * 0.125f;
    float far_z = near_z * 6.f;
    KEK_3D_ProjectedVertex a[3], b[3];

    a[0] = vertex(0, 0, near_z, 0.f, 0.f, 0.f);
    a[1] = vertex(BENCH_W - 1, 0, far_z, 4.f, 0.f, shade_far);
    a[2] = vertex(BENCH_W - 1, BENCH_H - 1, far_z, 4.f, 4.f, shade_far);
    b[0] = a[0];
    b[1] = a[2];
    b[2] = vertex(0, BENCH_H - 1, near_z, 0.f, 4.f, 0.f);
    if (textured) {
        const KEK_texture* texture = kek_texture_get(&e, kek_default_texture_handle(&e));
        /* Four times across, as a wall would be. */
        kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_REPEAT);
        kek_3d_triangle_textured(&e, a, texture);
        kek_3d_triangle_textured(&e, b, texture);
        kek_texture_set_warp_mode(&e, KEK_TEXTURE_WARP_CLAMP);
    } else {
        kek_3d_triangle(&e, a, 20);
        kek_3d_triangle(&e, b, 20);
    }
}

/* Nothing but the clear every scene starts with: what to subtract. */
static void scene_clear(int frame) {
    (void)frame;
}

static void scene_flat_quad(int frame) {
    screen_quad(frame, 0, 0.f);
}

static void scene_textured_quad(int frame) {
    screen_quad(frame, 1, 0.f);
}

/* A shade that varies across the quad, so the per-pixel shade path runs. */
static void scene_textured_quad_shaded(int frame) {
    screen_quad(frame, 1, 2.5f);
}

/* The default cube close up and turning, most of the frame: the whole path
   from model to pixels, with the default light. */
static void draw_cube(int frame, KEK_model* model) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    float turn = (float)frame * 0.05f;

    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, model, (KEK_Transform3D){(KEK_FVec3){ 0.f, 0.f, 1.4f }, (KEK_FVec3){ turn * 0.7f, turn, turn * 0.3f }, {1.f, 1.f, 1.f}});
}

static void scene_cube_textured(int frame) {
    draw_cube(frame, kek_model_get(&e, kek_default_cube_model_handle(&e)));
}

static void scene_cube_flat(int frame) {
    draw_cube(frame, &flat_cube);
}

static void scene_cube_fog(int frame) {
    kek_3d_set_fog(&e, 0.8f, 2.2f);
    draw_cube(frame, kek_model_get(&e, kek_default_cube_model_handle(&e)));
    kek_3d_set_fog(&e, 0.f, 0.f);
}

/* The demo's cat, when --assets names the directory it is in, drawn as the
   demo draws it and then taken apart: behind the camera, where every face is
   transformed, lit and clipped away, so what is left is the per-vertex and
   per-face work; and far off, a few hundred pixels, where it is the setup of
   each triangle and row. The files are read with stdio into memory and
   handed to the engine through the in-memory provider, so the library still
   sees no file system. */
#define BENCH_CAT_FILE_MAX ((size_t)32u * 1024u)
#define BENCH_TEXTURE_FILE_MAX ((size_t)80u * 1024u)

static unsigned char cat_file[BENCH_CAT_FILE_MAX];
static unsigned char texture_file[BENCH_TEXTURE_FILE_MAX];
static KEK_MemoryAsset cat_assets[2];
static KEK_MemoryAssetProvider cat_provider;
static KEK_model* cat;

/* dir/name into buffer, or 0 if it cannot be read or does not fit. */
static size_t read_file(const char* dir, const char* name, unsigned char* buffer, size_t capacity) {
    char path[512];
    FILE* file;
    size_t size;

    if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) {
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        return 0;
    }
    size = fread(buffer, 1, capacity, file);
    if (size == capacity || ferror(file)) {
        size = 0;
    }
    (void)fclose(file);
    return size;
}

/* The texture's name is the one cat.kmf gives. */
static void load_cat(const char* dir) {
    cat_assets[0].path = "cat.kmf";
    cat_assets[0].bytes = cat_file;
    cat_assets[0].size = read_file(dir, "cat.kmf", cat_file, sizeof(cat_file));
    cat_assets[1].path = "Dingus.kif";
    cat_assets[1].bytes = texture_file;
    cat_assets[1].size = read_file(dir, "Dingus.kif", texture_file, sizeof(texture_file));
    if (cat_assets[0].size == 0 || cat_assets[1].size == 0) {
        return;
    }
    kek_asset_memory_init(&cat_provider, cat_assets, 2);
    e.assets = &cat_provider.base;
    cat = kek_model_get(&e, kek_file_model_load(&e, "cat.kmf"));
}

/* The demo's view: the default camera, the cat turning in front of it, fog
   from 15 to 45. */
static void draw_cat(int frame, float z) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;

    kek_3d_set_fog(&e, 15.f, 45.f);
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, cat, (KEK_Transform3D){(KEK_FVec3){ 0.f, -1.f, z }, (KEK_FVec3){ 0.f, (float)frame * 0.05f, 0.f }, {1.f, 1.f, 1.f}});
    kek_3d_set_fog(&e, 0.f, 0.f);
}

static void scene_cat(int frame) {
    draw_cat(frame, 4.5f);
}

static void scene_cat_behind(int frame) {
    draw_cat(frame, -4.5f);
}

/* The cat is in front of the camera but wholly beyond the right edge. */
static void scene_cat_offscreen(int frame) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;

    kek_3d_set_fog(&e, 15.f, 45.f);
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, cat, (KEK_Transform3D){(KEK_FVec3){ 100.f, -1.f, 4.5f }, (KEK_FVec3){ 0.f, (float)frame * 0.05f, 0.f }, {1.f, 1.f, 1.f}});
    kek_3d_set_fog(&e, 0.f, 0.f);
}

static void scene_cat_far(int frame) {
    draw_cat(frame, 30.f);
}

/* Close enough to fill most of the frame: big triangles, the worst the demo
   shows. */
static void scene_cat_close(int frame) {
    draw_cat(frame, 2.4f);
}

/* The demo's 2D over the 3D: a palette strip with its numbers and the
   camera's position. */
static void scene_overlay(int frame) {
    char text[128];
    int i;

    for (i = 0; i < 16; ++i) {
        (void)snprintf(text, sizeof(text), "%d", i);
        kek_2d_rect(&e, (KEK_IVec2){ 0, i * 8 }, (KEK_IVec2){ 8, (i + 1) * 8 }, (uint8_t)i);
        kek_2d_text_5x8(&e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){ 10, i * 8 }, text, 15);
    }
    (void)snprintf(text, sizeof(text), "x: %.02f\ny: %.02f\nz: %.02f", (double)frame, 0., 0.);
    kek_2d_text_5x8(&e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){ 30, 8 }, text, 9);
}

/* A room to stand in, the way a level's first room is drawn until something
   smarter decides what to skip: the inside of a box, 12 x 5 x 16 units with
   the camera at its centre, every wall a grid of quads and every quad two
   triangles textured with the default texture. The grid is 5 or 15 quads a
   side, 300 or 2,700 triangles in all, which is what tells what a triangle
   costs from what a pixel does. The second draws a copy of the room behind
   its far wall too: nothing the camera can see, but with no visibility test
   it is transformed, culled, set up and rejected by depth all the same. */
#define ROOM_CELL_MAX 15
#define ROOM_WALLS 6
#define ROOM_VERTS_MAX (ROOM_WALLS * (ROOM_CELL_MAX + 1) * (ROOM_CELL_MAX + 1))
#define ROOM_FACES_MAX (ROOM_WALLS * ROOM_CELL_MAX * ROOM_CELL_MAX * 2)

typedef struct Room {
    KEK_model model;
    KEK_model_vertex verts[ROOM_VERTS_MAX];
    KEK_model_face faces[ROOM_FACES_MAX];
    KEK_model_face_uv face_uvs[ROOM_FACES_MAX];
} Room;

static Room room_small, room_big;
static KEK_FVec2 room_uvs[4] = { {0.f, 0.f}, {1.f, 0.f}, {0.f, 1.f}, {1.f, 1.f} };

/* Each wall has an inward normal n and two axes u, v with u x v = n, so that
   the triangles (p00, p10, p01) and (p10, p11, p01) wind the way the
   back-face cull keeps them from inside. */
static void build_room(Room* r, int cells, KEK_TextureHandle texture) {
    /* Per wall: the axis held fixed and its side (0 or 255), then u and v. */
    static const int WALL[ROOM_WALLS][4] = {
        { 0, 0, 1, 2 }, { 0, 255, 2, 1 }, { 1, 0, 2, 0 },
        { 1, 255, 0, 2 }, { 2, 0, 0, 1 }, { 2, 255, 1, 0 }
    };
    int wall, i, j, nv = 0, nf = 0;
    int side = cells + 1;

    for (wall = 0; wall < ROOM_WALLS; ++wall) {
        int base = nv;

        for (j = 0; j <= cells; ++j) {
            for (i = 0; i <= cells; ++i) {
                int c[3];
                c[WALL[wall][0]] = WALL[wall][1];
                c[WALL[wall][2]] = i * 255 / cells;
                c[WALL[wall][3]] = j * 255 / cells;
                r->verts[nv].x = (uint8_t)c[0];
                r->verts[nv].y = (uint8_t)c[1];
                r->verts[nv].z = (uint8_t)c[2];
                ++nv;
            }
        }
        for (j = 0; j < cells; ++j) {
            for (i = 0; i < cells; ++i) {
                uint16_t p00 = (uint16_t)(base + j * side + i), p10 = (uint16_t)(p00 + 1);
                uint16_t p01 = (uint16_t)(p00 + side), p11 = (uint16_t)(p01 + 1);
                r->faces[nf] = (KEK_model_face){ p00, p10, p01 };
                r->face_uvs[nf++] = (KEK_model_face_uv){ 0, 1, 2 };
                r->faces[nf] = (KEK_model_face){ p10, p11, p01 };
                r->face_uvs[nf++] = (KEK_model_face_uv){ 1, 3, 2 };
            }
        }
    }
    r->model.verts = r->verts;
    r->model.scale = (KEK_FVec3){ 12.f / 255.f, 5.f / 255.f, 16.f / 255.f };
    r->model.offset = (KEK_FVec3){ -6.f, -2.5f, -8.f };
    r->model.faces = r->faces;
    r->model.face_colors = 0;
    r->model.uvs = room_uvs;
    r->model.face_uvs = r->face_uvs;
    r->model.texture = texture;
    r->model.verts_count = (uint16_t)nv;
    r->model.faces_count = (uint16_t)nf;
    r->model.colors_count = 0;
    r->model.uvs_count = 4;
    r->model.face_uvs_count = (uint16_t)nf;
}

/* The camera stays at the room's centre and turns, as a player looking round;
   the room itself stays put, so a copy z units along is still behind a wall. */
static void draw_room(int frame, KEK_model* model, float z) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;

    camera.rotation.y = (float)frame * 0.05f;
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_model(&e, model, (KEK_Transform3D){(KEK_FVec3){ 0.f, 0.f, z }, (KEK_FVec3){ 0.f, 0.f, 0.f }, {1.f, 1.f, 1.f}});
}

static void scene_room_small(int frame) {
    draw_room(frame, &room_small.model, 0.f);
}

static void scene_room_big(int frame) {
    draw_room(frame, &room_big.model, 0.f);
}

static void scene_room_hidden(int frame) {
    draw_room(frame, &room_small.model, 0.f);
    kek_3d_draw_model(&e, &room_small.model,
                      (KEK_Transform3D){{0.f, 0.f, 16.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
}

/* A level of rooms one behind another (kek_level.h), for what the portals
   save: eight rooms 10 x 3 x 8 in a row along z, each a closed box of
   textured brushes with four pillars, its walls back to back with the next
   room's and a doorway through both. The doorways alternate from one side to
   the other, so that looking down the row from the first room the second
   shows through its door and nothing further does, as in a real level; then
   up against the first room's far wall, where only that room can show.
   Each is timed with the portals walked and with every room drawn
   (KEK_Level.see_all), the way the level was drawn before rooms had portals.
   The two draw the same frame, so the checksums agree. */
#define ROW_ROOMS 8
#define ROW_WALL 0.25f
#define ROW_LENGTH 8.f
#define ROW_BRUSHES 18

static KEK_Level row_level, row_lit;
static KEK_Brush row_brushes[ROW_ROOMS][ROW_BRUSHES];
static int row_built;

/* The same rows lit by a bake at load (kek_level.h): a light under each
   room's ceiling, off to one side so its pillars throw shadows, and an
   ambient that leaves the corners dark. What it costs a frame is the
   triangles the cut adds and the shade the spans step, not the lights. */
static KEK_LevelLight row_lights[ROW_ROOMS];
static uint8_t row_cuts[ROW_ROOMS * ROW_BRUSHES];
static uint8_t row_shades[65536];
static KEK_LevelRoomLight row_room_lights[ROW_ROOMS];
static KEK_LevelBaked row_baked;

static KEK_AABB row_box(float x0, float y0, float z0, float x1, float y1, float z1) {
    KEK_AABB b;
    b.min = (KEK_FVec3){x0, y0, z0};
    b.max = (KEK_FVec3){x1, y1, z1};
    return b;
}

/* The doorway out of room r's north wall: x from door to door + 2. */
static float row_door(int r) {
    return r % 2 == 0 ? -3.5f : 1.5f;
}

/* The wall across the row at z0..z1, with a doorway from x = door, or
   without one for door > 5. */
static int row_wall(KEK_Brush* b, int n, float z0, float z1, float door) {
    if (door > 5.f) {
        b[n++].box = row_box(-5.f - ROW_WALL, 0.f, z0, 5.f + ROW_WALL, 3.f, z1);
        return n;
    }
    b[n++].box = row_box(-5.f - ROW_WALL, 0.f, z0, door, 3.f, z1);
    b[n++].box = row_box(door + 2.f, 0.f, z0, 5.f + ROW_WALL, 3.f, z1);
    b[n++].box = row_box(door, 2.f, z0, door + 2.f, 3.f, z1);
    return n;
}

static int build_row(KEK_Level* level, KEK_TextureHandle texture, int lit) {
    KEK_LevelRoomDesc rooms[ROW_ROOMS];
    KEK_LevelPortalDesc portals[ROW_ROOMS - 1];
    KEK_LevelDesc desc;
    int r, i;

    memset(rooms, 0, sizeof(rooms));
    for (r = 0; r < ROW_ROOMS; ++r) {
        KEK_Brush* b = row_brushes[r];
        float z0 = (float)r * (ROW_LENGTH + 2.f * ROW_WALL), z1 = z0 + ROW_LENGTH;
        int n = 0;

        b[n++].box = row_box(-5.f - ROW_WALL, -ROW_WALL, z0 - ROW_WALL, 5.f + ROW_WALL, 0.f, z1 + ROW_WALL);
        b[n++].box = row_box(-5.f - ROW_WALL, 3.f, z0 - ROW_WALL, 5.f + ROW_WALL, 3.f + ROW_WALL, z1 + ROW_WALL);
        b[n++].box = row_box(-5.f - ROW_WALL, 0.f, z0, -5.f, 3.f, z1);
        b[n++].box = row_box(5.f, 0.f, z0, 5.f + ROW_WALL, 3.f, z1);
        n = row_wall(b, n, z0 - ROW_WALL, z0, r > 0 ? row_door(r - 1) : 9.f);
        n = row_wall(b, n, z1, z1 + ROW_WALL, r + 1 < ROW_ROOMS ? row_door(r) : 9.f);
        for (i = 0; i < 4; ++i) {
            float x = i % 2 ? 2.5f : -2.5f, z = z0 + (i < 2 ? 2.5f : 5.5f);
            b[n++].box = row_box(x - 0.25f, 0.f, z - 0.25f, x + 0.25f, 3.f, z + 0.25f);
        }
        for (i = 0; i < n; ++i) {
            b[i].color = 7;
            b[i].sides = 0;
        }
        rooms[r].models[0] = (KEK_LevelBrushes){b, (uint16_t)n, texture, 2.f};
        rooms[r].volume[0] = row_box(-5.f, 0.f, z0, 5.f, 3.f, z1);
        rooms[r].volume_count = 1;
        if (r > 0) {
            rooms[r].volume[rooms[r].volume_count++] =
                row_box(row_door(r - 1), 0.f, z0 - ROW_WALL, row_door(r - 1) + 2.f, 2.f, z0);
        }
        if (r + 1 < ROW_ROOMS) {
            rooms[r].volume[rooms[r].volume_count++] =
                row_box(row_door(r), 0.f, z1, row_door(r) + 2.f, 2.f, z1 + ROW_WALL);
            portals[r].rect = row_box(row_door(r), 0.f, z1 + ROW_WALL, row_door(r) + 2.f, 2.f, z1 + ROW_WALL);
            portals[r].rooms[0] = (uint16_t)r;
            portals[r].rooms[1] = (uint16_t)(r + 1);
            portals[r].closed = 0;
        }
    }
    memset(&desc, 0, sizeof(desc));
    desc.rooms = rooms;
    desc.rooms_count = ROW_ROOMS;
    desc.portals = portals;
    desc.portals_count = ROW_ROOMS - 1;
    if (lit) {
        KEK_LevelLighting lighting;
        for (r = 0; r < ROW_ROOMS; ++r) {
            float z0 = (float)r * (ROW_LENGTH + 2.f * ROW_WALL);
            row_lights[r].position = (KEK_FVec3){ -1.f, 2.5f, z0 + 4.f };
            row_lights[r].brightness = 1.2f;
            row_lights[r].radius = 8.f;
        }
        lighting.lights = row_lights;
        lighting.lights_count = ROW_ROOMS;
        lighting.ambient = 0.15f;
        lighting.grid = 0.f;
        row_baked.cuts = row_cuts;
        row_baked.cuts_count = sizeof(row_cuts);
        row_baked.shades = row_shades;
        row_baked.shades_count = sizeof(row_shades);
        row_baked.rooms = row_room_lights;
        row_baked.rooms_count = ROW_ROOMS;
        if (kek_level_bake_light(&desc, &lighting, &row_baked, 0) != KEK_LEVEL_OK) {
            return 0;
        }
        desc.baked = &row_baked;
    }
    return kek_level_build(&e, level, &desc) == KEK_LEVEL_OK;
}

/* Triangles in a level's rooms' models, for the lit scenes' cost. */
static long level_faces(const KEK_Level* level) {
    long faces = 0;
    for (uint16_t r = 0; r < level->rooms_count; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_model* m = kek_model_get(&e, level->rooms[r].models[g]);
            faces += m ? m->faces_count : 0;
        }
    }
    return faces;
}

/* From the first room, looking down the row and swinging a little either
   way: from the middle of it, or from close to its far wall, beside the
   door, where the rooms behind are in the frustum and wholly hidden. */
static void draw_row(KEK_Level* level, int frame, int at_wall, int see_all) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;

    camera.position = at_wall ? (KEK_FVec3){ 3.f, 1.5f, 6.5f } : (KEK_FVec3){ 0.f, 1.5f, 1.f };
    camera.rotation.y = 0.2f * sinf((float)frame * 0.05f);
    camera.far_plane = 100.f;
    kek_3d_begin_view(&e, &camera);
    level->see_all = (uint8_t)see_all;
    kek_level_draw(&e, level);
}

static void scene_row_down(int frame) {
    draw_row(&row_level, frame, 0, 0);
}

static void scene_row_down_all(int frame) {
    draw_row(&row_level, frame, 0, 1);
}

static void scene_row_wall(int frame) {
    draw_row(&row_level, frame, 1, 0);
}

static void scene_row_wall_all(int frame) {
    draw_row(&row_level, frame, 1, 1);
}

static void scene_row_lit_down(int frame) {
    draw_row(&row_lit, frame, 0, 0);
}

static void scene_row_lit_wall(int frame) {
    draw_row(&row_lit, frame, 1, 0);
}

/* The sky (kek_3d_draw_sky), six 128 x 128 faces, the size the template's
   are: a face of 16 KB is twice the Pentium's data cache, as a real sky's
   would be. Made after everything else, so the arena the other scenes use
   is laid out as it was. Drawn alone, looking up in the open and turning,
   so every pixel is sky and the faces' edges cross the frame; after the
   300-triangle room, which fills the depth buffer, so what is left is the
   scan that finds no sky; after the textured cube, the sky round it. */
#define BENCH_SKY_SIZE 128

static KEK_Sky sky;

static void build_sky(void) {
    int f, i;

    for (f = 0; f < KEK_SKY_FACES; ++f) {
        KEK_texture* t;
        sky.faces[f] = kek_texture_create(&e, BENCH_SKY_SIZE, BENCH_SKY_SIZE);
        t = kek_texture_get(&e, sky.faces[f]);
        if (!t) {
            return;
        }
        /* Bands down the face and a check across it, a colour per face. */
        for (i = 0; i < BENCH_SKY_SIZE * BENCH_SKY_SIZE; ++i) {
            unsigned x = (unsigned)i % BENCH_SKY_SIZE, y = (unsigned)i / BENCH_SKY_SIZE;
            t->data[i] = (uint8_t)(32u + (unsigned)f * 24u + y / 16u + (((x ^ y) >> 4) & 1u) * 8u);
        }
    }
}

static void scene_sky(int frame) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;

    camera.rotation.x = 0.6f;
    camera.rotation.y = (float)frame * 0.05f;
    kek_3d_begin_view(&e, &camera);
    kek_3d_draw_sky(&e, &sky);
}

static void scene_sky_behind_room(int frame) {
    draw_room(frame, &room_small.model, 0.f);
    kek_3d_draw_sky(&e, &sky);
}

static void scene_sky_round_cube(int frame) {
    draw_cube(frame, kek_model_get(&e, kek_default_cube_model_handle(&e)));
    kek_3d_draw_sky(&e, &sky);
}

/* Fog down the row of rooms, then the sky: under colour fog, every room
   closed, the far rooms fade to the fog colour and the sky is only its
   scan; with every room flagged open (kek_level.h), they dissolve and the
   sky fills what they leave. The rooms keep their ceilings, so the open
   flag is a lie here, but the cost is what is measured: the dissolve loops
   against the colour fog ones, triangles and models dropped past the fog's
   end, and the sky drawn into the holes. */
#define ROW_FOG_START 8.f
#define ROW_FOG_END 30.f

static void draw_row_fogged(int frame, int open) {
    int r;

    for (r = 0; r < ROW_ROOMS; ++r) {
        row_level.rooms[r].sky = (uint8_t)open;
    }
    kek_3d_set_fog(&e, ROW_FOG_START, ROW_FOG_END);
    draw_row(&row_level, frame, 0, 0);
    kek_3d_draw_sky(&e, &sky);
    kek_3d_set_fog(&e, 0.f, 0.f);
    for (r = 0; r < ROW_ROOMS; ++r) {
        row_level.rooms[r].sky = 0;
    }
}

static void scene_row_fog(int frame) {
    draw_row_fogged(frame, 0);
}

static void scene_row_dissolve(int frame) {
    draw_row_fogged(frame, 1);
}

typedef struct Scene {
    const char* name;
    void (*draw)(int frame);
    int needs_cat;
} Scene;

static const Scene SCENES[] = {
    { "clear only", scene_clear, 0 },
    { "flat quad", scene_flat_quad, 0 },
    { "textured quad", scene_textured_quad, 0 },
    { "textured quad, shaded", scene_textured_quad_shaded, 0 },
    { "cube, flat", scene_cube_flat, 0 },
    { "cube, textured", scene_cube_textured, 0 },
    { "cube, textured, fog", scene_cube_fog, 0 },
    { "demo's 2D overlay", scene_overlay, 0 },
    { "cat, as in the demo", scene_cat, 1 },
    { "cat, behind the camera", scene_cat_behind, 1 },
    { "cat, offscreen", scene_cat_offscreen, 1 },
    { "cat, far off", scene_cat_far, 1 },
    { "cat, close up", scene_cat_close, 1 },
    { "room, 300 triangles", scene_room_small, 0 },
    { "room, 2700 triangles", scene_room_big, 0 },
    { "room and a hidden one", scene_room_hidden, 0 },
    { "rooms in a row", scene_row_down, 0 },
    { "rooms in a row, all", scene_row_down_all, 0 },
    { "rooms, facing a wall", scene_row_wall, 0 },
    { "rooms, wall, all drawn", scene_row_wall_all, 0 },
    { "rooms in a row, lit", scene_row_lit_down, 0 },
    { "rooms, wall, lit", scene_row_lit_wall, 0 },
    { "sky, looking up", scene_sky, 0 },
    { "sky behind a room", scene_sky_behind_room, 0 },
    { "sky round the cube", scene_sky_round_cube, 0 },
    { "rooms, fog, sky", scene_row_fog, 0 },
    { "rooms, dissolve, sky", scene_row_dissolve, 0 }
};

static uint32_t checksum(void) {
    uint32_t hash = 2166136261u;
    size_t i;

    for (i = 0; i < (size_t)BENCH_W * BENCH_H; ++i) {
        hash = (hash ^ e.fb[i]) * 16777619u;
    }
    return hash;
}

static long painted(void) {
    long count = 0;
    size_t i;

    for (i = 0; i < (size_t)BENCH_W * BENCH_H; ++i) {
        count += e.fb[i] != 0;
    }
    return count;
}

/* Scene s once more, frames frames, and what the profiler saw in them. */
static void print_profile(size_t s, int frames) {
    KEK_ProfileFrame sum;
    const KEK_ProfileCounters* c = &sum.counters;
    double n = (double)frames;
    uint32_t tested = 0, written = 0;
    int frame, i;

    memset(&sum, 0, sizeof(sum));
    kek_profile_next_frame(&e); /* what the rounds left */
    for (frame = 0; frame < frames; ++frame) {
        kek_flush_buffers(&e);
        SCENES[s].draw(frame);
        kek_profile_next_frame(&e);
        kek_profile_frame_add(&sum, kek_profile_frame(&e));
    }
    for (i = 0; i < KEK_PROFILE_LOOPS; ++i) {
        tested += c->pixels_tested[i];
        written += c->pixels_written[i];
    }
    (void)printf("    models %.1f (%.1f culled), vertices %.0f, faces %.0f: out of depth %.0f, off screen %.0f, "
                 "back %.0f, clipped %.0f\n", c->models / n, c->models_culled / n, c->vertices / n, c->faces / n,
                 c->faces_out_of_depth / n, c->faces_off_screen / n, c->faces_back / n, c->faces_clipped / n);
    (void)printf("    triangles %.0f: flat %.0f, affine %.0f, perspective %.0f, empty %.0f, dissolved %.0f; "
                 "rows %.0f, divides %.0f\n", c->triangles / n, c->triangles_flat / n, c->triangles_affine / n,
                 c->triangles_perspective / n, c->triangles_empty / n, c->triangles_dissolved / n, c->rows / n,
                 c->divides / n);
    (void)printf("    pixels tested %.0f, written %.0f\n", tested / n, written / n);
    for (i = 0; i < KEK_PROFILE_LOOPS; ++i) {
        if (c->spans[i] > 0) {
            (void)printf("      %-16s spans %7.0f  tested %7.0f  written %7.0f\n", kek_profile_loop_name(i),
                         c->spans[i] / n, c->pixels_tested[i] / n, c->pixels_written[i] / n);
        }
    }
    if (c->rooms_seen > 0 || c->sky_rows > 0) {
        (void)printf("    level: rooms walked %.1f, seen %.1f, portals %.1f passed %.1f, room models %.1f; "
                     "sky rows %.0f, segments %.0f\n", c->rooms_walked / n, c->rooms_seen / n,
                     c->portals_tested / n, c->portals_passed / n, c->room_models / n, c->sky_rows / n,
                     c->sky_segments / n);
    }
    (void)printf("    ms: level walk %.3f, level draw %.3f, sky %.3f, transform %.3f, frame %.3f\n",
                 sum.ms[KEK_PROFILE_LEVEL_WALK] / n, sum.ms[KEK_PROFILE_LEVEL_DRAW] / n,
                 sum.ms[KEK_PROFILE_SKY] / n, sum.ms[KEK_PROFILE_TRANSFORM] / n, sum.frame_ms / n);
}

/* A whole positive number and nothing after it, or 0. */
static int parse_frames(const char* text) {
    char* end;
    long value = strtol(text, &end, 10);

    if (end == text || *end != '\0' || value <= 0 || value > 1000000L) {
        return 0;
    }
    return (int)value;
}

/* Output is the point of the program, but a closed stdout is no reason to
   stop measuring, so what printf returns is not looked at. */
int main(int argc, char** argv) {
    const KEK_desc desc = { .width = BENCH_W, .height = BENCH_H };
    const char* dump_path = 0;
    const char* assets_dir = 0;
    FILE* dump = 0;
    int frames = 100;
    size_t s;
    int i;
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc) {
            dump_path = argv[++i];
        } else if (strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            assets_dir = argv[++i];
        } else if (parse_frames(argv[i]) > 0) {
            frames = parse_frames(argv[i]);
        } else {
            (void)fprintf(stderr, "usage: %s [frames] [--dump FILE] [--assets DIR]\n", argv[0]);
            return 2;
        }
    }

    if (!kek_init(&e, &desc, memory, sizeof(memory))) {
        (void)fprintf(stderr, "kek_init failed\n");
        return 1;
    }
    kek_profile_set_clock(&e, bench_ticks, 0, BENCH_TICKS_PER_SECOND);
    /* A visible fog index keeps the painted-pixel count meaningful. */
    kek_3d_set_fog_color(&e, 77);
    flat_cube = KEK_CUBE_MODEL;
    flat_cube.uvs = 0;
    flat_cube.face_uvs = 0;
    flat_cube.uvs_count = 0;
    flat_cube.face_uvs_count = 0;
    build_room(&room_small, 5, kek_default_texture_handle(&e));
    build_room(&room_big, 15, kek_default_texture_handle(&e));
    row_built = build_row(&row_level, kek_default_texture_handle(&e), 0)
             && build_row(&row_lit, kek_default_texture_handle(&e), 1);
    if (!row_built) {
        (void)fprintf(stderr, "the rooms in a row do not fit\n");
        return 1;
    }
    if (assets_dir) {
        load_cat(assets_dir);
        if (!cat) {
            (void)fprintf(stderr, "cannot load the cat from %s\n", assets_dir);
            return 1;
        }
    }
    build_sky();
    if (!kek_texture_get(&e, sky.faces[KEK_SKY_FACES - 1])) {
        (void)fprintf(stderr, "the sky does not fit\n");
        return 1;
    }
    if (dump_path) {
        dump = fopen(dump_path, "wb");
        if (!dump) {
            (void)fprintf(stderr, "cannot write %s\n", dump_path);
            return 1;
        }
    }

    (void)printf("%d frames of %dx%d, best of %d rounds\n", frames, BENCH_W, BENCH_H, BENCH_ROUNDS);
    (void)printf("rooms in a row: %ld triangles, %ld lit\n\n", level_faces(&row_level), level_faces(&row_lit));
    (void)printf("%-24s %10s %10s %10s\n", "scene", "ms/frame", "painted", "checksum");
    for (s = 0; s < sizeof(SCENES) / sizeof(SCENES[0]); ++s) {
        double best = -1.;
        int round;

        if (SCENES[s].needs_cat && !cat) {
            (void)printf("%-24s %10s\n", SCENES[s].name, "no --assets");
            continue;
        }

        for (round = 0; round < BENCH_ROUNDS; ++round) {
            double start = BENCH_SECONDS();
            double ms;
            int frame;

            for (frame = 0; frame < frames; ++frame) {
                kek_flush_buffers(&e);
                SCENES[s].draw(frame);
            }
            ms = (BENCH_SECONDS() - start) * 1000. / (double)frames;
            if (best < 0. || ms < best) {
                best = ms;
            }
        }
        (void)printf("%-24s %10.3f %10ld   %08lx\n", SCENES[s].name, best, painted(), (unsigned long)checksum());
        if (kek_profile_enabled()) {
            /* Drawn again, the same frames, so the frame dumped is the same. */
            print_profile(s, frames);
        }
        if (dump && fwrite(e.fb, 1, (size_t)BENCH_W * BENCH_H, dump) != (size_t)BENCH_W * BENCH_H) {
            (void)fprintf(stderr, "cannot write %s\n", dump_path);
            (void)fclose(dump);
            return 1;
        }
    }

    /* A write stream: its close is where a full disk shows up. */
    if (dump && fclose(dump) != 0) {
        (void)fprintf(stderr, "cannot write %s\n", dump_path);
        return 1;
    }
    return 0;
}
