/* The .klf writer and loader, through the in-memory provider: a level is
   written with kek_file_level_write into a buffer, then loaded back. The
   writer is the format's only one, so the round trip is what holds the two
   to each other; the documented offsets are checked byte by byte once, and
   every rejection starts from a good written file with one field changed, or
   from its sections laid out again by hand (relayout below).

   Every rejection is also a leak check, as in the KMF suite: the model and
   texture pools and the arena have to be exactly as they were. */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_arena.h"
#include "kek_asset_memory.h"
#include "kek_file_level.h"
#include "kek_model.h"
#include "kek_texture.h"
#include "test_support.h"

#define NONE KEK_FILE_LEVEL_NONE
#define HEADER_SIZE 12u
#define ENTRY_SIZE 16u
#define SECTIONS 8u

/* Directory entries as the writer orders them. */
enum { STRS, TEXS, MODS, ROOM, BRSH, PORT, SPWN, INST };

static const char* const TAGS[SECTIONS] = {"STRS", "TEXS", "MODS", "ROOM", "BRSH", "PORT", "SPWN", "INST"};
static const uint32_t RECORD_SIZES[SECTIONS] = {1, 4, 4, 148, 28, 32, 16, 64};

static KEK_engine e;
static KEK_Level level;
static KEK_TestFile level_file;
static KEK_TestFile model_file;
static KEK_TestFile image_file;
static KEK_MemoryAsset assets[3];
static KEK_MemoryAssetProvider provider;
static unsigned char written_bytes[KEK_TEST_FILE_CAPACITY];
static KEK_MemoryFile written[1];
static int free_models;
static int free_textures;
static size_t free_bytes;

/* ---- The level ---- */

static const KEK_Brush ROOM0_WALLS[] = {
    {{{-0.5f, 0.f, 0.f}, {0.f, 3.f, 4.f}}, 7, 0},
};
static const KEK_Brush ROOM0_FLOOR[] = {
    {{{0.f, -0.5f, 0.f}, {4.f, 0.f, 4.f}}, 6, KEK_BRUSH_POS_Y},
};
static const KEK_Brush ROOM1_FLOOR[] = {
    {{{0.f, -0.5f, 4.f}, {4.f, 0.f, 8.f}}, 24, KEK_BRUSH_POS_Y},
};

static const char* const TEXTURES[] = {"tex.kif"};
static const char* const MODELS[] = {"model.kmf"};

static KEK_FileLevelRoom rooms[2];
static KEK_LevelPortalDesc portals[1];
static KEK_FileLevelInstance instances[3];
static KEK_FileLevelDesc desc;
static KEK_LevelInstance loaded[4];
static uint16_t loaded_count;

