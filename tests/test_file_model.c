/* The KMF loader, through the in-memory provider. Inputs are built here from
   the layout in docs/formats.md; nothing is read from disk.

   Every rejection is also a leak check: a failed load must leave the model
   pool and the texture pool with exactly the free capacity they had before —
   the loader takes a model slot before it has finished validating, and a
   texture slot on its way out, and both have to be given back on every path.
   The arena has to have exactly the free bytes it had, too, which is also
   what shows the staging taken from its top was given back on every path. */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_file_model.h"
#include "kek_model.h"
#include "kek_texture.h"
#include "test_support.h"

#define KMF_HEADER_SIZE 20
#define KMF_OFFSET_VERSION 4

#define NONE KEK_FILEMODEL_INDEX_NONE
#define HAS_COLORS KEK_FILEMODEL_HAS_FACE_COLORS
#define HAS_TEXTURE KEK_FILEMODEL_HAS_TEXTURE

/* A large model: the most of everything a model used to be allowed before the
   arena. BIG leaves room for one past it. */
#define LARGE 1024
#define BIG (2 * LARGE + 1)

typedef struct Corner {
    uint16_t vertex, normal, uv;
} Corner;

typedef struct Face {
    Corner c[3];
} Face;

/* What gets written. The header counts decide how much of each array goes in
   the body, so a variant is the good model with a field or two changed. */
static struct {
    char magic[4];
    uint16_t version;
    uint16_t flags;
    uint16_t vertices_count;
    uint16_t faces_count;
    uint16_t normals_count;
    uint16_t uv_count;
    uint8_t name_size;
    char name[256];
    KEK_FVec3 vertices[BIG];
    KEK_FVec3 normals[BIG];
    KEK_FVec2 uvs[BIG];
    Face faces[BIG];
    uint8_t colors[BIG];
    /* Version 2. Frames 1 onward have the first four vertices' worth each. */
    uint16_t frames_count;
    uint16_t clips_count;
    uint16_t events_count;
    KEK_FVec3 frames[4][4];
    struct {
        char name[16];
        uint16_t first, count;
        float fps;
        uint8_t flags;
        uint16_t first_event, events_count;
    } clips[4];
    struct {
        char name[16];
        uint16_t frame;
    } events[4];
    /* Tags: one more than a model may have, for the rejection. */
    uint16_t tags_count;
    char tags[KEK_MODEL_TAGS_MAX + 1][16];
    struct {
        float position[3];
        float rotation[9];
    } tag_frames[4][KEK_MODEL_TAGS_MAX + 1];
} kmf;

static KEK_engine e;
static KEK_TestFile model_file;
static KEK_TestFile image_file;
static KEK_MemoryAsset assets[2];
static KEK_MemoryAssetProvider provider;
static int free_models;
static int free_textures;
static size_t free_bytes;

static const uint8_t TEXTURE_PIXELS[2 * 2] = { 11, 12, 13, 14 };

static void write_kmf(void) {
    uint16_t i;
    int j;

    kek_test_file_clear(&model_file);
    kek_test_file_bytes(&model_file, kmf.magic, 4);
    kek_test_file_u16(&model_file, kmf.version);
    kek_test_file_u16(&model_file, kmf.flags);
    kek_test_file_u16(&model_file, kmf.vertices_count);
    kek_test_file_u16(&model_file, kmf.faces_count);
    kek_test_file_u16(&model_file, kmf.normals_count);
    kek_test_file_u16(&model_file, kmf.uv_count);
    kek_test_file_u16(&model_file, 0);
    kek_test_file_u8(&model_file, kmf.name_size);
    kek_test_file_u8(&model_file, 0);
    TEST_ASSERT_EQUAL_size_t(KMF_HEADER_SIZE, model_file.size);
    if (kmf.version == 2) {
        kek_test_file_u16(&model_file, kmf.frames_count);
        kek_test_file_u16(&model_file, kmf.clips_count);
        kek_test_file_u16(&model_file, kmf.events_count);
        kek_test_file_u16(&model_file, kmf.tags_count);
    }

    kek_test_file_bytes(&model_file, kmf.name, kmf.name_size);
    for (i = 0; i < kmf.vertices_count; ++i) {
        kek_test_file_f32(&model_file, kmf.vertices[i].x);
        kek_test_file_f32(&model_file, kmf.vertices[i].y);
        kek_test_file_f32(&model_file, kmf.vertices[i].z);
    }
    for (i = 0; i < kmf.normals_count; ++i) {
        kek_test_file_f32(&model_file, kmf.normals[i].x);
        kek_test_file_f32(&model_file, kmf.normals[i].y);
        kek_test_file_f32(&model_file, kmf.normals[i].z);
    }
    for (i = 0; i < kmf.uv_count; ++i) {
        kek_test_file_f32(&model_file, kmf.uvs[i].x);
        kek_test_file_f32(&model_file, kmf.uvs[i].y);
    }
    for (i = 0; i < kmf.faces_count; ++i) {
        for (j = 0; j < 3; ++j) {
            kek_test_file_u16(&model_file, kmf.faces[i].c[j].vertex);
            kek_test_file_u16(&model_file, kmf.faces[i].c[j].normal);
            kek_test_file_u16(&model_file, kmf.faces[i].c[j].uv);
        }
    }
    if (kmf.flags & HAS_COLORS) {
        kek_test_file_bytes(&model_file, kmf.colors, kmf.faces_count);
    }
    if (kmf.version == 2) {
        for (i = 1; i < kmf.frames_count; ++i) {
            uint16_t v;
            for (v = 0; v < kmf.vertices_count; ++v) {
                KEK_FVec3 p = kmf.frames[i][v % 4];
                kek_test_file_f32(&model_file, p.x);
                kek_test_file_f32(&model_file, p.y);
                kek_test_file_f32(&model_file, p.z);
            }
        }
        for (i = 0; i < kmf.clips_count; ++i) {
            kek_test_file_bytes(&model_file, kmf.clips[i].name, 16);
            kek_test_file_u16(&model_file, kmf.clips[i].first);
            kek_test_file_u16(&model_file, kmf.clips[i].count);
            kek_test_file_f32(&model_file, kmf.clips[i].fps);
            kek_test_file_u8(&model_file, kmf.clips[i].flags);
            kek_test_file_u8(&model_file, 0);
            kek_test_file_u16(&model_file, kmf.clips[i].first_event);
            kek_test_file_u16(&model_file, kmf.clips[i].events_count);
            kek_test_file_u16(&model_file, 0);
        }
        for (i = 0; i < kmf.events_count; ++i) {
            kek_test_file_bytes(&model_file, kmf.events[i].name, 16);
            kek_test_file_u16(&model_file, kmf.events[i].frame);
            kek_test_file_u16(&model_file, 0);
        }
        for (i = 0; i < kmf.tags_count; ++i) {
            kek_test_file_bytes(&model_file, kmf.tags[i], 16);
        }
        for (i = 0; i < kmf.frames_count; ++i) {
            uint16_t t;
            for (t = 0; t < kmf.tags_count; ++t) {
                for (j = 0; j < 3; ++j) {
                    kek_test_file_f32(&model_file, kmf.tag_frames[i][t].position[j]);
                }
                for (j = 0; j < 9; ++j) {
                    kek_test_file_f32(&model_file, kmf.tag_frames[i][t].rotation[j]);
                }
            }
        }
    }

    assets[0].size = model_file.size;
}

