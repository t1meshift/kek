#ifndef KEK_FILE_LEVEL_H
#define KEK_FILE_LEVEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_3d.h"
#include "kek_asset.h"
#include "kek_brush.h"
#include "kek_level.h"
#include "kek_macro.h"

/* .klf, a level on disk: what kek_level_build is given, with textures and
   models named by path instead of by handle, plus the level's instances, the
   things placed in it. docs/formats.md has the layout byte by byte.

   The file is a header, a directory of sections and the sections. A section
   is an array of fixed-size records with a four-byte tag; the directory says
   where each one starts, how many records it has and how large one record
   is. That is what lets the format grow without breaking a reader:
   - A section whose tag the loader does not know is skipped. Baked light
     (each brush side's cut, a shade byte per vertex, each room's light)
     arrived that way, as new sections, without a version bump.
   - A record larger than this loader's is read for the fields it knows and
     the rest skipped: a later version appends fields to the end of a record
     and this one still reads the file.
   - A record smaller than this loader's is refused. Version 1 is the first,
     so a smaller record is a broken file, not an old one; a later loader
     reading a version 1 file is the one that has to supply defaults for the
     fields it appended.
   - A reserved byte, written as 0 and never read, can become a field whose
     0 means what older files meant: a room's flags (open to the sky).
   The version changes only for a change older readers would get wrong.

   There is no Python writer: kek_file_level_write below is the format's
   writer, and the round-trip tests hold it to the loader. */

#define KEK_FILE_LEVEL_VERSION 1u

/* Index fields that point nowhere: a group without a texture, an instance
   without a model or outside every room (KEK_LEVEL_ROOM_NONE). */
#define KEK_FILE_LEVEL_NONE 0xFFFFu
KEK_STATIC_ASSERT_DECL(klf_none_is_room_none, KEK_FILE_LEVEL_NONE == KEK_LEVEL_ROOM_NONE);

/* Limits of the format beyond kek_level's own (rooms, portals, brushes as
   solids). Each bounds what the loader stages from the arena's high end. */
#define KEK_FILE_LEVEL_SECTIONS_MAX 64u
#define KEK_FILE_LEVEL_TEXTURES_MAX 64u
#define KEK_FILE_LEVEL_MODELS_MAX 64u
/* Bytes of the string table, every path with its NUL. */
#define KEK_FILE_LEVEL_STRINGS_MAX 16384u

/* An instance's class: "grunt", "pickup". NUL-terminated within, NUL-padded,
   not empty. */
#define KEK_LEVEL_CLASS_NAME 16
/* Integers an instance carries for the game to interpret: a patrol's far
   end, how many coins a chest holds. */
#define KEK_LEVEL_INSTANCE_PARAMS 2

/* ---- On disk ---- */

/* Every struct below is read with one read of its size, so its layout is the
   format: the asserts after each are the numbers in docs/formats.md.
   Little-endian, floats IEEE-754 binary32, as KMF and KIF. */

typedef struct KEK_FileLevel_Header {
    char magic[4];           /* "KLVL" */
    uint16_t version;        /* KEK_FILE_LEVEL_VERSION */
    uint16_t sections_count; /* directory entries right after the header */
    uint32_t reserved;       /* written as 0 */
} KEK_FileLevel_Header;