static void good_desc(void) {
    memset(rooms, 0, sizeof(rooms));
    rooms[0].models[0] = (KEK_FileLevelGroup){ROOM0_WALLS, 1, 0, 2.f};
    rooms[0].models[1] = (KEK_FileLevelGroup){ROOM0_FLOOR, 1, NONE, 0.f};
    rooms[0].volume[0] = (KEK_AABB){{0.f, 0.f, 0.f}, {4.f, 3.f, 4.f}};
    rooms[0].volume_count = 1;
    rooms[1].models[0] = (KEK_FileLevelGroup){ROOM1_FLOOR, 1, NONE, 0.f};
    rooms[1].volume[0] = (KEK_AABB){{0.f, 0.f, 4.f}, {4.f, 3.f, 8.f}};
    rooms[1].volume_count = 1;

    portals[0] = (KEK_LevelPortalDesc){{{1.f, 0.f, 4.f}, {3.f, 2.f, 4.f}}, {1, 0}, 0};

    memset(instances, 0, sizeof(instances));
    strcpy(instances[0].class_name, "grunt");
    instances[0].model = 0;
    instances[0].transform = (KEK_Transform3D){{1.f, 0.f, 2.f}, {0.f, 1.5f, 0.f}, {1.f, 1.f, 1.f}};
    instances[0].room = 0;
    instances[0].params[0] = 16;
    instances[0].params[1] = -18;
    strcpy(instances[1].class_name, "pickup");
    instances[1].model = NONE;
    instances[1].transform = (KEK_Transform3D){{2.f, 1.f, 6.f}, {0.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f}};
    instances[1].room = 1;
    /* Fifteen characters and the NUL: the longest a class can be. */
    strcpy(instances[2].class_name, "fifteen_letters");
    instances[2].model = 0;
    instances[2].transform = (KEK_Transform3D){{-9.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {2.f, 3.f, 4.f}};
    instances[2].room = KEK_LEVEL_ROOM_NONE;
    instances[2].params[0] = 2147483647;

    desc.textures = TEXTURES;
    desc.textures_count = 1;
    desc.models = MODELS;
    desc.models_count = 1;
    desc.rooms = rooms;
    desc.rooms_count = 2;
    desc.portals = portals;
    desc.portals_count = 1;
    desc.instances = instances;
    desc.instances_count = 3;
    desc.spawn = (KEK_FVec3){2.f, 0.f, 1.f};
    desc.spawn_yaw = 0.5f;
    desc.lighting = 0;
    desc.baked = 0;
}

/* ---- Files ---- */

static void write_kif(void) {
    static const uint8_t pixels[4] = {11, 12, 13, 14};
    kek_test_file_clear(&image_file);
    kek_test_file_bytes(&image_file, "KIMG", 4);
    kek_test_file_u16(&image_file, 1);
    kek_test_file_u16(&image_file, 2);
    kek_test_file_u16(&image_file, 2);
    kek_test_file_fill(&image_file, 0, 6);
    kek_test_file_bytes(&image_file, pixels, 4);
}

/* One triangle, version 1, no texture. */
static void write_kmf(void) {
    kek_test_file_clear(&model_file);
    kek_test_file_bytes(&model_file, "KMDL", 4);
    kek_test_file_u16(&model_file, 1);
    kek_test_file_u16(&model_file, 0);
    kek_test_file_u16(&model_file, 3);
    kek_test_file_u16(&model_file, 1);
    kek_test_file_u16(&model_file, 0);
    kek_test_file_u16(&model_file, 0);
    kek_test_file_u16(&model_file, 0);
    kek_test_file_u8(&model_file, 0);
    kek_test_file_u8(&model_file, 0);
    for (int v = 0; v < 3; ++v) {
        kek_test_file_f32(&model_file, (float)v);
        kek_test_file_f32(&model_file, (float)(v == 1));
        kek_test_file_f32(&model_file, 0.f);
    }
    for (uint16_t v = 0; v < 3; ++v) {
        kek_test_file_u16(&model_file, v);
        kek_test_file_u16(&model_file, 0xFFFF);
        kek_test_file_u16(&model_file, 0xFFFF);
    }
}

/* Writes desc and makes it level.klf. */
static KEK_FileLevelError write_level(void) {
    KEK_FileLevelError error;
    uint16_t index;

    memset(written[0].path, 0, sizeof(written[0].path));
    written[0].size = 0;
    error = kek_file_level_write(&provider.base, "out.klf", &desc, &index);
    if (error == KEK_FILE_LEVEL_OK) {
        kek_test_file_clear(&level_file);
        kek_test_file_bytes(&level_file, written[0].bytes, written[0].size);
        assets[0].size = level_file.size;
    }
    return error;
}

static uint32_t get_u32(size_t at) {
    const uint8_t* b = level_file.bytes + at;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void put_u8(size_t at, uint8_t v) {
    level_file.bytes[at] = v;
}

static void put_u16(size_t at, uint16_t v) {
    kek_test_file_patch_u16(&level_file, at, v);
}

static void put_u32(size_t at, uint32_t v) {
    put_u16(at, (uint16_t)(v & 0xFFFFu));
    put_u16(at + 2, (uint16_t)(v >> 16));
}

static void put_f32(size_t at, float f) {
    uint32_t v;
    memcpy(&v, &f, 4);
    put_u32(at, v);
}

/* Where field `field` of record `record` of the written section k is. */
static size_t at(int k, uint32_t record, uint32_t field) {
    size_t entry = HEADER_SIZE + (size_t)k * ENTRY_SIZE;
    return get_u32(entry + 4) + (size_t)record * get_u32(entry + 12) + field;
}

/* ---- Laying the sections out again ---- */

/* A section as relayout writes it: count records of record_size bytes, each
   the first bytes of the source record (data, source_size apart) padded
   with 0xAB, or all zeros without data. */
typedef struct Section {
    const uint8_t* data;
    uint32_t source_size;
    uint32_t count;
    uint32_t record_size;
    char tag[4];
} Section;

static Section sections[16];
static unsigned sections_count;
static uint8_t source[KEK_TEST_FILE_CAPACITY];

/* The file as written, as sections in its order: from the writer's output,
   not level.klf, which the last relayout may have changed. */
static void parse(void) {
    kek_test_file_clear(&level_file);
    kek_test_file_bytes(&level_file, written[0].bytes, written[0].size);
    memcpy(source, level_file.bytes, level_file.size);
    sections_count = (unsigned)source[6] | (unsigned)source[7] << 8;
    for (unsigned k = 0; k < sections_count; ++k) {
        size_t entry = HEADER_SIZE + k * ENTRY_SIZE;
        memcpy(sections[k].tag, source + entry, 4);
        sections[k].data = source + get_u32(entry + 4);
        sections[k].count = get_u32(entry + 8);
        sections[k].record_size = get_u32(entry + 12);
        sections[k].source_size = sections[k].record_size;
    }
}

static void relayout(void) {
    uint32_t offset = HEADER_SIZE + sections_count * ENTRY_SIZE;

    kek_test_file_clear(&level_file);
    kek_test_file_bytes(&level_file, "KLVL", 4);
    kek_test_file_u16(&level_file, 1);
    kek_test_file_u16(&level_file, (uint16_t)sections_count);
    kek_test_file_fill(&level_file, 0, 4);
    for (unsigned k = 0; k < sections_count; ++k) {
        kek_test_file_bytes(&level_file, sections[k].tag, 4);
        kek_test_file_u16(&level_file, (uint16_t)(offset & 0xFFFFu));
        kek_test_file_u16(&level_file, (uint16_t)(offset >> 16));
        kek_test_file_u16(&level_file, (uint16_t)(sections[k].count & 0xFFFFu));
        kek_test_file_u16(&level_file, (uint16_t)(sections[k].count >> 16));
        kek_test_file_u16(&level_file, (uint16_t)sections[k].record_size);
        kek_test_file_u16(&level_file, 0);
        offset += sections[k].count * sections[k].record_size;
    }
    for (unsigned k = 0; k < sections_count; ++k) {
        const Section* s = &sections[k];
        for (uint32_t i = 0; i < s->count; ++i) {
            if (!s->data) {
                kek_test_file_fill(&level_file, 0, s->record_size);
                continue;
            }
            if (s->record_size <= s->source_size) {
                kek_test_file_bytes(&level_file, s->data + (size_t)i * s->source_size, s->record_size);
            } else {
                kek_test_file_bytes(&level_file, s->data + (size_t)i * s->source_size, s->source_size);
                kek_test_file_fill(&level_file, 0xAB, s->record_size - s->source_size);
            }
        }
    }
    assets[0].size = level_file.size;
}

/* ---- Running it ---- */

static void start(size_t arena) {
    kek_test_init_arena(&e, arena);
    e.assets = &provider.base;
    free_models = kek_test_free_models(&e);
    free_textures = kek_test_free_textures(&e);
    free_bytes = kek_arena_available(&e);
}

void setUp(void) {
    assets[0] = (KEK_MemoryAsset){"level.klf", level_file.bytes, 0};
    assets[1] = (KEK_MemoryAsset){"model.kmf", model_file.bytes, 0};
    assets[2] = (KEK_MemoryAsset){"tex.kif", image_file.bytes, 0};
    kek_asset_memory_init(&provider, assets, 3);
    memset(written, 0, sizeof(written));
    written[0].bytes = written_bytes;
    written[0].capacity = sizeof(written_bytes);
    kek_asset_memory_set_files(&provider, written, 1);

    write_kif();
    write_kmf();
    assets[1].size = model_file.size;
    assets[2].size = image_file.size;
    good_desc();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    start(KEK_TEST_ARENA);
}

void tearDown(void) {
}

static KEK_FileLevelError load(void) {
    return kek_file_level_load(&e, "level.klf", &level, loaded, 4, &loaded_count);
}

static void assert_rejected(KEK_FileLevelError expected, KEK_FileLevelError actual) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected, actual, "not the error expected");
    TEST_ASSERT_EQUAL_UINT16(0, level.rooms_count);
    TEST_ASSERT_EQUAL_UINT32(0, level.solids_count);
    TEST_ASSERT_EQUAL_UINT16(0, loaded_count);
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_models, kek_test_free_models(&e), "a failed load kept a model slot");
    TEST_ASSERT_EQUAL_INT_MESSAGE(free_textures, kek_test_free_textures(&e), "a failed load kept a texture slot");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(free_bytes, kek_arena_available(&e), "a failed load kept arena memory");
}