static void write_kif(void) {
    kek_test_file_clear(&image_file);
    kek_test_file_bytes(&image_file, "KIMG", 4);
    kek_test_file_u16(&image_file, 1);
    kek_test_file_u16(&image_file, 2);
    kek_test_file_u16(&image_file, 2);
    kek_test_file_u8(&image_file, 0);
    kek_test_file_fill(&image_file, 0, 5);
    kek_test_file_bytes(&image_file, TEXTURE_PIXELS, sizeof(TEXTURE_PIXELS));
    assets[1].size = image_file.size;
}

static void set_face(uint16_t index, Corner a, Corner b, Corner c) {
    kmf.faces[index].c[0] = a;
    kmf.faces[index].c[1] = b;
    kmf.faces[index].c[2] = c;
}

static Corner corner(uint16_t vertex, uint16_t normal, uint16_t uv) {
    Corner result;
    result.vertex = vertex;
    result.normal = normal;
    result.uv = uv;
    return result;
}

/* A unit quad in z = 0 as two faces, textured and coloured, with two stored
   normals (the loader checks their indices and skips them), a corner with no
   normal and a corner with no UV. */
static void good_model(void) {
    memcpy(kmf.magic, "KMDL", 4);
    kmf.version = 1;
    kmf.flags = HAS_COLORS | HAS_TEXTURE;
    kmf.vertices_count = 4;
    kmf.faces_count = 2;
    kmf.normals_count = 2;
    kmf.uv_count = 4;
    memset(kmf.name, 0, sizeof(kmf.name));
    strcpy(kmf.name, "tex.kif");
    kmf.name_size = 8;

    kmf.vertices[0] = (KEK_FVec3){ 0.f, 0.f, 0.f };
    kmf.vertices[1] = (KEK_FVec3){ 1.f, 0.f, 0.f };
    kmf.vertices[2] = (KEK_FVec3){ 1.f, 1.f, 0.f };
    kmf.vertices[3] = (KEK_FVec3){ 0.f, 1.f, 0.f };
    kmf.normals[0] = (KEK_FVec3){ 0.f, 0.f, 2.f };
    kmf.normals[1] = (KEK_FVec3){ 0.f, 3.f, 4.f };
    kmf.uvs[0] = (KEK_FVec2){ 0.f, 0.f };
    kmf.uvs[1] = (KEK_FVec2){ 1.f, 0.f };
    kmf.uvs[2] = (KEK_FVec2){ 1.f, 1.f };
    kmf.uvs[3] = (KEK_FVec2){ 0.f, 1.f };
    set_face(0, corner(0, 0, 0), corner(1, 0, 1), corner(2, 1, 2));
    set_face(1, corner(0, 0, 0), corner(2, NONE, 2), corner(3, 1, NONE));
    kmf.colors[0] = 40;
    kmf.colors[1] = 41;
}

/* The same quad with nothing optional: no texture, no colours, no normals. */
static void bare_model(void) {
    uint16_t i;
    int j;

    good_model();
    kmf.flags = 0;
    kmf.normals_count = 0;
    kmf.uv_count = 0;
    kmf.name_size = 0;
    for (i = 0; i < 2; ++i) {
        for (j = 0; j < 3; ++j) {
            kmf.faces[i].c[j].normal = NONE;
            kmf.faces[i].c[j].uv = NONE;
        }
    }
}