KEK_STATIC_ASSERT_DECL(klf_header_size, sizeof(KEK_FileLevel_Header) == 12);
KEK_STATIC_ASSERT_DECL(klf_header_magic, offsetof(KEK_FileLevel_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(klf_header_version, offsetof(KEK_FileLevel_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(klf_header_sections, offsetof(KEK_FileLevel_Header, sections_count) == 6);
KEK_STATIC_ASSERT_DECL(klf_header_reserved, offsetof(KEK_FileLevel_Header, reserved) == 8);

typedef struct KEK_FileLevel_Section {
    char tag[4];             /* "ROOM", ...; not NUL-terminated */
    uint32_t offset;         /* from the start of the file */
    uint32_t count;          /* records */
    uint32_t record_size;    /* bytes a record */
} KEK_FileLevel_Section;

KEK_STATIC_ASSERT_DECL(klf_section_size, sizeof(KEK_FileLevel_Section) == 16);
KEK_STATIC_ASSERT_DECL(klf_section_tag, offsetof(KEK_FileLevel_Section, tag) == 0);
KEK_STATIC_ASSERT_DECL(klf_section_offset, offsetof(KEK_FileLevel_Section, offset) == 4);
KEK_STATIC_ASSERT_DECL(klf_section_count, offsetof(KEK_FileLevel_Section, count) == 8);
KEK_STATIC_ASSERT_DECL(klf_section_record_size, offsetof(KEK_FileLevel_Section, record_size) == 12);

/* "STRS": the string table, records of one byte. Paths are offsets into it,
   each to a NUL-terminated string that ends inside the table. */

/* "TEXS" and "MODS": a KIF and a KMF each, by path. */
typedef struct KEK_FileLevel_Path {
    uint32_t path;           /* offset into STRS */
} KEK_FileLevel_Path;

KEK_STATIC_ASSERT_DECL(klf_path_size, sizeof(KEK_FileLevel_Path) == 4);

typedef struct KEK_FileLevel_Box {
    float min[3];
    float max[3];
} KEK_FileLevel_Box;

KEK_STATIC_ASSERT_DECL(klf_box_size, sizeof(KEK_FileLevel_Box) == 24);
KEK_STATIC_ASSERT_DECL(klf_box_max, offsetof(KEK_FileLevel_Box, max) == 12);

/* A room's brush group: a run of BRSH, a texture and its repeat. */
typedef struct KEK_FileLevel_Group {
    uint32_t brushes_first;  /* into BRSH */
    uint16_t brushes_count;  /* 0: no group */
    uint16_t texture;        /* into TEXS, or KEK_FILE_LEVEL_NONE: each brush its colour */
    float repeat;
} KEK_FileLevel_Group;

KEK_STATIC_ASSERT_DECL(klf_group_size, sizeof(KEK_FileLevel_Group) == 12);
KEK_STATIC_ASSERT_DECL(klf_group_count, offsetof(KEK_FileLevel_Group, brushes_count) == 4);
KEK_STATIC_ASSERT_DECL(klf_group_texture, offsetof(KEK_FileLevel_Group, texture) == 6);
KEK_STATIC_ASSERT_DECL(klf_group_repeat, offsetof(KEK_FileLevel_Group, repeat) == 8);

/* "ROOM". flags took the first of three bytes that version 1 wrote as 0
   and never read, rather than a section or a longer record: every file
   written before it says 0 there, which is a closed room, as those levels
   were; a loader from before it skips the byte and draws every room
   closed, which is what it did. A section of a byte a room would have had
   to be checked against ROOM's count, for one bit. */
#define KEK_FILE_LEVEL_ROOM_SKY 1u   /* open to the sky (KEK_LevelRoom.sky) */

typedef struct KEK_FileLevel_Room {
    KEK_FileLevel_Box volume[KEK_LEVEL_ROOM_BOXES];
    KEK_FileLevel_Group groups[KEK_LEVEL_ROOM_MODELS];
    uint8_t volume_count;    /* 1 to KEK_LEVEL_ROOM_BOXES */
    /* KEK_FILE_LEVEL_ROOM_* bits; the others are written as 0 and not
       read, left for later flags the same way. */
    uint8_t flags;
    uint8_t reserved[2];
} KEK_FileLevel_Room;

KEK_STATIC_ASSERT_DECL(klf_room_size, sizeof(KEK_FileLevel_Room) == 148);
KEK_STATIC_ASSERT_DECL(klf_room_groups, offsetof(KEK_FileLevel_Room, groups) == 96);
KEK_STATIC_ASSERT_DECL(klf_room_volume_count, offsetof(KEK_FileLevel_Room, volume_count) == 144);
KEK_STATIC_ASSERT_DECL(klf_room_flags, offsetof(KEK_FileLevel_Room, flags) == 145);

/* "BRSH": KEK_Brush. */
typedef struct KEK_FileLevel_Brush {
    KEK_FileLevel_Box box;   /* finite, min not above max */
    uint8_t color;
    uint8_t sides;           /* KEK_BRUSH_* bits, 0 for all six */
    uint16_t reserved;
} KEK_FileLevel_Brush;

KEK_STATIC_ASSERT_DECL(klf_brush_size, sizeof(KEK_FileLevel_Brush) == 28);
KEK_STATIC_ASSERT_DECL(klf_brush_color, offsetof(KEK_FileLevel_Brush, color) == 24);
KEK_STATIC_ASSERT_DECL(klf_brush_sides, offsetof(KEK_FileLevel_Brush, sides) == 25);

/* "PORT": KEK_LevelPortalDesc. */
typedef struct KEK_FileLevel_Portal {
    KEK_FileLevel_Box rect;
    uint16_t rooms[2];
    uint8_t closed;          /* 0 or 1 */
    uint8_t reserved[3];
} KEK_FileLevel_Portal;

KEK_STATIC_ASSERT_DECL(klf_portal_size, sizeof(KEK_FileLevel_Portal) == 32);
KEK_STATIC_ASSERT_DECL(klf_portal_rooms, offsetof(KEK_FileLevel_Portal, rooms) == 24);
KEK_STATIC_ASSERT_DECL(klf_portal_closed, offsetof(KEK_FileLevel_Portal, closed) == 28);

/* "SPWN": exactly one record. */
typedef struct KEK_FileLevel_Spawn {
    float position[3];
    float yaw;
} KEK_FileLevel_Spawn;

KEK_STATIC_ASSERT_DECL(klf_spawn_size, sizeof(KEK_FileLevel_Spawn) == 16);
KEK_STATIC_ASSERT_DECL(klf_spawn_yaw, offsetof(KEK_FileLevel_Spawn, yaw) == 12);

/* "INST": KEK_LevelInstance, with its model an index into MODS. */
typedef struct KEK_FileLevel_Instance {
    char class_name[KEK_LEVEL_CLASS_NAME];
    float position[3];
    float rotation[3];       /* radians, as KEK_Transform3D */
    float scale[3];
    uint16_t model;          /* into MODS, or KEK_FILE_LEVEL_NONE */
    uint16_t room;           /* into ROOM, or KEK_FILE_LEVEL_NONE */
    int32_t params[KEK_LEVEL_INSTANCE_PARAMS];
} KEK_FileLevel_Instance;

KEK_STATIC_ASSERT_DECL(klf_instance_size, sizeof(KEK_FileLevel_Instance) == 64);
KEK_STATIC_ASSERT_DECL(klf_instance_position, offsetof(KEK_FileLevel_Instance, position) == 16);
KEK_STATIC_ASSERT_DECL(klf_instance_rotation, offsetof(KEK_FileLevel_Instance, rotation) == 28);
KEK_STATIC_ASSERT_DECL(klf_instance_scale, offsetof(KEK_FileLevel_Instance, scale) == 40);
KEK_STATIC_ASSERT_DECL(klf_instance_model, offsetof(KEK_FileLevel_Instance, model) == 52);
KEK_STATIC_ASSERT_DECL(klf_instance_room, offsetof(KEK_FileLevel_Instance, room) == 54);
KEK_STATIC_ASSERT_DECL(klf_instance_params, offsetof(KEK_FileLevel_Instance, params) == 56);

/* ---- Baked light (kek_level.h), five sections a lit level adds ----

   All of them or none: BAKE says the level is lit, and then CUTS, SHAD and
   RLIT have to be there; a file without BAKE loads unlit, as one written
   before light did. LITE may come without the rest, lights that were never
   baked. A loader that predates them skips them all. */

/* "LITE": the lights the bake was given, so that a tool can bake again.
   The loader checks them and does not keep them: the level's light is the
   bake's result, not its lights. */
typedef struct KEK_FileLevel_Light {
    float position[3];
    float brightness;        /* at least 0 */
    float radius;            /* above 0 */
    uint32_t reserved;
} KEK_FileLevel_Light;

KEK_STATIC_ASSERT_DECL(klf_light_size, sizeof(KEK_FileLevel_Light) == 24);
KEK_STATIC_ASSERT_DECL(klf_light_brightness, offsetof(KEK_FileLevel_Light, brightness) == 12);
KEK_STATIC_ASSERT_DECL(klf_light_radius, offsetof(KEK_FileLevel_Light, radius) == 16);

/* "BAKE": exactly one record in a lit level. */
typedef struct KEK_FileLevel_Bake {
    float grid;              /* the cut's step; above 0 */
    float ambient;           /* what the bake was given, 0..1; for a tool */
    uint32_t reserved;
} KEK_FileLevel_Bake;

KEK_STATIC_ASSERT_DECL(klf_bake_size, sizeof(KEK_FileLevel_Bake) == 12);
KEK_STATIC_ASSERT_DECL(klf_bake_ambient, offsetof(KEK_FileLevel_Bake, ambient) == 4);

/* "CUTS": a byte a brush, as many as BRSH has and in its order: the sides
   cut on the grid, KEK_BRUSH_* bits. "SHAD": a byte a vertex of the rooms'
   models, in the order kek_level_build makes them. Records of one byte, as
   STRS. */

/* "RLIT": KEK_LevelRoomLight, one a room. */
typedef struct KEK_FileLevel_RoomLight {
    float direction[3];
    float ambient;           /* 0..1 */
    float brightness;        /* 0..1 */
} KEK_FileLevel_RoomLight;

KEK_STATIC_ASSERT_DECL(klf_room_light_size, sizeof(KEK_FileLevel_RoomLight) == 20);
KEK_STATIC_ASSERT_DECL(klf_room_light_ambient, offsetof(KEK_FileLevel_RoomLight, ambient) == 12);
KEK_STATIC_ASSERT_DECL(klf_room_light_brightness, offsetof(KEK_FileLevel_RoomLight, brightness) == 16);

/* Most bytes of SHAD: a few hundred thousand vertices is far past what a
   level's rooms draw, and this bounds the staging. */
#define KEK_FILE_LEVEL_SHADES_MAX 1048576u

/* ---- In memory ---- */

/* A thing placed in the level, as the loader hands it to the game. What it
   is, a grunt, a pickup, a door, is the game's business: the engine loads
   its model and gives it the rest as the file has it. */
typedef struct KEK_LevelInstance {
    char class_name[KEK_LEVEL_CLASS_NAME]; /* NUL-terminated, NUL-padded */
    KEK_ModelHandle model;                 /* KEK_MODEL_HANDLE_INVALID when none */
    KEK_Transform3D transform;
    uint16_t room;                         /* KEK_LEVEL_ROOM_NONE when none */
    int32_t params[KEK_LEVEL_INSTANCE_PARAMS];
} KEK_LevelInstance;

/* What the writer is given: kek_level_build's desc with textures and models
   as indices into tables of paths, since a file cannot hold a handle.
   Paths are as the provider resolves them, as a KMF names its texture. */
typedef struct KEK_FileLevelGroup {
    const KEK_Brush* brushes;
    uint16_t count;          /* 0: no group */
    uint16_t texture;        /* into textures, or KEK_FILE_LEVEL_NONE */
    float repeat;
} KEK_FileLevelGroup;

typedef struct KEK_FileLevelRoom {
    KEK_FileLevelGroup models[KEK_LEVEL_ROOM_MODELS];
    KEK_AABB volume[KEK_LEVEL_ROOM_BOXES];
    uint8_t volume_count;
    uint8_t sky;             /* 1: open to the sky, as KEK_LevelRoomDesc.sky */
} KEK_FileLevelRoom;

typedef struct KEK_FileLevelInstance {
    char class_name[KEK_LEVEL_CLASS_NAME];
    KEK_Transform3D transform;
    uint16_t model;          /* into models, or KEK_FILE_LEVEL_NONE */
    uint16_t room;           /* into rooms, or KEK_LEVEL_ROOM_NONE */
    int32_t params[KEK_LEVEL_INSTANCE_PARAMS];
} KEK_FileLevelInstance;

typedef struct KEK_FileLevelDesc {
    const char* const* textures;
    uint16_t textures_count;
    const char* const* models;
    uint16_t models_count;
    const KEK_FileLevelRoom* rooms;
    uint16_t rooms_count;
    const KEK_LevelPortalDesc* portals;
    uint16_t portals_count;
    const KEK_FileLevelInstance* instances;
    uint16_t instances_count;
    KEK_FVec3 spawn;
    float spawn_yaw;
    /* The lights, written as LITE and the ambient into BAKE; null for none. */
    const KEK_LevelLighting* lighting;
    /* What kek_file_level_bake made of them, written as BAKE, CUTS, SHAD and
       RLIT; null for a level that loads unlit. */
    const KEK_LevelBaked* baked;
} KEK_FileLevelDesc;

/* Why a load or a write stopped. Where it says so, the index of what it
   stopped at is level->error_index for a load and *out_index for a write. */
typedef enum KEK_FileLevelError {
    KEK_FILE_LEVEL_OK = 0,
    /* No engine, provider, path or level; the file is not there; or, writing,
       the provider does not write or would not open it. */
    KEK_FILE_LEVEL_NO_FILE,
    /* Not "KLVL", not version 1, more than KEK_FILE_LEVEL_SECTIONS_MAX
       sections, or a directory that runs past the end of the file. */
    KEK_FILE_LEVEL_BAD_HEADER,
    /* A section that runs past the end of the file, or one this loader
       knows given twice, with records smaller than its own, a string table
       (or CUTS or SHAD) whose records are not one byte, or a spawn (or BAKE)
       section without exactly one record. The index is the directory entry; the number of entries
       when there is no spawn section at all. */
    KEK_FILE_LEVEL_BAD_SECTION,
    /* More than a limit: rooms, portals, brushes (each is a solid), textures,
       models, string bytes, or instances past the capacity the caller gave;
       the index is the directory entry. Or kek_level_build's
       KEK_LEVEL_TOO_MANY, with its index. */
    KEK_FILE_LEVEL_TOO_MANY,
    /* A texture whose path is not a string of the table, or which did not
       load as a KIF. The index is the texture. */
    KEK_FILE_LEVEL_BAD_TEXTURE,
    /* The same for a model and KMF. */
    KEK_FILE_LEVEL_BAD_MODEL,
    /* A room with a volume count out of range, a group's brushes past the
       brush table or past KEK_BRUSH_MODEL_MAX, a texture index past the
       table; or kek_level_build's KEK_LEVEL_BAD_ROOM. The index is the
       room. */
    KEK_FILE_LEVEL_BAD_ROOM,
    /* A brush not finite, with min above max, or sides past KEK_BRUSH_ALL.
       The index is the brush. */
    KEK_FILE_LEVEL_BAD_BRUSH,
    /* kek_level_build's KEK_LEVEL_BAD_PORTAL, or closed not 0 or 1. The
       index is the portal. */
    KEK_FILE_LEVEL_BAD_PORTAL,
    /* A spawn not finite. */
    KEK_FILE_LEVEL_BAD_SPAWN,
    /* An instance whose class is empty or not NUL-terminated, whose model
       or room is past its table and not KEK_FILE_LEVEL_NONE, or whose
       transform is not finite. The index is the instance. */
    KEK_FILE_LEVEL_BAD_INSTANCE,
    /* The arena could not hold the staging, or kek_level_build's
       KEK_LEVEL_NO_MEMORY, with its index. */
    KEK_FILE_LEVEL_NO_MEMORY,
    /* Writing only: a write came up short or the flush failed. What is left
       at the path is the provider's (kek_asset.h). */
    KEK_FILE_LEVEL_WRITE_FAILED,
    /* Baked light that does not fit: BAKE without CUTS, SHAD or RLIT, or
       those without BAKE; CUTS not one a brush or RLIT not one a room; a
       grid not above 0 or an ambient outside 0..1; a light, a cut or a room
       light out of range; or SHAD not exactly the vertices the cuts make
       (kek_level_build's KEK_LEVEL_BAD_LIGHT). The index is the directory
       entry, the light, or the room. */
    KEK_FILE_LEVEL_BAD_LIGHT
} KEK_FileLevelError;

/* Loads a .klf: its textures and models into the arena, its level built
   into `level` as kek_level_build builds it, and its instances into
   instances[0..*out_count), at most `capacity` of them (instances may be
   null when capacity is 0).

   Memory: take a kek_arena_mark before, as for kek_level_build, and release
   it with the level; the textures, the models and the rooms' models are all
   above it. Each model of the table is loaded once, however many instances
   use it. Textures go through kek_file_image_load, so one already loaded
   from the same path, before the mark or by a model of this level, is
   shared rather than loaded again, and a release leaves one from before
   the mark where it is. The file's records are staged in temporaries off the arena's high
   end, sized by the section counts, and given back before this returns:
   records are read one at a time into what kek_level_build takes (brushes,
   room and portal descs) and the string table, so the largest level the
   limits allow stages under 80 KB, on top of what kek_level_build takes
   for itself. Instances go straight into the caller's array.

   On any failure nothing stays: every texture and model the load created is
   destroyed, the arena is as it was, level->rooms_count is 0 and
   level->error_index says where it stopped (KEK_FileLevelError says what
   it means), and *out_count is 0. Everything is checked before anything is
   loaded, so a bad file costs no texture or model loads. */
KEK_FileLevelError kek_file_level_load(KEK_engine* e, const char* path, KEK_Level* level,
                                       KEK_LevelInstance* instances, uint16_t capacity, uint16_t* out_count);

/* Writes desc to path through provider's open_write, flushes and closes it.
   The records go through the checks the loader makes of them (indices,
   strings, finiteness, limits), so the writer does not write what the
   loader would refuse for those; whether the geometry builds (portals on
   their rooms' volumes, the arena) is kek_level_build's, at load. *out_index,
   when given, says which room, brush, instance, texture or model a refusal
   is about. Needs no engine: a level tool can run without one. */
KEK_FileLevelError kek_file_level_write(KEK_AssetProvider* provider, const char* path,
                                        const KEK_FileLevelDesc* desc, uint16_t* out_index);

/* kek_level_bake_light over a writer's desc, for a level tool: bake, point
   desc->baked at the result, write. Its errors are kek_level_bake_light's
   (kek_level.h), *out_index the room or light. */
KEK_LevelError kek_file_level_bake(const KEK_FileLevelDesc* desc, const KEK_LevelLighting* lighting,
                                   KEK_LevelBaked* out, uint16_t* out_index);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_LEVEL_H