static void reject(KEK_FileLevelError expected, uint16_t index) {
    assert_rejected(expected, load());
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(index, level.error_index, "not the index expected");
}

static void assert_box(KEK_AABB want, KEK_AABB got) {
    TEST_ASSERT_EQUAL_MEMORY(&want, &got, sizeof(want));
}

/* Everything the good desc says, as the loader gave it back. */
static void assert_good_level(void) {
    KEK_model* wall;
    KEK_texture* texture;

    TEST_ASSERT_EQUAL_UINT16(2, level.rooms_count);
    TEST_ASSERT_EQUAL_UINT16(1, level.portals_count);
    TEST_ASSERT_EQUAL_UINT32(3, level.solids_count);
    assert_box(ROOM0_WALLS[0].box, level.solids[0]);
    assert_box(ROOM0_FLOOR[0].box, level.solids[1]);
    assert_box(ROOM1_FLOOR[0].box, level.solids[2]);
    TEST_ASSERT_EQUAL_FLOAT(2.f, level.spawn.x);
    TEST_ASSERT_EQUAL_FLOAT(0.f, level.spawn.y);
    TEST_ASSERT_EQUAL_FLOAT(1.f, level.spawn.z);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, level.spawn_yaw);
    TEST_ASSERT_EQUAL_UINT16(0, level.spawn_room);

    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[0].volume_count);
    assert_box(rooms[0].volume[0], level.rooms[0].volume[0]);
    assert_box(rooms[1].volume[0], level.rooms[1].volume[0]);
    TEST_ASSERT_NOT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, level.rooms[0].models[0]);
    TEST_ASSERT_NOT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, level.rooms[0].models[1]);
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, level.rooms[0].models[2]);
    TEST_ASSERT_NOT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, level.rooms[1].models[0]);
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, level.rooms[1].models[1]);

    /* The walls wear the KIF, the floor its colours. */
    wall = kek_model_get(&e, level.rooms[0].models[0]);
    TEST_ASSERT_NOT_NULL(wall);
    texture = kek_texture_get(&e, wall->texture);
    TEST_ASSERT_NOT_NULL(texture);
    TEST_ASSERT_NOT_EQUAL_UINT32(kek_default_texture_handle(&e), wall->texture);
    TEST_ASSERT_EQUAL_UINT16(2, texture->width);
    TEST_ASSERT_EQUAL_UINT8(13, texture->data[2]);
    TEST_ASSERT_EQUAL_UINT32(KEK_TEXTURE_HANDLE_INVALID,
                             kek_model_get(&e, level.rooms[0].models[1])->texture);

    /* Portal rooms in axis order, whichever order the desc gave. */
    TEST_ASSERT_EQUAL_UINT8(2, level.portals[0].axis);
    TEST_ASSERT_EQUAL_UINT16(0, level.portals[0].rooms[0]);
    TEST_ASSERT_EQUAL_UINT16(1, level.portals[0].rooms[1]);
    TEST_ASSERT_EQUAL_UINT8(0, level.portals[0].closed);

    TEST_ASSERT_EQUAL_UINT16(3, loaded_count);
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_EQUAL_MEMORY(instances[i].class_name, loaded[i].class_name, KEK_LEVEL_CLASS_NAME);
        TEST_ASSERT_EQUAL_MEMORY(&instances[i].transform, &loaded[i].transform, sizeof(KEK_Transform3D));
        TEST_ASSERT_EQUAL_UINT16(instances[i].room, loaded[i].room);
        TEST_ASSERT_EQUAL_INT32(instances[i].params[0], loaded[i].params[0]);
        TEST_ASSERT_EQUAL_INT32(instances[i].params[1], loaded[i].params[1]);
    }
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, loaded[0].model));
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID, loaded[1].model);
    /* One model, loaded once for both instances. */
    TEST_ASSERT_EQUAL_UINT32(loaded[0].model, loaded[2].model);
}

/* ---- Files that load ---- */

void test_the_header_and_directory_are_as_documented(void) {
    uint32_t offset = HEADER_SIZE + SECTIONS * ENTRY_SIZE;
    const uint32_t counts[SECTIONS] = {sizeof("tex.kif") + sizeof("model.kmf"), 1, 1, 2, 3, 1, 1, 3};

    TEST_ASSERT_EQUAL_MEMORY("KLVL", level_file.bytes, 4);
    TEST_ASSERT_EQUAL_UINT8(1, level_file.bytes[4]);
    TEST_ASSERT_EQUAL_UINT8(0, level_file.bytes[5]);
    TEST_ASSERT_EQUAL_UINT8(SECTIONS, level_file.bytes[6]);
    TEST_ASSERT_EQUAL_UINT32(0, get_u32(8));
    for (unsigned k = 0; k < SECTIONS; ++k) {
        size_t entry = HEADER_SIZE + k * ENTRY_SIZE;
        TEST_ASSERT_EQUAL_MEMORY(TAGS[k], level_file.bytes + entry, 4);
        TEST_ASSERT_EQUAL_UINT32(offset, get_u32(entry + 4));
        TEST_ASSERT_EQUAL_UINT32(counts[k], get_u32(entry + 8));
        TEST_ASSERT_EQUAL_UINT32(RECORD_SIZES[k], get_u32(entry + 12));
        offset += counts[k] * RECORD_SIZES[k];
    }
    TEST_ASSERT_EQUAL_size_t(offset, level_file.size);

    /* A few fields where docs/formats.md puts them. */
    TEST_ASSERT_EQUAL_MEMORY("tex.kif\0model.kmf\0", level_file.bytes + at(STRS, 0, 0), 18);
    TEST_ASSERT_EQUAL_UINT32(8, get_u32(at(MODS, 0, 0)));
    TEST_ASSERT_EQUAL_UINT8(1, level_file.bytes[at(ROOM, 0, 144)]);
    TEST_ASSERT_EQUAL_UINT32(2, get_u32(at(ROOM, 1, 96)));
    TEST_ASSERT_EQUAL_UINT8(24, level_file.bytes[at(BRSH, 2, 24)]);
    TEST_ASSERT_EQUAL_UINT8(KEK_BRUSH_POS_Y, level_file.bytes[at(BRSH, 2, 25)]);
    TEST_ASSERT_EQUAL_UINT8(1, level_file.bytes[at(PORT, 0, 24)]);
    TEST_ASSERT_EQUAL_MEMORY("pickup\0\0\0\0\0\0\0\0\0\0", level_file.bytes + at(INST, 1, 0), 16);
    TEST_ASSERT_EQUAL_UINT8(0xFF, level_file.bytes[at(INST, 1, 52)]);
    TEST_ASSERT_EQUAL_UINT8(1, level_file.bytes[at(INST, 1, 54)]);
    TEST_ASSERT_EQUAL_UINT32(16, get_u32(at(INST, 0, 56)));
}