/* The bare quad as version 2: three frames — as it is, moved 2 along x, and
   stretched to 4 tall — and two clips: "walk" over frames 0..2, looping at
   10 fps with "step" on its frame 1, and "die" on frame 2 alone, once at
   5 fps with "thud" on its frame 0. */
static void animated_model(void) {
    int f, v;

    bare_model();
    kmf.version = 2;
    kmf.frames_count = 3;
    kmf.clips_count = 2;
    kmf.events_count = 2;
    for (f = 0; f < 3; ++f) {
        for (v = 0; v < 4; ++v) {
            KEK_FVec3 p = kmf.vertices[v];
            if (f == 1) {
                p.x += 2.f;
            } else if (f == 2) {
                p.y *= 4.f;
            }
            kmf.frames[f][v] = p;
        }
    }
    memset(kmf.clips, 0, sizeof(kmf.clips));
    memset(kmf.events, 0, sizeof(kmf.events));
    strcpy(kmf.clips[0].name, "walk");
    kmf.clips[0].first = 0;
    kmf.clips[0].count = 3;
    kmf.clips[0].fps = 10.f;
    kmf.clips[0].flags = KEK_FILEMODEL_CLIP_LOOP;
    kmf.clips[0].first_event = 0;
    kmf.clips[0].events_count = 1;
    strcpy(kmf.clips[1].name, "die");
    kmf.clips[1].first = 2;
    kmf.clips[1].count = 1;
    kmf.clips[1].fps = 5.f;
    kmf.clips[1].first_event = 1;
    kmf.clips[1].events_count = 1;
    strcpy(kmf.events[0].name, "step");
    kmf.events[0].frame = 1;
    strcpy(kmf.events[1].name, "thud");
    kmf.events[1].frame = 0;

    /* Two tags. "hand" at (f, 1, 0) on frame f, unturned on frame 0, a
       quarter turn about y on frame 1, about x on frame 2; "head" at
       (0, 2, 0), unturned throughout. Every entry is exact in float. */
    {
        static const float turns[3][9] = {
            {1, 0, 0, 0, 1, 0, 0, 0, 1},
            {0, 0, -1, 0, 1, 0, 1, 0, 0},
            {1, 0, 0, 0, 0, 1, 0, -1, 0},
        };
        memset(kmf.tags, 0, sizeof(kmf.tags));
        memset(kmf.tag_frames, 0, sizeof(kmf.tag_frames));
        kmf.tags_count = 2;
        strcpy(kmf.tags[0], "hand");
        strcpy(kmf.tags[1], "head");
        for (f = 0; f < 3; ++f) {
            kmf.tag_frames[f][0].position[0] = (float)f;
            kmf.tag_frames[f][0].position[1] = 1.f;
            memcpy(kmf.tag_frames[f][0].rotation, turns[f], sizeof(turns[f]));
            kmf.tag_frames[f][1].position[1] = 2.f;
            memcpy(kmf.tag_frames[f][1].rotation, turns[0], sizeof(turns[0]));
        }
    }
}

/* `vertices` vertices and `faces` faces, all over the first three, for the
   cases that are about size. */
static void large_model(uint16_t vertices, uint16_t faces) {
    uint16_t i;

    bare_model();
    kmf.vertices_count = vertices;
    kmf.faces_count = faces;
    for (i = 0; i < vertices; ++i) {
        kmf.vertices[i] = (KEK_FVec3){ (float)i, (float)(i % 2), 0.f };
    }
    for (i = 0; i < faces; ++i) {
        set_face(i, corner(0, NONE, NONE), corner(1, NONE, NONE), corner(2, NONE, NONE));
    }
}

/* An engine with an arena of `arena` bytes, the asset provider attached, and
   the baseline every rejection is compared against. */
static void start(size_t arena) {
    kek_test_init_arena(&e, arena);
    e.assets = &provider.base;
    free_models = kek_test_free_models(&e);
    free_textures = kek_test_free_textures(&e);
    free_bytes = kek_arena_available(&e);
}

void setUp(void) {
    assets[0].path = "model.kmf";
    assets[0].bytes = model_file.bytes;
    assets[0].size = 0;
    assets[1].path = "tex.kif";
    assets[1].bytes = image_file.bytes;
    assets[1].size = 0;
    kek_asset_memory_init(&provider, assets, 2);

    good_model();
    write_kif();
    start(KEK_TEST_ARENA);
}

void tearDown(void) {
}

static KEK_ModelHandle load(void) {
    return kek_file_model_load(&e, "model.kmf");
}

static void assert_rejected_cleanly(KEK_ModelHandle handle) {
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, handle);
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_models, kek_test_free_models(&e), "a failed load kept a model slot");
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_textures, kek_test_free_textures(&e), "a failed load kept a texture slot");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(free_bytes, kek_arena_available(&e), "a failed load kept arena memory");
}

static void write_and_reject(void) {
    write_kmf();
    assert_rejected_cleanly(load());
}

static void assert_vec3(float x, float y, float z, KEK_FVec3 actual) {
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, x, actual.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, y, actual.y);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, z, actual.z);
}

static void assert_face(uint32_t a, uint32_t b, uint32_t c, KEK_model_face actual) {
    TEST_ASSERT_EQUAL_UINT32(a, actual.a);
    TEST_ASSERT_EQUAL_UINT32(b, actual.b);
    TEST_ASSERT_EQUAL_UINT32(c, actual.c);
}