/* A room open to the sky: bit 0 of the byte at 145, the rest of the record
   as it was. */
void test_an_open_room_round_trips(void) {
    rooms[1].sky = 1;
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    TEST_ASSERT_EQUAL_UINT8(0, level_file.bytes[at(ROOM, 0, 145)]);
    TEST_ASSERT_EQUAL_UINT8(KEK_FILE_LEVEL_ROOM_SKY, level_file.bytes[at(ROOM, 1, 145)]);
    TEST_ASSERT_EQUAL_UINT8(0, level_file.bytes[at(ROOM, 1, 146)]);
    TEST_ASSERT_EQUAL_UINT8(0, level_file.bytes[at(ROOM, 1, 147)]);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].sky);
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[1].sky);

    /* In a record larger than this loader's too. */
    parse();
    sections[ROOM].record_size += 9;
    relayout();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].sky);
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[1].sky);
}

/* Every file written before the flag has 0 there: every room closed. Bits
   the loader does not know are not read. */
void test_a_file_from_before_room_flags_loads_every_room_closed(void) {
    rooms[1].sky = 1;
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    put_u8(at(ROOM, 1, 145), 0);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].sky);
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[1].sky);

    put_u8(at(ROOM, 1, 145), 0xFE);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[1].sky);
    put_u8(at(ROOM, 0, 145), 0xFF);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[0].sky);
}

void test_a_level_round_trips(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_locate(&level, (KEK_FVec3){2.f, 1.f, 6.f}, KEK_LEVEL_ROOM_NONE));
}

void test_a_loaded_level_takes_what_it_says_and_a_release_gives_it_back(void) {
    KEK_ArenaMark mark = kek_arena_mark(&e);

    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    /* Three rooms' models and the one model of the table; one texture. */
    TEST_ASSERT_EQUAL_INT(free_models - 4, kek_test_free_models(&e));
    TEST_ASSERT_EQUAL_INT(free_textures - 1, kek_test_free_textures(&e));
    kek_arena_release(&e, mark);
    TEST_ASSERT_EQUAL_INT(free_models, kek_test_free_models(&e));
    TEST_ASSERT_EQUAL_INT(free_textures, kek_test_free_textures(&e));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

void test_a_level_without_instances_or_textures_loads(void) {
    rooms[0].models[0].texture = NONE;
    desc.textures_count = 0;
    desc.instances_count = 0;
    desc.instances = 0;
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, kek_file_level_load(&e, "level.klf", &level, 0, 0, &loaded_count));
    TEST_ASSERT_EQUAL_UINT16(0, loaded_count);
    TEST_ASSERT_EQUAL_UINT16(2, level.rooms_count);
}

void test_an_unknown_section_is_skipped(void) {
    static const uint8_t extra[15] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

    parse();
    /* First and last, so that it is skipped wherever it is. */
    memmove(&sections[1], &sections[0], sizeof(sections[0]) * sections_count);
    sections[0] = (Section){extra, 5, 3, 5, {'X', 'T', 'R', 'A'}};
    sections[sections_count + 1] = (Section){0, 0, 0, 0, {'l', 'i', 't', 'e'}};
    sections_count += 2;
    relayout();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
}

void test_larger_records_are_read_for_what_is_known(void) {
    parse();
    for (unsigned k = TEXS; k < SECTIONS; ++k) {
        sections[k].record_size += 9;
    }
    relayout();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
}

/* ---- Files that do not ---- */

void test_smaller_records_are_rejected(void) {
    for (unsigned k = 0; k < SECTIONS; ++k) {
        parse();
        sections[k].record_size = k == STRS ? 2 : sections[k].record_size - 4;
        relayout();
        reject(KEK_FILE_LEVEL_BAD_SECTION, (uint16_t)k);
    }
}

void test_every_truncation_is_rejected(void) {
    size_t full = level_file.size;

    for (size_t size = 0; size < full; ++size) {
        KEK_FileLevelError error;
        assets[0].size = size;
        error = load();
        TEST_ASSERT_NOT_EQUAL_INT(KEK_FILE_LEVEL_OK, error);
        assert_rejected(error, error);
    }
}

void test_every_truncation_of_the_model_and_texture_is_rejected(void) {
    size_t full = model_file.size;

    for (size_t size = 0; size < full; ++size) {
        assets[1].size = size;
        reject(KEK_FILE_LEVEL_BAD_MODEL, 0);
    }
    assets[1].size = full;
    full = image_file.size;
    for (size_t size = 0; size < full; ++size) {
        assets[2].size = size;
        reject(KEK_FILE_LEVEL_BAD_TEXTURE, 0);
    }
}

void test_a_bad_magic_or_version_is_rejected(void) {
    const uint16_t versions[] = {0, 2, 0x0100, 0xFFFF};

    for (int i = 0; i < 4; ++i) {
        level_file.bytes[i] = (uint8_t)(level_file.bytes[i] ^ 0x20);
        reject(KEK_FILE_LEVEL_BAD_HEADER, 0);
        level_file.bytes[i] = (uint8_t)(level_file.bytes[i] ^ 0x20);
    }
    for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        put_u16(4, versions[i]);
        reject(KEK_FILE_LEVEL_BAD_HEADER, 0);
    }
}

void test_a_directory_past_the_limit_or_the_file_is_rejected(void) {
    put_u16(6, KEK_FILE_LEVEL_SECTIONS_MAX + 1);
    reject(KEK_FILE_LEVEL_BAD_HEADER, 0);
    /* As many entries as the limit allows, more than the file holds. */
    assets[0].size = HEADER_SIZE + 8 * ENTRY_SIZE;
    put_u16(6, 9);
    reject(KEK_FILE_LEVEL_BAD_HEADER, 0);
}

void test_a_section_past_the_end_of_the_file_is_rejected(void) {
    size_t entry = HEADER_SIZE + PORT * ENTRY_SIZE;
    uint32_t offset = get_u32(entry + 4);

    put_u32(entry + 4, (uint32_t)level_file.size + 1);
    reject(KEK_FILE_LEVEL_BAD_SECTION, PORT);
    put_u32(entry + 4, offset);
    put_u32(entry + 8, 0x10000000u);
    reject(KEK_FILE_LEVEL_BAD_SECTION, PORT);
    put_u32(entry + 8, 1);
    /* An unknown section is held to the file as well. */
    memcpy(level_file.bytes + entry, "XXXX", 4);
    put_u32(entry + 12, 0x80000000u);
    reject(KEK_FILE_LEVEL_BAD_SECTION, PORT);
}

void test_a_known_section_twice_or_no_spawn_is_rejected(void) {
    parse();
    sections[sections_count++] = sections[ROOM];
    relayout();
    reject(KEK_FILE_LEVEL_BAD_SECTION, (uint16_t)(sections_count - 1));

    parse();
    memcpy(sections[SPWN].tag, "SPWX", 4);
    relayout();
    reject(KEK_FILE_LEVEL_BAD_SECTION, SECTIONS);

    parse();
    sections[SPWN].count = 2;
    sections[SPWN].data = 0;
    relayout();
    reject(KEK_FILE_LEVEL_BAD_SECTION, SPWN);
}

/* Each count one past its limit, the records zeros: the count is refused
   before any of them is read. */
void test_counts_past_the_limits_are_rejected(void) {
    const struct {
        unsigned section;
        uint32_t count;
    } cases[] = {
        {STRS, KEK_FILE_LEVEL_STRINGS_MAX + 1}, {TEXS, KEK_FILE_LEVEL_TEXTURES_MAX + 1},
        {MODS, KEK_FILE_LEVEL_MODELS_MAX + 1},  {ROOM, KEK_LEVEL_ROOMS_MAX + 1},
        {BRSH, KEK_LEVEL_SOLIDS_MAX + 1},       {PORT, KEK_LEVEL_PORTALS_MAX + 1},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        parse();
        sections[cases[i].section].count = cases[i].count;
        sections[cases[i].section].data = 0;
        relayout();
        reject(KEK_FILE_LEVEL_TOO_MANY, (uint16_t)cases[i].section);
    }
    /* Instances past the capacity the caller gave. */
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    assert_rejected(KEK_FILE_LEVEL_TOO_MANY, kek_file_level_load(&e, "level.klf", &level, loaded, 2, &loaded_count));
    TEST_ASSERT_EQUAL_UINT16(INST, level.error_index);
}

void test_out_of_range_paths_are_rejected(void) {
    uint32_t strings = get_u32(HEADER_SIZE + 8);

    put_u32(at(TEXS, 0, 0), strings);
    reject(KEK_FILE_LEVEL_BAD_TEXTURE, 0);
    /* At the NUL of "tex.kif": an empty path. */
    put_u32(at(TEXS, 0, 0), 7);
    reject(KEK_FILE_LEVEL_BAD_TEXTURE, 0);
    put_u32(at(TEXS, 0, 0), 0);
    put_u32(at(MODS, 0, 0), 0xFFFFFFFFu);
    reject(KEK_FILE_LEVEL_BAD_MODEL, 0);
    put_u32(at(MODS, 0, 0), 8);
    /* The table's last string without its NUL. */
    put_u8(at(STRS, strings - 1, 0), 'x');
    reject(KEK_FILE_LEVEL_BAD_MODEL, 0);
}

void test_bad_rooms_are_rejected(void) {
    put_u8(at(ROOM, 1, 144), 0);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 1);
    put_u8(at(ROOM, 1, 144), KEK_LEVEL_ROOM_BOXES + 1);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 1);
    put_u8(at(ROOM, 1, 144), 1);

    /* Room 0's walls: texture one past the table, then brushes past the
       brush table, by their first and by their count. */
    put_u16(at(ROOM, 0, 96 + 6), 1);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 0);
    put_u16(at(ROOM, 0, 96 + 6), 0);
    put_u32(at(ROOM, 0, 96), 3);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 0);
    put_u32(at(ROOM, 0, 96), 0xFFFFFFFFu);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 0);
    put_u32(at(ROOM, 0, 96), 0);
    put_u16(at(ROOM, 0, 96 + 4), 4);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 0);
    put_u16(at(ROOM, 0, 96 + 4), 1);

    /* kek_level_build's own: a box with min above max, a repeat of 0 with a
       texture. */
    put_f32(at(ROOM, 1, 0), 5.f);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 1);
    put_f32(at(ROOM, 1, 0), 0.f);
    put_f32(at(ROOM, 0, 96 + 8), 0.f);
    reject(KEK_FILE_LEVEL_BAD_ROOM, 0);
}

void test_bad_brushes_are_rejected(void) {
    put_f32(at(BRSH, 1, 4), NAN);
    reject(KEK_FILE_LEVEL_BAD_BRUSH, 1);
    put_f32(at(BRSH, 1, 4), -0.5f);
    put_f32(at(BRSH, 2, 12), INFINITY);
    reject(KEK_FILE_LEVEL_BAD_BRUSH, 2);
    put_f32(at(BRSH, 2, 12), 4.f);
    put_f32(at(BRSH, 2, 0), 5.f);
    reject(KEK_FILE_LEVEL_BAD_BRUSH, 2);
    put_f32(at(BRSH, 2, 0), 0.f);
    put_u8(at(BRSH, 0, 25), KEK_BRUSH_ALL + 1);
    reject(KEK_FILE_LEVEL_BAD_BRUSH, 0);
}

void test_bad_portals_and_spawns_are_rejected(void) {
    put_u16(at(PORT, 0, 24), 2);
    reject(KEK_FILE_LEVEL_BAD_PORTAL, 0);
    put_u16(at(PORT, 0, 24), 1);
    put_u8(at(PORT, 0, 28), 2);
    reject(KEK_FILE_LEVEL_BAD_PORTAL, 0);
    put_u8(at(PORT, 0, 28), 0);
    /* Off room 1's volume, which starts at z 4. */
    put_f32(at(PORT, 0, 8), 4.5f);
    put_f32(at(PORT, 0, 20), 4.5f);
    reject(KEK_FILE_LEVEL_BAD_PORTAL, 0);
    put_f32(at(PORT, 0, 8), 4.f);
    put_f32(at(PORT, 0, 20), 4.f);

    put_f32(at(SPWN, 0, 12), NAN);
    reject(KEK_FILE_LEVEL_BAD_SPAWN, 0);
}