static void assert_face_uv(uint32_t a, uint32_t b, uint32_t c, KEK_model_face_uv actual) {
    TEST_ASSERT_EQUAL_UINT32(a, actual.a);
    TEST_ASSERT_EQUAL_UINT32(b, actual.b);
    TEST_ASSERT_EQUAL_UINT32(c, actual.c);
}

static void assert_uv(float u, float v, KEK_FVec2 actual) {
    TEST_ASSERT_EQUAL_FLOAT(u, actual.x);
    TEST_ASSERT_EQUAL_FLOAT(v, actual.y);
}

/* ---- Files that load ---- */

void test_the_documented_header_is_twenty_bytes(void) {
    write_kmf();
    /* Name, 4 vertices, 2 normals, 4 UVs, 2 faces, 2 colours. */
    TEST_ASSERT_EQUAL_size_t(20 + 8 + 4 * 12 + 2 * 12 + 4 * 8 + 2 * 18 + 2, model_file.size);
}

void test_a_textured_model_round_trips(void) {
    KEK_ModelHandle handle;
    KEK_model* mdl;
    KEK_texture* texture;
    uint32_t i;

    write_kmf();
    handle = load();
    mdl = kek_model_get(&e, handle);
    TEST_ASSERT_NOT_NULL(mdl);

    /* The quad's corners are the ends of its box, which quantising keeps. */
    TEST_ASSERT_EQUAL_UINT32(4, mdl->verts_count);
    for (i = 0; i < 4; ++i) {
        assert_vec3(kmf.vertices[i].x, kmf.vertices[i].y, kmf.vertices[i].z,
                    kek_model_position(mdl, (uint16_t)i));
    }

    TEST_ASSERT_EQUAL_UINT32(2, mdl->faces_count);
    assert_face(0, 1, 2, mdl->faces[0]);
    assert_face(0, 2, 3, mdl->faces[1]);

    TEST_ASSERT_EQUAL_UINT32(2, mdl->colors_count);
    TEST_ASSERT_EQUAL_UINT8(40, mdl->face_colors[0]);
    TEST_ASSERT_EQUAL_UINT8(41, mdl->face_colors[1]);

    /* The UVs as the file has them, and each face's indices into them; the
       corner without one keeps KEK_MODEL_UV_NONE, which draws the face
       untextured rather than sampling the texture's corner. They follow the
       normals in the file, so they are also what shows the normals were
       skipped by exactly their length. */
    TEST_ASSERT_EQUAL_UINT32(4, mdl->uvs_count);
    for (i = 0; i < 4; ++i) {
        assert_uv(kmf.uvs[i].x, kmf.uvs[i].y, mdl->uvs[i]);
    }
    TEST_ASSERT_EQUAL_UINT32(2, mdl->face_uvs_count);
    assert_face_uv(0, 1, 2, mdl->face_uvs[0]);
    assert_face_uv(0, 2, KEK_MODEL_UV_NONE, mdl->face_uvs[1]);

    texture = kek_texture_get(&e, mdl->texture);
    TEST_ASSERT_NOT_NULL(texture);
    TEST_ASSERT_EQUAL_UINT16(2, texture->width);
    TEST_ASSERT_EQUAL_UINT16(2, texture->height);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(TEXTURE_PIXELS, texture->data, sizeof(TEXTURE_PIXELS));

    TEST_ASSERT_EQUAL_INT(free_models - 1, kek_test_free_models(&e));
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));
}

/* The texture was loaded by name and may be another model's too, so it
   stays: a release to a mark gives back both. */
void test_destroying_a_loaded_model_leaves_its_texture_to_the_mark(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);
    KEK_ModelHandle model;
    KEK_TextureHandle texture;

    write_kmf();
    model = load();
    texture = kek_model_get(&e, model)->texture;
    kek_model_destroy(&e, model);
    TEST_ASSERT_EQUAL_INT(free_models, kek_test_free_models(&e));
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, texture));
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));

    kek_arena_release(&e, mark);
    TEST_ASSERT_NULL(kek_texture_get(&e, texture));
    TEST_ASSERT_EQUAL_INT(free_textures, kek_test_free_textures(&e));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

/* Two models naming one KIF draw with one texture, loaded once; destroying
   either leaves it for the other. */
void test_two_models_naming_one_texture_share_it(void) {
    KEK_ModelHandle a;
    KEK_ModelHandle b;
    KEK_TextureHandle texture;
    size_t after_a;

    write_kmf();
    a = load();
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, a));
    texture = kek_model_get(&e, a)->texture;
    after_a = kek_arena_available(&e);
    b = load();
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, b));
    TEST_ASSERT_EQUAL_UINT32(texture, kek_model_get(&e, b)->texture);
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));
    /* The second model cost a model's block and nothing for its texture. */
    TEST_ASSERT_EQUAL_size_t(free_bytes - after_a - KEK_MEMORY_ROUND_(sizeof(TEXTURE_PIXELS) + sizeof("tex.kif"))
                                 - KEK_MEMORY_ALIGN,
                             after_a - kek_arena_available(&e));

    kek_model_destroy(&e, a);
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, kek_model_get(&e, b)->texture));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(TEXTURE_PIXELS, kek_texture_get(&e, texture)->data, sizeof(TEXTURE_PIXELS));
}