void test_bad_instances_are_rejected(void) {
    put_u16(at(INST, 1, 52), 1);
    reject(KEK_FILE_LEVEL_BAD_INSTANCE, 1);
    put_u16(at(INST, 1, 52), NONE);
    put_u16(at(INST, 1, 54), 2);
    reject(KEK_FILE_LEVEL_BAD_INSTANCE, 1);
    put_u16(at(INST, 1, 54), 1);
    put_f32(at(INST, 2, 40), INFINITY);
    reject(KEK_FILE_LEVEL_BAD_INSTANCE, 2);
    put_f32(at(INST, 2, 40), 2.f);
    put_u8(at(INST, 2, 15), 'x');
    reject(KEK_FILE_LEVEL_BAD_INSTANCE, 2);
    put_u8(at(INST, 2, 15), 0);
    put_u8(at(INST, 0, 0), 0);
    reject(KEK_FILE_LEVEL_BAD_INSTANCE, 0);
}

void test_missing_assets_are_rejected(void) {
    assets[2].path = "other.kif";
    reject(KEK_FILE_LEVEL_BAD_TEXTURE, 0);
    assets[2].path = "tex.kif";
    /* Loaded after the texture, so this is the path that has to give the
       texture back. */
    assets[1].path = "other.kmf";
    reject(KEK_FILE_LEVEL_BAD_MODEL, 0);
    assets[0].path = "other.klf";
    reject(KEK_FILE_LEVEL_NO_FILE, 0);
}

/* The rooms' models are built last; an arena that runs out part way has to
   give back the texture, the model and the rooms built so far. */
void test_an_arena_too_small_is_a_clean_failure(void) {
    size_t fits, overhead = KEK_TEST_ARENA - free_bytes;

    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    int failures[3] = {0, 0, 0};

    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    fits = free_bytes - kek_arena_available(&e);
    /* Up from nothing, past what the level keeps, until the staging on top
       fits too. */
    TEST_ASSERT_TRUE(fits > 0);
    for (size_t arena = 0;; arena += 16) {
        KEK_FileLevelError error;
        TEST_ASSERT_TRUE_MESSAGE(arena + overhead <= KEK_TEST_ARENA, "never loaded");
        start(arena + overhead);
        error = load();
        if (error == KEK_FILE_LEVEL_OK) {
            break;
        }
        TEST_ASSERT_TRUE(error == KEK_FILE_LEVEL_NO_MEMORY || error == KEK_FILE_LEVEL_BAD_TEXTURE
                         || error == KEK_FILE_LEVEL_BAD_MODEL);
        ++failures[error == KEK_FILE_LEVEL_NO_MEMORY ? 0 : (error == KEK_FILE_LEVEL_BAD_TEXTURE ? 1 : 2)];
        assert_rejected(error, error);
    }
    /* The texture is loaded first and the rooms built last: every stage ran
       out at some size. */
    TEST_ASSERT_TRUE(failures[0] > 0 && failures[1] > 0 && failures[2] > 0);
}

void test_null_arguments_are_rejected(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_NO_FILE, kek_file_level_load(&e, "level.klf", 0, loaded, 4, &loaded_count));
    assert_rejected(KEK_FILE_LEVEL_NO_FILE, kek_file_level_load(0, "level.klf", &level, loaded, 4, &loaded_count));
    assert_rejected(KEK_FILE_LEVEL_NO_FILE, kek_file_level_load(&e, 0, &level, loaded, 4, &loaded_count));
    assert_rejected(KEK_FILE_LEVEL_NO_FILE, kek_file_level_load(&e, "level.klf", &level, 0, 4, &loaded_count));
    e.assets = 0;
    assert_rejected(KEK_FILE_LEVEL_NO_FILE, load());
}

/* ---- The writer ---- */

static void refuse_to_write(KEK_FileLevelError expected, uint16_t index) {
    uint16_t got = 0xBEEF;
    memset(written[0].path, 0, sizeof(written[0].path));
    TEST_ASSERT_EQUAL_INT(expected, kek_file_level_write(&provider.base, "out.klf", &desc, &got));
    TEST_ASSERT_EQUAL_UINT16(index, got);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", written[0].path, "a refused desc opened a file");
    good_desc();
}

void test_the_writer_refuses_what_the_loader_would(void) {
    /* DJGPP's NAN is not a constant expression for a static initializer. */
    const KEK_Brush nan_brush[] = {{{{0.f, 0.f, 0.f}, {NAN, 1.f, 1.f}}, 1, 0}};
    static const char* const empty[] = {""};
    static const char* const nothing[] = {0};

    rooms[0].models[0].texture = 1;
    refuse_to_write(KEK_FILE_LEVEL_BAD_ROOM, 0);
    rooms[1].volume_count = 0;
    refuse_to_write(KEK_FILE_LEVEL_BAD_ROOM, 1);
    rooms[1].models[1] = (KEK_FileLevelGroup){0, 1, NONE, 0.f};
    refuse_to_write(KEK_FILE_LEVEL_BAD_ROOM, 1);
    rooms[1].models[1] = (KEK_FileLevelGroup){nan_brush, 1, NONE, 0.f};
    refuse_to_write(KEK_FILE_LEVEL_BAD_BRUSH, 3);
    desc.textures = empty;
    refuse_to_write(KEK_FILE_LEVEL_BAD_TEXTURE, 0);
    desc.models = nothing;
    refuse_to_write(KEK_FILE_LEVEL_BAD_MODEL, 0);
    memset(instances[2].class_name, 'x', KEK_LEVEL_CLASS_NAME);
    refuse_to_write(KEK_FILE_LEVEL_BAD_INSTANCE, 2);
    instances[1].model = 1;
    refuse_to_write(KEK_FILE_LEVEL_BAD_INSTANCE, 1);
    instances[0].room = 2;
    refuse_to_write(KEK_FILE_LEVEL_BAD_INSTANCE, 0);
    desc.spawn_yaw = INFINITY;
    refuse_to_write(KEK_FILE_LEVEL_BAD_SPAWN, 0);
    desc.rooms_count = KEK_LEVEL_ROOMS_MAX + 1;
    refuse_to_write(KEK_FILE_LEVEL_TOO_MANY, 0);
    desc.portals = 0;
    refuse_to_write(KEK_FILE_LEVEL_TOO_MANY, 0);
}

void test_a_writer_without_somewhere_to_write_fails(void) {
    KEK_MemoryAssetProvider read_only;

    kek_asset_memory_init(&read_only, assets, 3);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_NO_FILE, kek_file_level_write(&read_only.base, "out.klf", &desc, 0));
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_NO_FILE, kek_file_level_write(0, "out.klf", &desc, 0));
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_NO_FILE, kek_file_level_write(&provider.base, 0, &desc, 0));
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_NO_FILE, kek_file_level_write(&provider.base, "out.klf", 0, 0));
}

void test_a_short_write_is_reported(void) {
    size_t full = level_file.size;

    for (size_t capacity = 0; capacity < full; capacity += 7) {
        memset(written[0].path, 0, sizeof(written[0].path));
        written[0].capacity = capacity;
        TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_WRITE_FAILED,
                              kek_file_level_write(&provider.base, "out.klf", &desc, 0));
    }
    written[0].capacity = full;
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
}

/* ---- Baked light ----

   The good level lit by one light in the first room and baked; the five
   sections it adds after the eight (LITE, BAKE, CUTS, SHAD, RLIT). */

enum { LITE = SECTIONS, BAKE, CUTS, SHAD, RLIT };
#define LIT_SECTIONS 13u

static KEK_LevelLight lit_light;
static KEK_LevelLighting lighting;
static uint8_t lit_cuts[8];
static uint8_t lit_shades[4096];
static KEK_LevelRoomLight lit_rooms[2];
static KEK_LevelBaked baked;

static void lit_desc(void) {
    lit_light.position = (KEK_FVec3){2.f, 2.f, 2.f};
    lit_light.brightness = 1.5f;
    lit_light.radius = 5.f;
    memset(&lighting, 0, sizeof(lighting));
    lighting.lights = &lit_light;
    lighting.lights_count = 1;
    lighting.ambient = 0.2f;
    lighting.grid = 1.f;
    memset(&baked, 0, sizeof(baked));
    baked.cuts = lit_cuts;
    baked.cuts_count = sizeof(lit_cuts);
    baked.shades = lit_shades;
    baked.shades_count = sizeof(lit_shades);
    baked.rooms = lit_rooms;
    baked.rooms_count = 2;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_file_level_bake(&desc, &lighting, &baked, 0));
    desc.lighting = &lighting;
    desc.baked = &baked;
}

static void write_lit(void) {
    lit_desc();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
}

void test_a_lit_level_round_trips(void) {
    static const char* const tags[LIT_SECTIONS - SECTIONS] = {"LITE", "BAKE", "CUTS", "SHAD", "RLIT"};
    static const uint32_t sizes[LIT_SECTIONS - SECTIONS] = {24, 12, 1, 1, 20};
    uint32_t shade_at = 0;

    write_lit();
    TEST_ASSERT_EQUAL_UINT8(LIT_SECTIONS, level_file.bytes[6]);
    for (unsigned k = SECTIONS; k < LIT_SECTIONS; ++k) {
        TEST_ASSERT_EQUAL_MEMORY(tags[k - SECTIONS], level_file.bytes + HEADER_SIZE + (size_t)k * ENTRY_SIZE, 4);
        TEST_ASSERT_EQUAL_UINT32(sizes[k - SECTIONS], get_u32(HEADER_SIZE + k * ENTRY_SIZE + 12));
    }
    TEST_ASSERT_EQUAL_UINT32(3, get_u32(HEADER_SIZE + CUTS * ENTRY_SIZE + 8));
    TEST_ASSERT_EQUAL_UINT32(baked.shades_count, get_u32(HEADER_SIZE + SHAD * ENTRY_SIZE + 8));
    {
        float grid, radius;
        memcpy(&grid, level_file.bytes + at(BAKE, 0, 0), 4);
        memcpy(&radius, level_file.bytes + at(LITE, 0, 16), 4);
        TEST_ASSERT_EQUAL_FLOAT(1.f, grid);
        TEST_ASSERT_EQUAL_FLOAT(5.f, radius);
    }

    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    assert_good_level();
    for (uint16_t r = 0; r < 2; ++r) {
        TEST_ASSERT_EQUAL_UINT8(1, level.rooms[r].lit);
        TEST_ASSERT_EQUAL_MEMORY(&lit_rooms[r], &level.rooms[r].light, sizeof(KEK_LevelRoomLight));
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            KEK_model* m = kek_model_get(&e, level.rooms[r].models[g]);
            if (!m) {
                continue;
            }
            TEST_ASSERT_NOT_NULL(m->shades);
            TEST_ASSERT_EQUAL_MEMORY(lit_shades + shade_at, m->shades, m->verts_count);
            shade_at += m->verts_count;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(baked.shades_count, shade_at);
    /* The floor under the light is cut, something to load. */
    TEST_ASSERT_TRUE((lit_cuts[1] & KEK_BRUSH_POS_Y) != 0);
}

void test_a_level_without_light_loads_unlit(void) {
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    for (uint16_t r = 0; r < 2; ++r) {
        TEST_ASSERT_EQUAL_UINT8(0, level.rooms[r].lit);
        TEST_ASSERT_NULL(kek_model_get(&e, level.rooms[r].models[0])->shades);
    }
    /* Lights alone, never baked: written, checked, and the level unlit. */
    lit_desc();
    desc.baked = 0;
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, write_level());
    TEST_ASSERT_EQUAL_UINT8(SECTIONS + 1, level_file.bytes[6]);
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].lit);
}

void test_every_truncation_of_a_lit_level_is_rejected(void) {
    size_t full;
    write_lit();
    full = level_file.size;
    for (size_t size = 0; size < full; ++size) {
        KEK_FileLevelError error;
        assets[0].size = size;
        error = load();
        TEST_ASSERT_NOT_EQUAL_INT(KEK_FILE_LEVEL_OK, error);
        assert_rejected(error, error);
    }
}

/* One field of a good lit file changed at a time. */
static void reject_patched(size_t at_byte, float value, KEK_FileLevelError expected, uint16_t index) {
    write_lit();
    put_f32(at_byte, value);
    reject(expected, index);
}