/* A model loaded after a mark finds the texture another loaded before it,
   and the release takes the model and leaves the texture. */
void test_a_release_leaves_a_texture_found_from_before_the_mark(void) {
    KEK_ModelHandle global;
    KEK_ModelHandle level;
    KEK_ArenaMark mark;

    write_kmf();
    global = load();
    mark = kek_arena_mark(&e);
    level = load();
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, level));

    kek_arena_release(&e, mark);
    TEST_ASSERT_NULL(kek_model_get(&e, level));
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, global));
    TEST_ASSERT_NOT_NULL(kek_texture_get(&e, kek_model_get(&e, global)->texture));
}

void test_a_bare_model_loads(void) {
    KEK_model* mdl;

    bare_model();
    write_kmf();
    mdl = kek_model_get(&e, load());
    TEST_ASSERT_NOT_NULL(mdl);

    TEST_ASSERT_EQUAL_UINT32(4, mdl->verts_count);
    TEST_ASSERT_EQUAL_UINT32(2, mdl->faces_count);
    TEST_ASSERT_EQUAL_UINT32(0, mdl->colors_count);
    TEST_ASSERT_EQUAL_UINT32(0, mdl->uvs_count);
    TEST_ASSERT_EQUAL_UINT32(0, mdl->face_uvs_count);
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID, mdl->texture);

    TEST_ASSERT_EQUAL_INT(free_textures, kek_test_free_textures(&e));
}

/* The skip reads normals in batches; a count that is not a whole number of
   them has to come out at the same place as one that is. */
void test_normals_are_skipped_whatever_their_count(void) {
    const uint16_t counts[] = { 15, 16, 17, 33, LARGE + 1 };
    KEK_model* mdl;
    size_t i;

    for (i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
        KEK_ModelHandle handle;

        good_model();
        kmf.normals_count = counts[i];
        write_kmf();
        handle = load();
        mdl = kek_model_get(&e, handle);
        TEST_ASSERT_NOT_NULL(mdl);
        assert_uv(1.f, 0.f, mdl->uvs[mdl->face_uvs[0].b]);
        assert_uv(1.f, 1.f, mdl->uvs[mdl->face_uvs[1].b]);
        TEST_ASSERT_EQUAL_UINT8(41, mdl->face_colors[1]);
        kek_model_destroy(&e, handle);
    }
}

/* Without HAS_TEXTURE the UV indices are not looked at, so an out-of-range one
   is not an error. docs/formats.md says as much. */
void test_uv_indices_are_ignored_without_a_texture(void) {
    bare_model();
    kmf.faces[0].c[0].uv = 1234;
    write_kmf();
    TEST_ASSERT_NOT_EQUAL(KEK_MODEL_HANDLE_INVALID, load());
}

void test_a_large_model_loads(void) {
    KEK_model* mdl;

    large_model(LARGE, LARGE);
    kmf.normals_count = LARGE;
    kmf.flags = HAS_COLORS;
    write_kmf();

    mdl = kek_model_get(&e, load());
    TEST_ASSERT_NOT_NULL(mdl);
    TEST_ASSERT_EQUAL_UINT32(LARGE, mdl->verts_count);
    TEST_ASSERT_EQUAL_UINT32(LARGE, mdl->faces_count);
    TEST_ASSERT_EQUAL_UINT32(LARGE, mdl->colors_count);
}

/* face_uvs holds an index triple per face and uvs one pair per UV, each sized
   by its own count. When one limit bounded both, a textured model with more
   faces than that limit wrote past its slot (89c8fb3). */
void test_a_textured_model_with_more_faces_than_uvs_loads(void) {
    KEK_model* mdl;
    uint16_t i;

    good_model();
    kmf.faces_count = LARGE + 1;
    kmf.uv_count = LARGE;
    kmf.normals_count = 0;
    kmf.flags = HAS_TEXTURE;
    for (i = 0; i < LARGE; ++i) {
        kmf.uvs[i] = (KEK_FVec2){ (float)i, 0.f };
    }
    for (i = 0; i < kmf.faces_count; ++i) {
        set_face(i, corner(0, NONE, 0), corner(1, NONE, 1), corner(2, NONE, (uint16_t)(i % LARGE)));
    }
    write_kmf();

    mdl = kek_model_get(&e, load());
    TEST_ASSERT_NOT_NULL(mdl);
    TEST_ASSERT_EQUAL_UINT32(LARGE + 1, mdl->face_uvs_count);
    TEST_ASSERT_EQUAL_UINT32(LARGE, mdl->uvs_count);
    assert_face_uv(0, 1, 0, mdl->face_uvs[LARGE]); /* uv LARGE % LARGE */
    assert_face_uv(0, 1, LARGE - 1, mdl->face_uvs[LARGE - 1]);
    assert_uv((float)(LARGE - 1), 0.f, mdl->uvs[LARGE - 1]);
}

/* The same whole file loads with room for it and is refused without: first
   too little for even the staging, then enough for the staging but not for
   the model on top of it. */
void test_a_model_larger_than_the_arena_is_rejected(void) {
    large_model(LARGE, LARGE);
    kmf.normals_count = LARGE;
    kmf.flags = HAS_COLORS;
    write_kmf();
    TEST_ASSERT_NOT_EQUAL(KEK_MODEL_HANDLE_INVALID, load());

    start(4096);
    assert_rejected_cleanly(load());

    start(36000);
    assert_rejected_cleanly(load());
}

/* ---- Files that do not ---- */

void test_every_truncation_is_rejected(void) {
    size_t full, size;

    write_kmf();
    full = model_file.size;
    for (size = 0; size < full; ++size) {
        assets[0].size = size;
        assert_rejected_cleanly(load());
    }
}

void test_every_truncation_of_a_bare_model_is_rejected(void) {
    size_t full, size;

    bare_model();
    write_kmf();
    full = model_file.size;
    for (size = 0; size < full; ++size) {
        assets[0].size = size;
        assert_rejected_cleanly(load());
    }
}

/* The model is complete and the slot already taken when the texture is
   read, so this is the path where the model slot has to be handed back. */
void test_every_truncation_of_its_texture_is_rejected(void) {
    size_t full, size;

    write_kmf();
    full = image_file.size;
    for (size = 0; size < full; ++size) {
        assets[1].size = size;
        assert_rejected_cleanly(load());
    }
}

void test_a_bad_magic_is_rejected(void) {
    int i;

    for (i = 0; i < 4; ++i) {
        good_model();
        kmf.magic[i] = (char)(kmf.magic[i] ^ 0x20);
        write_and_reject();
    }

    good_model();
    memcpy(kmf.magic, "KIMG", 4);
    write_and_reject();
}

void test_a_version_other_than_one_or_two_is_rejected(void) {
    const uint16_t versions[] = { 0, 3, 0x0100, 0x0200, 0xFFFF };
    size_t i;

    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        good_model();
        write_kmf();
        kek_test_file_patch_u16(&model_file, KMF_OFFSET_VERSION, versions[i]);
        assert_rejected_cleanly(load());
    }
}

/* ---- Version 2 ---- */

void test_a_version_one_file_has_one_frame_and_no_clips(void) {
    KEK_model* m;
    bare_model();
    write_kmf();
    m = kek_model_get(&e, load());
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT16(1, m->frames_count);
    TEST_ASSERT_NULL(m->frames);
    TEST_ASSERT_EQUAL_UINT16(0, m->clips_count);
    TEST_ASSERT_EQUAL_UINT16(0, m->events_count);
    TEST_ASSERT_EQUAL_UINT16(0, m->tags_count);
    TEST_ASSERT_NULL(m->tags);
    TEST_ASSERT_NULL(m->tag_frames);
}

/* Where frame f puts vertex v, back in float. */
static KEK_FVec3 frame_position(const KEK_model* m, uint16_t f, uint16_t v) {
    KEK_model_frame box = kek_model_frame_box(m, f);
    KEK_model_vertex q = m->verts[(size_t)f * m->verts_count + v];
    return (KEK_FVec3){box.offset.x + box.scale.x * q.x, box.offset.y + box.scale.y * q.y,
                       box.offset.z + box.scale.z * q.z};
}

void test_an_animated_model_round_trips(void) {
    KEK_ModelHandle h;
    KEK_model* m;
    int f, v;

    animated_model();
    write_kmf();
    h = load();
    m = kek_model_get(&e, h);
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT16(3, m->frames_count);
    TEST_ASSERT_NOT_NULL(m->frames);
    /* Every corner of the quad is at a corner of its frame's box, so it comes
       back exactly. */
    for (f = 0; f < 3; ++f) {
        for (v = 0; v < 4; ++v) {
            KEK_FVec3 want = kmf.frames[f][v];
            assert_vec3(want.x, want.y, want.z, frame_position(m, (uint16_t)f, (uint16_t)v));
        }
    }
    /* Frame 0's box is also the model's. */
    assert_vec3(m->offset.x, m->offset.y, m->offset.z, m->frames[0].offset);

    TEST_ASSERT_EQUAL_UINT16(2, m->clips_count);
    TEST_ASSERT_EQUAL_STRING("walk", m->clips[0].name);
    TEST_ASSERT_EQUAL_UINT16(0, m->clips[0].first_frame);
    TEST_ASSERT_EQUAL_UINT16(3, m->clips[0].frames_count);
    TEST_ASSERT_EQUAL_FLOAT(10.f, m->clips[0].fps);
    TEST_ASSERT_EQUAL_UINT8(KEK_MODEL_CLIP_LOOP, m->clips[0].flags);
    TEST_ASSERT_EQUAL_STRING("die", m->clips[1].name);
    TEST_ASSERT_EQUAL_UINT8(0, m->clips[1].flags);
    TEST_ASSERT_EQUAL_UINT16(1, m->clips[1].first_event);
    TEST_ASSERT_EQUAL_UINT16(2, m->events_count);
    TEST_ASSERT_EQUAL_STRING("step", m->events[0].name);
    TEST_ASSERT_EQUAL_UINT16(1, m->events[0].frame);
    TEST_ASSERT_EQUAL_STRING("thud", m->events[1].name);

    TEST_ASSERT_EQUAL_UINT16(2, m->tags_count);
    TEST_ASSERT_EQUAL_STRING("hand", m->tags[0].name);
    TEST_ASSERT_EQUAL_STRING("head", m->tags[1].name);
    for (f = 0; f < 3; ++f) {
        for (int t = 0; t < 2; ++t) {
            const KEK_model_tag_frame* got = &m->tag_frames[f * 2 + t];
            assert_vec3(kmf.tag_frames[f][t].position[0], kmf.tag_frames[f][t].position[1],
                        kmf.tag_frames[f][t].position[2], got->position);
            TEST_ASSERT_EQUAL_FLOAT_ARRAY(kmf.tag_frames[f][t].rotation, got->rotation.m, 9);
        }
    }

    /* Frames, clips, events and tags are in the model's block: destroying it gives
       all of it back. */
    kek_model_destroy(&e, h);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    TEST_ASSERT_EQUAL_INT(free_models, kek_test_free_models(&e));
}