void test_bad_light_is_rejected(void) {
    write_lit();
    reject_patched(at(LITE, 0, 16), 0.f, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(LITE, 0, 12), -1.f, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(LITE, 0, 4), NAN, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(BAKE, 0, 0), 0.f, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(BAKE, 0, 0), INFINITY, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(BAKE, 0, 4), 1.5f, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    reject_patched(at(RLIT, 1, 12), 2.f, KEK_FILE_LEVEL_BAD_LIGHT, 1);
    reject_patched(at(RLIT, 1, 16), -0.5f, KEK_FILE_LEVEL_BAD_LIGHT, 1);
    reject_patched(at(RLIT, 0, 0), NAN, KEK_FILE_LEVEL_BAD_LIGHT, 0);
    /* A cut past the six sides; a cut taken away, which leaves SHAD the
       wrong length for the geometry. */
    write_lit();
    put_u8(at(CUTS, 2, 0), 64);
    reject(KEK_FILE_LEVEL_BAD_LIGHT, 2);
    write_lit();
    put_u8(at(CUTS, 1, 0), 0);
    assert_rejected(KEK_FILE_LEVEL_BAD_LIGHT, load());
    /* A grid of another step cuts differently: the shades do not fit. */
    reject_patched(at(BAKE, 0, 0), 2.f, KEK_FILE_LEVEL_BAD_LIGHT, 0);
}

void test_light_sections_that_do_not_fit_are_rejected(void) {
    /* Counts off by one: fewer shades, cuts or room lights than there are
       vertices, brushes or rooms. */
    static const unsigned which[3] = {SHAD, CUTS, RLIT};
    for (int i = 0; i < 3; ++i) {
        write_lit();
        parse();
        --sections[which[i]].count;
        relayout();
        assert_rejected(KEK_FILE_LEVEL_BAD_LIGHT, load());
    }
    /* Half a bake: BAKE without the rest, the rest without BAKE. */
    for (unsigned k = BAKE; k <= RLIT; ++k) {
        write_lit();
        parse();
        memcpy(sections[k].tag, "XXXX", 4);
        relayout();
        assert_rejected(KEK_FILE_LEVEL_BAD_LIGHT, load());
    }
    /* Two bakes; byte sections of records that are not a byte; records
       smaller than this loader's. */
    write_lit();
    parse();
    sections[BAKE].count = 2;
    relayout();
    reject(KEK_FILE_LEVEL_BAD_SECTION, BAKE);
    for (unsigned k = LITE; k <= RLIT; ++k) {
        write_lit();
        parse();
        sections[k].record_size = (k == CUTS || k == SHAD) ? 2u : sections[k].record_size - 4u;
        relayout();
        reject(KEK_FILE_LEVEL_BAD_SECTION, (uint16_t)k);
    }
    /* More lights than the limit. */
    write_lit();
    parse();
    sections[LITE].count = KEK_LEVEL_LIGHTS_MAX + 1;
    sections[LITE].data = 0;
    relayout();
    reject(KEK_FILE_LEVEL_TOO_MANY, LITE);
    /* Larger records are read for what is known. */
    write_lit();
    parse();
    sections[LITE].record_size += 8;
    sections[BAKE].record_size += 8;
    sections[RLIT].record_size += 8;
    relayout();
    TEST_ASSERT_EQUAL_INT(KEK_FILE_LEVEL_OK, load());
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[1].lit);
}

void test_the_writer_refuses_light_the_loader_would(void) {
    KEK_LevelLight bad;

    lit_desc();
    --baked.shades_count;
    refuse_to_write(KEK_FILE_LEVEL_BAD_LIGHT, 0);
    lit_desc();
    lit_cuts[0] = 64;
    refuse_to_write(KEK_FILE_LEVEL_BAD_LIGHT, 0);
    lit_desc();
    lit_rooms[1].brightness = 2.f;
    refuse_to_write(KEK_FILE_LEVEL_BAD_LIGHT, 1);
    lit_desc();
    baked.grid = 0.f;
    refuse_to_write(KEK_FILE_LEVEL_BAD_LIGHT, 0);
    lit_desc();
    bad = lit_light;
    bad.radius = -1.f;
    lighting.lights = &bad;
    refuse_to_write(KEK_FILE_LEVEL_BAD_LIGHT, 0);
    lit_desc();
    lighting.lights_count = KEK_LEVEL_LIGHTS_MAX + 1;
    refuse_to_write(KEK_FILE_LEVEL_TOO_MANY, 0);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_the_header_and_directory_are_as_documented);
    RUN_TEST(test_a_level_round_trips);
    RUN_TEST(test_an_open_room_round_trips);
    RUN_TEST(test_a_file_from_before_room_flags_loads_every_room_closed);
    RUN_TEST(test_a_loaded_level_takes_what_it_says_and_a_release_gives_it_back);
    RUN_TEST(test_a_level_without_instances_or_textures_loads);
    RUN_TEST(test_an_unknown_section_is_skipped);
    RUN_TEST(test_larger_records_are_read_for_what_is_known);
    RUN_TEST(test_smaller_records_are_rejected);
    RUN_TEST(test_every_truncation_is_rejected);
    RUN_TEST(test_every_truncation_of_the_model_and_texture_is_rejected);
    RUN_TEST(test_a_bad_magic_or_version_is_rejected);
    RUN_TEST(test_a_directory_past_the_limit_or_the_file_is_rejected);
    RUN_TEST(test_a_section_past_the_end_of_the_file_is_rejected);
    RUN_TEST(test_a_known_section_twice_or_no_spawn_is_rejected);
    RUN_TEST(test_counts_past_the_limits_are_rejected);
    RUN_TEST(test_out_of_range_paths_are_rejected);
    RUN_TEST(test_bad_rooms_are_rejected);
    RUN_TEST(test_bad_brushes_are_rejected);
    RUN_TEST(test_bad_portals_and_spawns_are_rejected);
    RUN_TEST(test_bad_instances_are_rejected);
    RUN_TEST(test_missing_assets_are_rejected);
    RUN_TEST(test_an_arena_too_small_is_a_clean_failure);
    RUN_TEST(test_null_arguments_are_rejected);
    RUN_TEST(test_the_writer_refuses_what_the_loader_would);
    RUN_TEST(test_a_writer_without_somewhere_to_write_fails);
    RUN_TEST(test_a_short_write_is_reported);
    RUN_TEST(test_a_lit_level_round_trips);
    RUN_TEST(test_a_level_without_light_loads_unlit);
    RUN_TEST(test_every_truncation_of_a_lit_level_is_rejected);
    RUN_TEST(test_bad_light_is_rejected);
    RUN_TEST(test_light_sections_that_do_not_fit_are_rejected);
    RUN_TEST(test_the_writer_refuses_light_the_loader_would);
    return UNITY_END();
}