void test_every_truncation_of_an_animated_model_is_rejected(void) {
    size_t full, size;

    animated_model();
    write_kmf();
    full = model_file.size;
    for (size = 0; size < full; ++size) {
        assets[0].size = size;
        assert_rejected_cleanly(load());
    }
}

void test_animation_rejections(void) {
    /* No frames. */
    animated_model(); kmf.frames_count = 0; kmf.clips_count = 0; kmf.events_count = 0; write_and_reject();
    /* A clip past the frames, or empty. */
    animated_model(); kmf.clips[0].count = 4; write_and_reject();
    animated_model(); kmf.clips[1].first = 3; write_and_reject();
    animated_model(); kmf.clips[0].count = 0; write_and_reject();
    /* Rates that are not a number in (0, 1000]. */
    animated_model(); kmf.clips[0].fps = 0.f; write_and_reject();
    animated_model(); kmf.clips[0].fps = -5.f; write_and_reject();
    animated_model(); kmf.clips[0].fps = NAN; write_and_reject();
    animated_model(); kmf.clips[0].fps = 1001.f; write_and_reject();
    /* Names with no terminator in their 16 bytes. */
    animated_model(); memset(kmf.clips[0].name, 'a', 16); write_and_reject();
    animated_model(); memset(kmf.events[1].name, 'b', 16); write_and_reject();
    /* Event ranges past the events, and events past their clip's frames. */
    animated_model(); kmf.clips[1].events_count = 2; write_and_reject();
    animated_model(); kmf.events[0].frame = 3; write_and_reject();
    animated_model(); kmf.events[1].frame = 1; write_and_reject();
}

void test_tag_rejections(void) {
    /* More tags than a model may have, every one of them well formed. */
    animated_model();
    kmf.tags_count = KEK_MODEL_TAGS_MAX + 1;
    for (int t = 0; t < KEK_MODEL_TAGS_MAX + 1; ++t) {
        (void)snprintf(kmf.tags[t], 16, "t%d", t);
        for (int f = 0; f < 3; ++f) {
            memcpy(kmf.tag_frames[f][t].rotation, kmf.tag_frames[0][1].rotation, sizeof(float) * 9);
        }
    }
    write_and_reject();
    /* Names: no terminator, empty, the same twice. */
    animated_model(); memset(kmf.tags[1], 'h', 16); write_and_reject();
    animated_model(); kmf.tags[1][0] = '\0'; write_and_reject();
    animated_model(); strcpy(kmf.tags[1], "hand"); write_and_reject();
    /* Positions and rotations that are not numbers. */
    animated_model(); kmf.tag_frames[2][1].position[2] = NAN; write_and_reject();
    animated_model(); kmf.tag_frames[1][0].position[0] = INFINITY; write_and_reject();
    animated_model(); kmf.tag_frames[1][0].rotation[4] = NAN; write_and_reject();
    /* Not a rotation: scaled, sheared, mirrored, a row of 1/100 past unit. */
    animated_model(); kmf.tag_frames[0][0].rotation[0] = 2.f; write_and_reject();
    animated_model(); kmf.tag_frames[0][0].rotation[1] = 0.5f; write_and_reject();
    animated_model(); kmf.tag_frames[2][1].rotation[8] = -1.f; write_and_reject();
    animated_model(); kmf.tag_frames[0][1].rotation[4] = 1.0101f; write_and_reject();
}

void test_a_tag_within_rounding_of_a_rotation_loads(void) {
    /* What float32 does to a normalised matrix is far inside the tolerance. */
    animated_model();
    kmf.tag_frames[0][1].rotation[4] = 1.002f;
    kmf.tag_frames[0][1].rotation[1] = 0.003f;
    write_kmf();
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, load()));
}

void test_a_version_one_body_called_version_two_is_rejected(void) {
    good_model();
    write_kmf();
    kek_test_file_patch_u16(&model_file, KMF_OFFSET_VERSION, 2);
    assert_rejected_cleanly(load());
}

void test_zero_vertices_or_faces_are_rejected(void) {
    bare_model();
    kmf.vertices_count = 0;
    write_and_reject();

    bare_model();
    kmf.faces_count = 0;
    write_and_reject();
}

void test_a_vertex_index_out_of_range_is_rejected(void) {
    const uint16_t bad[] = { 4, 5, 0x7FFF, NONE };
    size_t i;
    int j;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        for (j = 0; j < 3; ++j) {
            good_model();
            kmf.faces[1].c[j].vertex = bad[i];
            write_and_reject();
        }
    }
}

void test_a_normal_index_out_of_range_is_rejected(void) {
    int j;

    for (j = 0; j < 3; ++j) {
        good_model();
        kmf.faces[1].c[j].normal = 2;
        write_and_reject();
    }
}

/* With normals_count == 0 no index is below the count, so every corner has
   to say "none". */
void test_a_normal_index_without_normals_is_rejected(void) {
    bare_model();
    kmf.faces[0].c[1].normal = 0;
    write_and_reject();
}

void test_a_uv_index_out_of_range_is_rejected(void) {
    int j;

    for (j = 0; j < 3; ++j) {
        good_model();
        kmf.faces[0].c[j].uv = 4;
        write_and_reject();
    }

    /* Every UV index the good model uses is now past the count. */
    good_model();
    kmf.uv_count = 0;
    write_and_reject();
}

void test_a_texture_name_without_its_terminator_is_rejected(void) {
    good_model();
    kmf.name_size = 7; /* "tex.kif" without the \0 */
    write_and_reject();
}

void test_a_texture_flag_without_a_name_is_rejected(void) {
    good_model();
    kmf.name_size = 0;
    write_and_reject();
}

void test_a_texture_that_is_not_there_is_rejected(void) {
    good_model();
    strcpy(kmf.name, "gone.kif");
    kmf.name_size = 9;
    write_and_reject();
}

void test_a_texture_that_is_not_a_kif_is_rejected(void) {
    good_model();
    image_file.bytes[0] = 'X';
    write_and_reject();
}

void test_a_model_naming_itself_as_its_texture_is_rejected(void) {
    good_model();
    strcpy(kmf.name, "model.kmf");
    kmf.name_size = 10;
    write_and_reject();
}

void test_a_missing_file_is_rejected(void) {
    write_kmf();
    assert_rejected_cleanly(kek_file_model_load(&e, "other.kmf"));
}

void test_null_arguments_are_rejected(void) {
    write_kmf();
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, kek_file_model_load(0, "model.kmf"));
    assert_rejected_cleanly(kek_file_model_load(&e, 0));

    e.assets = 0;
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, load());
}

void test_a_full_model_pool_is_a_clean_failure(void) {
    write_kmf();
    while (kek_model_create(&e, 0, 0, 0, 0) != KEK_MODEL_HANDLE_INVALID) {
    }
    free_models = 0;
    free_bytes = kek_arena_available(&e);
    assert_rejected_cleanly(load());
}

/* The model slot is taken before the texture is loaded, so this is the other
   path that has to hand it back. */
void test_a_full_texture_pool_is_a_clean_failure(void) {
    write_kmf();
    while (kek_texture_create(&e, 1, 1) != KEK_TEXTURE_HANDLE_INVALID) {
    }
    free_textures = 0;
    free_bytes = kek_arena_available(&e);
    assert_rejected_cleanly(load());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_the_documented_header_is_twenty_bytes);
    RUN_TEST(test_a_textured_model_round_trips);
    RUN_TEST(test_destroying_a_loaded_model_leaves_its_texture_to_the_mark);
    RUN_TEST(test_two_models_naming_one_texture_share_it);
    RUN_TEST(test_a_release_leaves_a_texture_found_from_before_the_mark);
    RUN_TEST(test_a_bare_model_loads);
    RUN_TEST(test_normals_are_skipped_whatever_their_count);
    RUN_TEST(test_uv_indices_are_ignored_without_a_texture);
    RUN_TEST(test_a_large_model_loads);
    RUN_TEST(test_a_textured_model_with_more_faces_than_uvs_loads);
    RUN_TEST(test_a_model_larger_than_the_arena_is_rejected);
    RUN_TEST(test_every_truncation_is_rejected);
    RUN_TEST(test_every_truncation_of_a_bare_model_is_rejected);
    RUN_TEST(test_every_truncation_of_its_texture_is_rejected);
    RUN_TEST(test_a_bad_magic_is_rejected);
    RUN_TEST(test_a_version_other_than_one_or_two_is_rejected);
    RUN_TEST(test_a_version_one_file_has_one_frame_and_no_clips);
    RUN_TEST(test_an_animated_model_round_trips);
    RUN_TEST(test_every_truncation_of_an_animated_model_is_rejected);
    RUN_TEST(test_animation_rejections);
    RUN_TEST(test_tag_rejections);
    RUN_TEST(test_a_tag_within_rounding_of_a_rotation_loads);
    RUN_TEST(test_a_version_one_body_called_version_two_is_rejected);
    RUN_TEST(test_zero_vertices_or_faces_are_rejected);
    RUN_TEST(test_a_vertex_index_out_of_range_is_rejected);
    RUN_TEST(test_a_normal_index_out_of_range_is_rejected);
    RUN_TEST(test_a_normal_index_without_normals_is_rejected);
    RUN_TEST(test_a_uv_index_out_of_range_is_rejected);
    RUN_TEST(test_a_texture_name_without_its_terminator_is_rejected);
    RUN_TEST(test_a_texture_flag_without_a_name_is_rejected);
    RUN_TEST(test_a_texture_that_is_not_there_is_rejected);
    RUN_TEST(test_a_texture_that_is_not_a_kif_is_rejected);
    RUN_TEST(test_a_model_naming_itself_as_its_texture_is_rejected);
    RUN_TEST(test_a_missing_file_is_rejected);
    RUN_TEST(test_null_arguments_are_rejected);
    RUN_TEST(test_a_full_model_pool_is_a_clean_failure);
    RUN_TEST(test_a_full_texture_pool_is_a_clean_failure);
    return UNITY_END();
}
