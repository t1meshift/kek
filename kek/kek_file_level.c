#include "kek_file_level.h"

#include <float.h>
#include <math.h>
#include <string.h>
#include "kek_arena.h"
#include "kek_file_image.h"
#include "kek_file_model.h"
#include "kek_internal.h"

/* The sections this loader knows, in the order the writer writes them and
   the loader reads them: the eight every file has, then baked light's,
   which only a lit level has. */
enum {
    KLF_STRS_,
    KLF_TEXS_,
    KLF_MODS_,
    KLF_ROOM_,
    KLF_BRSH_,
    KLF_PORT_,
    KLF_SPWN_,
    KLF_INST_,
    KLF_BASE_,
    KLF_LITE_ = KLF_BASE_,
    KLF_BAKE_,
    KLF_CUTS_,
    KLF_SHAD_,
    KLF_RLIT_,
    KLF_KNOWN_
};

typedef struct KEK_FileLevelKnown_ {
    char tag[4];
    uint32_t record_size;
} KEK_FileLevelKnown_;

static const KEK_FileLevelKnown_ KEK_FILE_LEVEL_KNOWN_[KLF_KNOWN_] = {
    {{'S', 'T', 'R', 'S'}, 1u},
    {{'T', 'E', 'X', 'S'}, (uint32_t)sizeof(KEK_FileLevel_Path)},
    {{'M', 'O', 'D', 'S'}, (uint32_t)sizeof(KEK_FileLevel_Path)},
    {{'R', 'O', 'O', 'M'}, (uint32_t)sizeof(KEK_FileLevel_Room)},
    {{'B', 'R', 'S', 'H'}, (uint32_t)sizeof(KEK_FileLevel_Brush)},
    {{'P', 'O', 'R', 'T'}, (uint32_t)sizeof(KEK_FileLevel_Portal)},
    {{'S', 'P', 'W', 'N'}, (uint32_t)sizeof(KEK_FileLevel_Spawn)},
    {{'I', 'N', 'S', 'T'}, (uint32_t)sizeof(KEK_FileLevel_Instance)},
    {{'L', 'I', 'T', 'E'}, (uint32_t)sizeof(KEK_FileLevel_Light)},
    {{'B', 'A', 'K', 'E'}, (uint32_t)sizeof(KEK_FileLevel_Bake)},
    {{'C', 'U', 'T', 'S'}, 1u},
    {{'S', 'H', 'A', 'D'}, 1u},
    {{'R', 'L', 'I', 'T'}, (uint32_t)sizeof(KEK_FileLevel_RoomLight)},
};

/* Sections whose records are bytes, read in one go: their record size has
   to be exactly one, as there is nothing to step over. */
static int kek_file_level_bytes_(int k) {
    return k == KLF_STRS_ || k == KLF_CUTS_ || k == KLF_SHAD_;
}

/* ---- Record checks, shared by the loader and the writer ---- */

/* The writer runs every record it builds through the same checks the loader
   makes, so that it cannot write a file the loader refuses for them. */

static int kek_file_level_finite_(float v) {
    return fabsf(v) <= FLT_MAX;
}

static int kek_file_level_box_ok_(const KEK_FileLevel_Box* b) {
    for (int a = 0; a < 3; ++a) {
        if (!kek_file_level_finite_(b->min[a]) || !kek_file_level_finite_(b->max[a]) || b->min[a] > b->max[a]) {
            return 0;
        }
    }
    return 1;
}

/* A path: an offset to a string that is not empty and ends inside the table. */
static int kek_file_level_path_ok_(const char* strings, uint32_t size, uint32_t offset) {
    return offset < size && strings[offset] != '\0' && memchr(strings + offset, '\0', size - offset) != 0;
}

static int kek_file_level_brush_ok_(const KEK_FileLevel_Brush* b) {
    return kek_file_level_box_ok_(&b->box) && b->sides <= KEK_BRUSH_ALL;
}

/* Boxes and repeats are kek_level_build's to check; what is checked here is
   what would index past a table. */
static int kek_file_level_room_ok_(const KEK_FileLevel_Room* r, uint32_t brushes_count, uint32_t textures_count) {
    if (r->volume_count == 0 || r->volume_count > KEK_LEVEL_ROOM_BOXES) {
        return 0;
    }
    for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
        const KEK_FileLevel_Group* group = &r->groups[g];
        if (group->brushes_count == 0) {
            continue;
        }
        if (group->brushes_count > KEK_BRUSH_MODEL_MAX || group->brushes_first > brushes_count
            || group->brushes_count > brushes_count - group->brushes_first
            || (group->texture != KEK_FILE_LEVEL_NONE && group->texture >= textures_count)) {
            return 0;
        }
    }
    return 1;
}

static int kek_file_level_spawn_ok_(const KEK_FileLevel_Spawn* s) {
    return kek_file_level_finite_(s->position[0]) && kek_file_level_finite_(s->position[1])
        && kek_file_level_finite_(s->position[2]) && kek_file_level_finite_(s->yaw);
}

static int kek_file_level_instance_ok_(const KEK_FileLevel_Instance* in, uint32_t models_count,
                                       uint32_t rooms_count) {
    if (in->class_name[0] == '\0' || !memchr(in->class_name, '\0', sizeof(in->class_name))
        || (in->model != KEK_FILE_LEVEL_NONE && in->model >= models_count)
        || (in->room != KEK_FILE_LEVEL_NONE && in->room >= rooms_count)) {
        return 0;
    }
    for (int i = 0; i < 3; ++i) {
        if (!kek_file_level_finite_(in->position[i]) || !kek_file_level_finite_(in->rotation[i])
            || !kek_file_level_finite_(in->scale[i])) {
            return 0;
        }
    }
    return 1;
}

static int kek_file_level_light_ok_(const KEK_FileLevel_Light* l) {
    return kek_file_level_finite_(l->position[0]) && kek_file_level_finite_(l->position[1])
        && kek_file_level_finite_(l->position[2]) && l->brightness >= 0.f && l->brightness <= FLT_MAX
        && l->radius > 0.f && l->radius <= FLT_MAX;
}

static int kek_file_level_bake_ok_(const KEK_FileLevel_Bake* b) {
    return b->grid > 0.f && b->grid <= FLT_MAX && b->ambient >= 0.f && b->ambient <= 1.f;
}

static int kek_file_level_room_light_ok_(const KEK_FileLevel_RoomLight* l) {
    return kek_file_level_finite_(l->direction[0]) && kek_file_level_finite_(l->direction[1])
        && kek_file_level_finite_(l->direction[2]) && l->ambient >= 0.f && l->ambient <= 1.f
        && l->brightness >= 0.f && l->brightness <= 1.f;
}

static KEK_FileLevel_Light kek_file_level_light_record_(const KEK_LevelLight* in) {
    KEK_FileLevel_Light out;
    memset(&out, 0, sizeof(out));
    out.position[0] = in->position.x;
    out.position[1] = in->position.y;
    out.position[2] = in->position.z;
    out.brightness = in->brightness;
    out.radius = in->radius;
    return out;
}

static KEK_FileLevel_RoomLight kek_file_level_room_light_record_(const KEK_LevelRoomLight* in) {
    KEK_FileLevel_RoomLight out;
    out.direction[0] = in->direction.x;
    out.direction[1] = in->direction.y;
    out.direction[2] = in->direction.z;
    out.ambient = in->ambient;
    out.brightness = in->brightness;
    return out;
}

static KEK_FileLevel_Box kek_file_level_box_(KEK_AABB b) {
    KEK_FileLevel_Box out;
    out.min[0] = b.min.x;
    out.min[1] = b.min.y;
    out.min[2] = b.min.z;
    out.max[0] = b.max.x;
    out.max[1] = b.max.y;
    out.max[2] = b.max.z;
    return out;
}

static KEK_AABB kek_file_level_aabb_(const KEK_FileLevel_Box* b) {
    KEK_AABB out;
    out.min = (KEK_FVec3){b->min[0], b->min[1], b->min[2]};
    out.max = (KEK_FVec3){b->max[0], b->max[1], b->max[2]};
    return out;
}

/* ---- Loading ---- */

/* As kek_file_model_read_exact: a zero-size read is a failure. */
static int kek_file_level_exact_(KEK_AssetStream* stream, void* dst, size_t size) {
    return size > 0 && kek_asset_read(stream, dst, size) == size;
}

/* Where a section's records are. kek_file_level_begin_ fills it before any
   read, but DJGPP's GCC 14 at -O2 cannot see that through the inlining and
   warns that section may be used uninitialised, an error under -Werror; the
   readers are declared zeroed for it. */
typedef struct KEK_FileLevelReader_ {
    KEK_AssetStream* stream;
    const KEK_FileLevel_Section* section;
    uint32_t expected;
} KEK_FileLevelReader_;

/* Seeks to the start of a section, once: the records are then read in a row,
   so that a stream over stdio on DOS is not made to seek per record. */
static int kek_file_level_begin_(KEK_FileLevelReader_* r, KEK_AssetStream* stream,
                                 const KEK_FileLevel_Section* section, uint32_t expected) {
    r->stream = stream;
    r->section = section;
    r->expected = expected;
    return section->count == 0 || kek_asset_seek(stream, section->offset);
}

/* The next record: the fields this loader knows, then past whatever a later
   version appended to it, read rather than sought past for the reason
   above. */
static int kek_file_level_next_(KEK_FileLevelReader_* r, void* dst) {
    uint32_t extra = r->section->record_size - r->expected;
    unsigned char scratch[64];

    if (!kek_file_level_exact_(r->stream, dst, r->expected)) {
        return 0;
    }
    while (extra > 0) {
        uint32_t n = extra < sizeof(scratch) ? extra : (uint32_t)sizeof(scratch);
        if (!kek_file_level_exact_(r->stream, scratch, n)) {
            return 0;
        }
        extra -= n;
    }
    return 1;
}

/* What a load has staged, all of it temporaries off the arena's high end. */
typedef struct KEK_FileLevelStage_ {
    const KEK_FileLevel_Section* known[KLF_KNOWN_];
    uint32_t counts[KLF_KNOWN_];
    char* strings;
    uint32_t* texture_paths;
    uint32_t* model_paths;
    KEK_TextureHandle* textures;
    KEK_ModelHandle* models;
    KEK_Brush* brushes;
    KEK_LevelRoomDesc* rooms;
    KEK_LevelPortalDesc* portals;
    KEK_FileLevel_Spawn spawn;
    /* Baked light, when the file has BAKE: what kek_level_build takes. */
    int lit;
    KEK_LevelBaked baked;
} KEK_FileLevelStage_;

static KEK_FileLevelError kek_file_level_fail_(KEK_Level* level, KEK_FileLevelError error, uint32_t index) {
    level->rooms_count = 0;
    level->portals_count = 0;
    level->solids_count = 0;
    level->seen_count = 0;
    level->error_index = (uint16_t)(index > 0xFFFFu ? 0xFFFFu : index);
    return error;
}

/* The directory: every entry inside the file, the known ones once each, at
   least as large a record as version 1's, and within the limits. */
static KEK_FileLevelError kek_file_level_directory_(KEK_FileLevelStage_* st, const KEK_FileLevel_Section* dir,
                                                    uint16_t count, size_t file_size, uint16_t capacity,
                                                    uint32_t* out_index) {
    static const uint32_t limits[KLF_KNOWN_] = {
        KEK_FILE_LEVEL_STRINGS_MAX, KEK_FILE_LEVEL_TEXTURES_MAX, KEK_FILE_LEVEL_MODELS_MAX,
        KEK_LEVEL_ROOMS_MAX, KEK_LEVEL_SOLIDS_MAX, KEK_LEVEL_PORTALS_MAX, 1u, 0u,
        KEK_LEVEL_LIGHTS_MAX, 1u, KEK_LEVEL_SOLIDS_MAX, KEK_FILE_LEVEL_SHADES_MAX, KEK_LEVEL_ROOMS_MAX
    };

    for (uint16_t i = 0; i < count; ++i) {
        const KEK_FileLevel_Section* s = &dir[i];
        int k;

        *out_index = i;
        if (s->offset > file_size
            || (s->record_size > 0 && s->count > (file_size - s->offset) / s->record_size)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        for (k = 0; k < KLF_KNOWN_; ++k) {
            if (memcmp(s->tag, KEK_FILE_LEVEL_KNOWN_[k].tag, 4) == 0) {
                break;
            }
        }
        if (k == KLF_KNOWN_) {
            continue;
        }
        if (st->known[k] || s->record_size < KEK_FILE_LEVEL_KNOWN_[k].record_size
            || (kek_file_level_bytes_(k) && s->record_size != 1u)
            || ((k == KLF_SPWN_ || k == KLF_BAKE_) && s->count != 1u)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (s->count > (k == KLF_INST_ ? capacity : limits[k])) {
            return KEK_FILE_LEVEL_TOO_MANY;
        }
        st->known[k] = s;
        st->counts[k] = s->count;
    }
    *out_index = count;
    return st->known[KLF_SPWN_] ? KEK_FILE_LEVEL_OK : KEK_FILE_LEVEL_BAD_SECTION;
}

/* Strings and the two tables of paths. */
static KEK_FileLevelError kek_file_level_read_paths_(KEK_engine* e, KEK_AssetStream* stream,
                                                     KEK_FileLevelStage_* st, uint32_t* out_index) {
    KEK_FileLevelReader_ r = {0, 0, 0};
    uint32_t n = st->counts[KLF_STRS_];

    st->strings = (char*)kek_arena_temp(&e->arena, n);
    st->texture_paths = (uint32_t*)kek_arena_temp(&e->arena, sizeof(uint32_t) * st->counts[KLF_TEXS_]);
    st->model_paths = (uint32_t*)kek_arena_temp(&e->arena, sizeof(uint32_t) * st->counts[KLF_MODS_]);
    st->textures = (KEK_TextureHandle*)kek_arena_temp(&e->arena, sizeof(KEK_TextureHandle) * st->counts[KLF_TEXS_]);
    st->models = (KEK_ModelHandle*)kek_arena_temp(&e->arena, sizeof(KEK_ModelHandle) * st->counts[KLF_MODS_]);
    *out_index = 0;
    if (!st->strings || !st->texture_paths || !st->model_paths || !st->textures || !st->models) {
        return KEK_FILE_LEVEL_NO_MEMORY;
    }
    /* One read: the records are a byte each and the size has to be exactly
       one, so there is nothing to step over. */
    if (n > 0 && (!kek_asset_seek(stream, st->known[KLF_STRS_]->offset)
                  || !kek_file_level_exact_(stream, st->strings, n))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (int k = KLF_TEXS_; k <= KLF_MODS_; ++k) {
        uint32_t* paths = k == KLF_TEXS_ ? st->texture_paths : st->model_paths;
        KEK_FileLevelError bad = k == KLF_TEXS_ ? KEK_FILE_LEVEL_BAD_TEXTURE : KEK_FILE_LEVEL_BAD_MODEL;

        if (!st->counts[k]) {
            continue;
        }
        if (!kek_file_level_begin_(&r, stream, st->known[k], (uint32_t)sizeof(KEK_FileLevel_Path))) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        for (uint32_t i = 0; i < st->counts[k]; ++i) {
            KEK_FileLevel_Path p;
            *out_index = i;
            if (!kek_file_level_next_(&r, &p)) {
                return KEK_FILE_LEVEL_BAD_SECTION;
            }
            if (!kek_file_level_path_ok_(st->strings, n, p.path)) {
                return bad;
            }
            paths[i] = p.path;
        }
    }
    return KEK_FILE_LEVEL_OK;
}

/* Brushes, rooms and portals into what kek_level_build takes. A group's
   texture is its index plus one until the textures are loaded, 0 for
   none. */
static KEK_FileLevelError kek_file_level_read_geometry_(KEK_engine* e, KEK_AssetStream* stream,
                                                        KEK_FileLevelStage_* st, uint32_t* out_index) {
    KEK_FileLevelReader_ r = {0, 0, 0};

    st->brushes = (KEK_Brush*)kek_arena_temp(&e->arena, sizeof(KEK_Brush) * st->counts[KLF_BRSH_]);
    st->rooms = (KEK_LevelRoomDesc*)kek_arena_temp(&e->arena, sizeof(KEK_LevelRoomDesc) * st->counts[KLF_ROOM_]);
    st->portals = (KEK_LevelPortalDesc*)kek_arena_temp(&e->arena,
                                                       sizeof(KEK_LevelPortalDesc) * st->counts[KLF_PORT_]);
    *out_index = 0;
    if (!st->brushes || !st->rooms || !st->portals) {
        return KEK_FILE_LEVEL_NO_MEMORY;
    }

    if (st->counts[KLF_BRSH_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_BRSH_], (uint32_t)sizeof(KEK_FileLevel_Brush))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_BRSH_]; ++i) {
        KEK_FileLevel_Brush b;
        *out_index = i;
        if (!kek_file_level_next_(&r, &b)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (!kek_file_level_brush_ok_(&b)) {
            return KEK_FILE_LEVEL_BAD_BRUSH;
        }
        st->brushes[i].box = kek_file_level_aabb_(&b.box);
        st->brushes[i].color = b.color;
        st->brushes[i].sides = b.sides;
    }

    if (st->counts[KLF_ROOM_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_ROOM_], (uint32_t)sizeof(KEK_FileLevel_Room))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_ROOM_]; ++i) {
        KEK_FileLevel_Room room;
        KEK_LevelRoomDesc* out = &st->rooms[i];
        *out_index = i;
        if (!kek_file_level_next_(&r, &room)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (!kek_file_level_room_ok_(&room, st->counts[KLF_BRSH_], st->counts[KLF_TEXS_])) {
            return KEK_FILE_LEVEL_BAD_ROOM;
        }
        memset(out, 0, sizeof(*out));
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_FileLevel_Group* group = &room.groups[g];
            if (group->brushes_count == 0) {
                continue;
            }
            out->models[g].brushes = &st->brushes[group->brushes_first];
            out->models[g].count = group->brushes_count;
            out->models[g].texture =
                group->texture == KEK_FILE_LEVEL_NONE ? 0u : (KEK_TextureHandle)group->texture + 1u;
            out->models[g].repeat = group->repeat;
        }
        for (uint8_t b = 0; b < room.volume_count; ++b) {
            out->volume[b] = kek_file_level_aabb_(&room.volume[b]);
        }
        out->volume_count = room.volume_count;
        out->sky = (uint8_t)((room.flags & KEK_FILE_LEVEL_ROOM_SKY) ? 1u : 0u);
    }

    if (st->counts[KLF_PORT_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_PORT_], (uint32_t)sizeof(KEK_FileLevel_Portal))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_PORT_]; ++i) {
        KEK_FileLevel_Portal p;
        *out_index = i;
        if (!kek_file_level_next_(&r, &p)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (p.closed > 1u) {
            return KEK_FILE_LEVEL_BAD_PORTAL;
        }
        st->portals[i].rect = kek_file_level_aabb_(&p.rect);
        st->portals[i].rooms[0] = p.rooms[0];
        st->portals[i].rooms[1] = p.rooms[1];
        st->portals[i].closed = p.closed;
    }

    *out_index = 0;
    if (!kek_file_level_begin_(&r, stream, st->known[KLF_SPWN_], (uint32_t)sizeof(KEK_FileLevel_Spawn))
        || !kek_file_level_next_(&r, &st->spawn)) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    return kek_file_level_spawn_ok_(&st->spawn) ? KEK_FILE_LEVEL_OK : KEK_FILE_LEVEL_BAD_SPAWN;
}

/* Straight into the caller's array, with the model an index plus one (0 for
   none) until the models are loaded. */
static KEK_FileLevelError kek_file_level_read_instances_(KEK_AssetStream* stream, const KEK_FileLevelStage_* st,
                                                         KEK_LevelInstance* instances, uint32_t* out_index) {
    KEK_FileLevelReader_ r = {0, 0, 0};

    *out_index = 0;
    if (st->counts[KLF_INST_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_INST_], (uint32_t)sizeof(KEK_FileLevel_Instance))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_INST_]; ++i) {
        KEK_FileLevel_Instance in;
        KEK_LevelInstance* out = &instances[i];
        *out_index = i;
        if (!kek_file_level_next_(&r, &in)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (!kek_file_level_instance_ok_(&in, st->counts[KLF_MODS_], st->counts[KLF_ROOM_])) {
            return KEK_FILE_LEVEL_BAD_INSTANCE;
        }
        memset(out, 0, sizeof(*out));
        memcpy(out->class_name, in.class_name, sizeof(out->class_name));
        out->model = in.model == KEK_FILE_LEVEL_NONE ? 0u : (KEK_ModelHandle)in.model + 1u;
        out->transform.position = (KEK_FVec3){in.position[0], in.position[1], in.position[2]};
        out->transform.rotation = (KEK_FVec3){in.rotation[0], in.rotation[1], in.rotation[2]};
        out->transform.scale = (KEK_FVec3){in.scale[0], in.scale[1], in.scale[2]};
        out->room = in.room;
        for (int p = 0; p < KEK_LEVEL_INSTANCE_PARAMS; ++p) {
            out->params[p] = in.params[p];
        }
    }
    return KEK_FILE_LEVEL_OK;
}

/* One section of bytes into a temporary, in one read. */
static uint8_t* kek_file_level_read_bytes_(KEK_engine* e, KEK_AssetStream* stream, const KEK_FileLevel_Section* s,
                                           KEK_FileLevelError* error) {
    uint8_t* bytes = (uint8_t*)kek_arena_temp(&e->arena, s->count);
    if (!bytes) {
        *error = KEK_FILE_LEVEL_NO_MEMORY;
        return 0;
    }
    if (s->count > 0 && (!kek_asset_seek(stream, s->offset) || !kek_file_level_exact_(stream, bytes, s->count))) {
        *error = KEK_FILE_LEVEL_BAD_SECTION;
        return 0;
    }
    return bytes;
}

static KEK_FileLevelError kek_file_level_from_level_(KEK_LevelError error);

/* The shades against the geometry, now rather than in kek_level_build, so
   that a file whose SHAD does not fit costs no texture or model loads
   either. The room's group textures are not looked at. */
static KEK_FileLevelError kek_file_level_check_light_(KEK_engine* e, const KEK_FileLevelStage_* st,
                                                      uint32_t* out_index) {
    KEK_LevelDesc desc;
    KEK_BrushCutList* lists;
    KEK_LevelError error;
    uint16_t index = 0;

    lists = (KEK_BrushCutList*)kek_arena_temp(
        &e->arena, (size_t)KEK_LEVEL_ROOM_MODELS * st->counts[KLF_ROOM_] * sizeof(KEK_BrushCutList));
    if (!lists) {
        return KEK_FILE_LEVEL_NO_MEMORY;
    }
    memset(&desc, 0, sizeof(desc));
    desc.rooms = st->rooms;
    desc.rooms_count = (uint16_t)st->counts[KLF_ROOM_];
    error = kek_level_check_baked(&desc, desc.rooms_count, kek_level_room_of, &st->baked, lists, 0, &index);
    *out_index = index;
    return kek_file_level_from_level_(error);
}

/* Baked light: the lights checked and let go, then, when there is a BAKE,
   the cuts, the shades and the rooms' lights staged for kek_level_build,
   which checks the shades against the geometry. */
static KEK_FileLevelError kek_file_level_read_light_(KEK_engine* e, KEK_AssetStream* stream,
                                                     KEK_FileLevelStage_* st, uint32_t* out_index) {
    KEK_FileLevelReader_ r = {0, 0, 0};
    KEK_FileLevel_Bake bake;
    KEK_FileLevelError error = KEK_FILE_LEVEL_OK;
    KEK_LevelRoomLight* rooms;

    *out_index = 0;
    if (st->counts[KLF_LITE_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_LITE_], (uint32_t)sizeof(KEK_FileLevel_Light))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_LITE_]; ++i) {
        KEK_FileLevel_Light l;
        *out_index = i;
        if (!kek_file_level_next_(&r, &l)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (!kek_file_level_light_ok_(&l)) {
            return KEK_FILE_LEVEL_BAD_LIGHT;
        }
    }
    *out_index = 0;
    if (!st->known[KLF_BAKE_]) {
        /* Unlit, as a file written before light; half of a bake is broken. */
        return st->known[KLF_CUTS_] || st->known[KLF_SHAD_] || st->known[KLF_RLIT_] ? KEK_FILE_LEVEL_BAD_LIGHT
                                                                                    : KEK_FILE_LEVEL_OK;
    }
    if (!st->known[KLF_CUTS_] || !st->known[KLF_SHAD_] || !st->known[KLF_RLIT_]
        || st->counts[KLF_CUTS_] != st->counts[KLF_BRSH_] || st->counts[KLF_RLIT_] != st->counts[KLF_ROOM_]) {
        return KEK_FILE_LEVEL_BAD_LIGHT;
    }
    if (!kek_file_level_begin_(&r, stream, st->known[KLF_BAKE_], (uint32_t)sizeof(KEK_FileLevel_Bake))
        || !kek_file_level_next_(&r, &bake)) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    if (!kek_file_level_bake_ok_(&bake)) {
        return KEK_FILE_LEVEL_BAD_LIGHT;
    }

    st->baked.grid = bake.grid;
    st->baked.cuts = kek_file_level_read_bytes_(e, stream, st->known[KLF_CUTS_], &error);
    st->baked.cuts_count = st->counts[KLF_CUTS_];
    if (!st->baked.cuts) {
        return error;
    }
    for (uint32_t i = 0; i < st->baked.cuts_count; ++i) {
        if (st->baked.cuts[i] > KEK_BRUSH_ALL) {
            *out_index = i;
            return KEK_FILE_LEVEL_BAD_LIGHT;
        }
    }
    st->baked.shades = kek_file_level_read_bytes_(e, stream, st->known[KLF_SHAD_], &error);
    st->baked.shades_count = st->counts[KLF_SHAD_];
    if (!st->baked.shades) {
        return error;
    }
    rooms = (KEK_LevelRoomLight*)kek_arena_temp(&e->arena, sizeof(KEK_LevelRoomLight) * st->counts[KLF_RLIT_]);
    if (!rooms) {
        return KEK_FILE_LEVEL_NO_MEMORY;
    }
    if (st->counts[KLF_RLIT_]
        && !kek_file_level_begin_(&r, stream, st->known[KLF_RLIT_], (uint32_t)sizeof(KEK_FileLevel_RoomLight))) {
        return KEK_FILE_LEVEL_BAD_SECTION;
    }
    for (uint32_t i = 0; i < st->counts[KLF_RLIT_]; ++i) {
        KEK_FileLevel_RoomLight l;
        *out_index = i;
        if (!kek_file_level_next_(&r, &l)) {
            return KEK_FILE_LEVEL_BAD_SECTION;
        }
        if (!kek_file_level_room_light_ok_(&l)) {
            return KEK_FILE_LEVEL_BAD_LIGHT;
        }
        rooms[i].direction = (KEK_FVec3){l.direction[0], l.direction[1], l.direction[2]};
        rooms[i].ambient = l.ambient;
        rooms[i].brightness = l.brightness;
    }
    st->baked.rooms = rooms;
    st->baked.rooms_count = (uint16_t)st->counts[KLF_RLIT_];
    st->lit = 1;
    return kek_file_level_check_light_(e, st, out_index);
}

static KEK_FileLevelError kek_file_level_from_level_(KEK_LevelError error) {
    switch (error) {
    case KEK_LEVEL_OK:
        return KEK_FILE_LEVEL_OK;
    case KEK_LEVEL_TOO_MANY:
        return KEK_FILE_LEVEL_TOO_MANY;
    case KEK_LEVEL_BAD_ROOM:
        return KEK_FILE_LEVEL_BAD_ROOM;
    case KEK_LEVEL_BAD_PORTAL:
        return KEK_FILE_LEVEL_BAD_PORTAL;
    case KEK_LEVEL_BAD_LIGHT:
        return KEK_FILE_LEVEL_BAD_LIGHT;
    case KEK_LEVEL_NO_MEMORY:
    default:
        return KEK_FILE_LEVEL_NO_MEMORY;
    }
}

/* Everything read and checked: the textures and models, then the level. */
static KEK_FileLevelError kek_file_level_build_(KEK_engine* e, KEK_FileLevelStage_* st, KEK_Level* level,
                                                KEK_LevelInstance* instances, uint32_t* out_index) {
    KEK_LevelDesc desc;
    KEK_LevelError error;

    for (uint32_t i = 0; i < st->counts[KLF_TEXS_]; ++i) {
        *out_index = i;
        st->textures[i] = kek_file_image_load(e, st->strings + st->texture_paths[i]);
        if (st->textures[i] == KEK_TEXTURE_HANDLE_INVALID) {
            return KEK_FILE_LEVEL_BAD_TEXTURE;
        }
    }
    for (uint32_t i = 0; i < st->counts[KLF_MODS_]; ++i) {
        *out_index = i;
        st->models[i] = kek_file_model_load(e, st->strings + st->model_paths[i]);
        if (st->models[i] == KEK_MODEL_HANDLE_INVALID) {
            return KEK_FILE_LEVEL_BAD_MODEL;
        }
    }
    for (uint32_t r = 0; r < st->counts[KLF_ROOM_]; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            KEK_TextureHandle t = st->rooms[r].models[g].texture;
            st->rooms[r].models[g].texture = t ? st->textures[t - 1u] : KEK_TEXTURE_HANDLE_INVALID;
        }
    }

    desc.rooms = st->rooms;
    desc.rooms_count = (uint16_t)st->counts[KLF_ROOM_];
    desc.portals = st->portals;
    desc.portals_count = (uint16_t)st->counts[KLF_PORT_];
    desc.spawn = (KEK_FVec3){st->spawn.position[0], st->spawn.position[1], st->spawn.position[2]};
    desc.spawn_yaw = st->spawn.yaw;
    desc.baked = st->lit ? &st->baked : 0;
    error = kek_level_build(e, level, &desc);
    if (error != KEK_LEVEL_OK) {
        *out_index = level->error_index;
        return kek_file_level_from_level_(error);
    }

    for (uint32_t i = 0; i < st->counts[KLF_INST_]; ++i) {
        KEK_ModelHandle m = instances[i].model;
        instances[i].model = m ? st->models[m - 1u] : KEK_MODEL_HANDLE_INVALID;
    }
    return KEK_FILE_LEVEL_OK;
}

/* From the header to the closed stream: everything read and checked, nothing
   loaded. */
static KEK_FileLevelError kek_file_level_read_(KEK_engine* e, KEK_AssetStream* stream, size_t file_size,
                                               KEK_FileLevelStage_* st, KEK_LevelInstance* instances,
                                               uint16_t capacity, uint32_t* out_index) {
    KEK_FileLevel_Header hdr;
    KEK_FileLevel_Section* dir;
    KEK_FileLevelError error;

    *out_index = 0;
    if (!kek_file_level_exact_(stream, &hdr, sizeof(hdr)) || memcmp(hdr.magic, "KLVL", 4) != 0
        || hdr.version != KEK_FILE_LEVEL_VERSION || hdr.sections_count > KEK_FILE_LEVEL_SECTIONS_MAX
        || (size_t)hdr.sections_count * sizeof(KEK_FileLevel_Section) > file_size - sizeof(hdr)) {
        return KEK_FILE_LEVEL_BAD_HEADER;
    }
    dir = (KEK_FileLevel_Section*)kek_arena_temp(&e->arena, sizeof(*dir) * hdr.sections_count);
    if (!dir) {
        return KEK_FILE_LEVEL_NO_MEMORY;
    }
    if (hdr.sections_count > 0 && !kek_file_level_exact_(stream, dir, sizeof(*dir) * hdr.sections_count)) {
        return KEK_FILE_LEVEL_BAD_HEADER;
    }

    error = kek_file_level_directory_(st, dir, hdr.sections_count, file_size, capacity, out_index);
    if (error == KEK_FILE_LEVEL_OK) {
        error = kek_file_level_read_paths_(e, stream, st, out_index);
    }
    if (error == KEK_FILE_LEVEL_OK) {
        error = kek_file_level_read_geometry_(e, stream, st, out_index);
    }
    if (error == KEK_FILE_LEVEL_OK) {
        error = kek_file_level_read_instances_(stream, st, instances, out_index);
    }
    if (error == KEK_FILE_LEVEL_OK) {
        error = kek_file_level_read_light_(e, stream, st, out_index);
    }
    return error;
}

KEK_FileLevelError kek_file_level_load(KEK_engine* e, const char* path, KEK_Level* level,
                                       KEK_LevelInstance* instances, uint16_t capacity, uint16_t* out_count) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileLevelStage_ st;
    KEK_FileLevelError error;
    KEK_ArenaMark mark;
    size_t temp;
    uint32_t index = 0;

    if (out_count) {
        *out_count = 0;
    }
    if (!level) {
        return KEK_FILE_LEVEL_NO_FILE;
    }
    memset(level, 0, sizeof(*level));
    level->camera_room = KEK_LEVEL_ROOM_NONE;
    level->spawn_room = KEK_LEVEL_ROOM_NONE;
    if (!e || !e->assets || !path || (capacity > 0 && !instances)) {
        return kek_file_level_fail_(level, KEK_FILE_LEVEL_NO_FILE, 0);
    }
    if (!e->assets->stat(e->assets, path, &info)) {
        return kek_file_level_fail_(level, KEK_FILE_LEVEL_NO_FILE, 0);
    }
    if (info.size < sizeof(KEK_FileLevel_Header)) {
        return kek_file_level_fail_(level, KEK_FILE_LEVEL_BAD_HEADER, 0);
    }
    if (!e->assets->open(e->assets, path, &stream)) {
        return kek_file_level_fail_(level, KEK_FILE_LEVEL_NO_FILE, 0);
    }

    memset(&st, 0, sizeof(st));
    mark = kek_arena_mark(e);
    temp = kek_arena_temp_mark(&e->arena);
    error = kek_file_level_read_(e, &stream, info.size, &st, instances, capacity, &index);
    kek_asset_close(&stream);
    if (error == KEK_FILE_LEVEL_OK) {
        error = kek_file_level_build_(e, &st, level, instances, &index);
    }
    kek_arena_temp_release(&e->arena, temp);
    if (error != KEK_FILE_LEVEL_OK) {
        /* The textures and models this load made, and the rooms' models a
           build that ran out of memory left. */
        kek_arena_release(e, mark);
        return kek_file_level_fail_(level, error, index);
    }
    if (out_count) {
        *out_count = (uint16_t)st.counts[KLF_INST_];
    }
    return KEK_FILE_LEVEL_OK;
}

/* ---- Writing ---- */

typedef struct KEK_FileLevelWriter_ {
    KEK_AssetStream stream;
    int failed;
} KEK_FileLevelWriter_;

static void kek_file_level_put_(KEK_FileLevelWriter_* w, const void* src, size_t size) {
    if (!w->failed && size > 0 && kek_asset_write(&w->stream, src, size) != size) {
        w->failed = 1;
    }
}

static uint32_t kek_file_level_brush_total_(const KEK_FileLevelDesc* desc) {
    uint32_t n = 0;
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            n += desc->rooms[r].models[g].count;
        }
    }
    return n;
}

/* The room's record, its groups' brushes counted from *first on. */
static KEK_FileLevel_Room kek_file_level_room_record_(const KEK_FileLevelRoom* room, uint32_t* first) {
    KEK_FileLevel_Room out;

    memset(&out, 0, sizeof(out));
    for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
        const KEK_FileLevelGroup* group = &room->models[g];
        out.groups[g].texture = KEK_FILE_LEVEL_NONE;
        if (group->count == 0) {
            continue;
        }
        out.groups[g].brushes_first = *first;
        out.groups[g].brushes_count = group->count;
        out.groups[g].texture = group->texture;
        out.groups[g].repeat = group->repeat;
        *first += group->count;
    }
    for (unsigned b = 0; b < KEK_LEVEL_ROOM_BOXES; ++b) {
        if (b < room->volume_count) {
            out.volume[b] = kek_file_level_box_(room->volume[b]);
        }
    }
    out.volume_count = room->volume_count;
    out.flags = (uint8_t)(room->sky ? KEK_FILE_LEVEL_ROOM_SKY : 0u);
    return out;
}

static KEK_FileLevel_Brush kek_file_level_brush_record_(const KEK_Brush* b) {
    KEK_FileLevel_Brush out;
    memset(&out, 0, sizeof(out));
    out.box = kek_file_level_box_(b->box);
    out.color = b->color;
    out.sides = b->sides;
    return out;
}

static KEK_FileLevel_Instance kek_file_level_instance_record_(const KEK_FileLevelInstance* in) {
    KEK_FileLevel_Instance out;
    const KEK_Transform3D* t = &in->transform;

    memset(&out, 0, sizeof(out));
    /* Up to the NUL and no further, so the field is NUL-padded as the format
       says whatever followed the name in the desc. An unterminated name is
       left empty, which the check refuses. */
    if (memchr(in->class_name, '\0', sizeof(in->class_name))) {
        for (size_t i = 0; i < sizeof(out.class_name) && in->class_name[i] != '\0'; ++i) {
            out.class_name[i] = in->class_name[i];
        }
    }
    out.position[0] = t->position.x;
    out.position[1] = t->position.y;
    out.position[2] = t->position.z;
    out.rotation[0] = t->rotation.x;
    out.rotation[1] = t->rotation.y;
    out.rotation[2] = t->rotation.z;
    out.scale[0] = t->scale.x;
    out.scale[1] = t->scale.y;
    out.scale[2] = t->scale.z;
    out.model = in->model;
    out.room = in->room;
    for (int p = 0; p < KEK_LEVEL_INSTANCE_PARAMS; ++p) {
        out.params[p] = in->params[p];
    }
    return out;
}

/* Bytes of the string table: every path with its NUL. 0 with *bad set to
   the table and index of a path that is null or empty. */
static uint32_t kek_file_level_strings_size_(const KEK_FileLevelDesc* desc, KEK_FileLevelError* bad,
                                             uint16_t* index) {
    uint32_t total = 0;

    for (int k = 0; k < 2; ++k) {
        const char* const* paths = k == 0 ? desc->textures : desc->models;
        uint16_t count = k == 0 ? desc->textures_count : desc->models_count;
        for (uint16_t i = 0; i < count; ++i) {
            size_t len;
            if (!paths[i] || paths[i][0] == '\0') {
                *bad = k == 0 ? KEK_FILE_LEVEL_BAD_TEXTURE : KEK_FILE_LEVEL_BAD_MODEL;
                *index = i;
                return 0;
            }
            len = strlen(paths[i]);
            if (len >= KEK_FILE_LEVEL_STRINGS_MAX || total + len + 1u > KEK_FILE_LEVEL_STRINGS_MAX) {
                *bad = KEK_FILE_LEVEL_TOO_MANY;
                *index = 0;
                return 0;
            }
            total += (uint32_t)len + 1u;
        }
    }
    return total;
}

static void kek_file_level_room_of_(const void* desc, uint16_t r, KEK_LevelBakeRoom* out) {
    const KEK_FileLevelRoom* room = &((const KEK_FileLevelDesc*)desc)->rooms[r];
    for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
        out->groups[g].brushes = room->models[g].brushes;
        out->groups[g].count = room->models[g].count;
    }
    out->volume = room->volume;
    out->volume_count = room->volume_count;
}

KEK_LevelError kek_file_level_bake(const KEK_FileLevelDesc* desc, const KEK_LevelLighting* lighting,
                                   KEK_LevelBaked* out, uint16_t* out_index) {
    if (out_index) {
        *out_index = 0;
    }
    if (!desc || (desc->rooms_count && !desc->rooms)) {
        return KEK_LEVEL_TOO_MANY;
    }
    return kek_level_bake_rooms(desc, desc->rooms_count, kek_file_level_room_of_, lighting, out, out_index);
}

/* The lights and the bake through the loader's checks, the shades counted
   against the geometry as kek_level_build will count them. */
static KEK_FileLevelError kek_file_level_check_light_desc_(const KEK_FileLevelDesc* desc, uint16_t* index) {
    KEK_BrushCutList lists[KEK_LEVEL_ROOMS_MAX * KEK_LEVEL_ROOM_MODELS];
    const KEK_LevelLighting* lighting = desc->lighting;
    KEK_FileLevel_Bake bake;

    *index = 0;
    if (lighting) {
        if (lighting->lights_count > KEK_LEVEL_LIGHTS_MAX) {
            return KEK_FILE_LEVEL_TOO_MANY;
        }
        if (lighting->lights_count && !lighting->lights) {
            return KEK_FILE_LEVEL_BAD_LIGHT;
        }
        for (uint16_t i = 0; i < lighting->lights_count; ++i) {
            KEK_FileLevel_Light l = kek_file_level_light_record_(&lighting->lights[i]);
            *index = i;
            if (!kek_file_level_light_ok_(&l)) {
                return KEK_FILE_LEVEL_BAD_LIGHT;
            }
        }
        *index = 0;
    }
    if (desc->baked) {
        KEK_LevelError error;
        memset(&bake, 0, sizeof(bake));
        bake.grid = desc->baked->grid;
        bake.ambient = lighting ? lighting->ambient : 0.f;
        if (!kek_file_level_bake_ok_(&bake) || desc->baked->shades_count > KEK_FILE_LEVEL_SHADES_MAX) {
            return KEK_FILE_LEVEL_BAD_LIGHT;
        }
        error = kek_level_check_baked(desc, desc->rooms_count, kek_file_level_room_of_, desc->baked, lists, 0,
                                      index);
        if (error != KEK_LEVEL_OK) {
            return error == KEK_LEVEL_TOO_MANY ? KEK_FILE_LEVEL_TOO_MANY : KEK_FILE_LEVEL_BAD_LIGHT;
        }
        for (uint16_t r = 0; r < desc->rooms_count; ++r) {
            KEK_FileLevel_RoomLight l = kek_file_level_room_light_record_(&desc->baked->rooms[r]);
            *index = r;
            if (!kek_file_level_room_light_ok_(&l)) {
                return KEK_FILE_LEVEL_BAD_LIGHT;
            }
        }
        *index = 0;
    }
    return KEK_FILE_LEVEL_OK;
}

/* Every record through the loader's checks, before the file is opened, so a
   refused desc leaves no file behind. */
static KEK_FileLevelError kek_file_level_check_desc_(const KEK_FileLevelDesc* desc, uint32_t* out_brushes,
                                                     uint16_t* index) {
    uint32_t first = 0, brushes;
    KEK_FileLevel_Spawn spawn;

    *index = 0;
    if (desc->rooms_count > KEK_LEVEL_ROOMS_MAX || desc->portals_count > KEK_LEVEL_PORTALS_MAX
        || desc->textures_count > KEK_FILE_LEVEL_TEXTURES_MAX || desc->models_count > KEK_FILE_LEVEL_MODELS_MAX
        || (desc->rooms_count && !desc->rooms) || (desc->portals_count && !desc->portals)
        || (desc->textures_count && !desc->textures) || (desc->models_count && !desc->models)
        || (desc->instances_count && !desc->instances)) {
        return KEK_FILE_LEVEL_TOO_MANY;
    }
    brushes = kek_file_level_brush_total_(desc);
    *out_brushes = brushes;
    if (brushes > KEK_LEVEL_SOLIDS_MAX) {
        return KEK_FILE_LEVEL_TOO_MANY;
    }
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        KEK_FileLevel_Room room = kek_file_level_room_record_(&desc->rooms[r], &first);
        *index = r;
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            if (desc->rooms[r].models[g].count && !desc->rooms[r].models[g].brushes) {
                return KEK_FILE_LEVEL_BAD_ROOM;
            }
        }
        if (!kek_file_level_room_ok_(&room, brushes, desc->textures_count)) {
            return KEK_FILE_LEVEL_BAD_ROOM;
        }
    }
    first = 0;
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_FileLevelGroup* group = &desc->rooms[r].models[g];
            for (uint16_t i = 0; i < group->count; ++i) {
                KEK_FileLevel_Brush b = kek_file_level_brush_record_(&group->brushes[i]);
                *index = (uint16_t)first;
                if (!kek_file_level_brush_ok_(&b)) {
                    return KEK_FILE_LEVEL_BAD_BRUSH;
                }
                ++first;
            }
        }
    }
    *index = 0;
    spawn.position[0] = desc->spawn.x;
    spawn.position[1] = desc->spawn.y;
    spawn.position[2] = desc->spawn.z;
    spawn.yaw = desc->spawn_yaw;
    if (!kek_file_level_spawn_ok_(&spawn)) {
        return KEK_FILE_LEVEL_BAD_SPAWN;
    }
    for (uint16_t i = 0; i < desc->instances_count; ++i) {
        KEK_FileLevel_Instance in = kek_file_level_instance_record_(&desc->instances[i]);
        *index = i;
        if (!kek_file_level_instance_ok_(&in, desc->models_count, desc->rooms_count)) {
            return KEK_FILE_LEVEL_BAD_INSTANCE;
        }
    }
    *index = 0;
    return kek_file_level_check_light_desc_(desc, index);
}

/* The eight sections every file has, empty ones too, then LITE when there
   are lights and the four of a bake when there is one, in the order of
   KLF_*: the offsets are known before anything is written, since every size
   is. */
static void kek_file_level_write_body_(KEK_FileLevelWriter_* w, const KEK_FileLevelDesc* desc, uint32_t strings,
                                       uint32_t brushes) {
    const KEK_LevelBaked* baked = desc->baked;
    const uint16_t lights = desc->lighting ? desc->lighting->lights_count : 0u;
    const uint32_t counts[KLF_KNOWN_] = {strings, desc->textures_count, desc->models_count, desc->rooms_count,
                                         brushes, desc->portals_count, 1u, desc->instances_count,
                                         lights, 1u, baked ? baked->cuts_count : 0u,
                                         baked ? baked->shades_count : 0u, desc->rooms_count};
    int written[KLF_KNOWN_];
    KEK_FileLevel_Header hdr;
    uint32_t offset, first = 0, string_at = 0;
    uint16_t sections = 0;
    KEK_FileLevel_Spawn spawn;

    for (int k = 0; k < KLF_KNOWN_; ++k) {
        written[k] = k < KLF_BASE_ || (k == KLF_LITE_ && lights > 0) || (k > KLF_LITE_ && baked);
        sections = (uint16_t)(sections + written[k]);
    }
    offset = (uint32_t)(sizeof(hdr) + sections * sizeof(KEK_FileLevel_Section));
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "KLVL", 4);
    hdr.version = KEK_FILE_LEVEL_VERSION;
    hdr.sections_count = sections;
    kek_file_level_put_(w, &hdr, sizeof(hdr));
    for (int k = 0; k < KLF_KNOWN_; ++k) {
        KEK_FileLevel_Section s;
        if (!written[k]) {
            continue;
        }
        memcpy(s.tag, KEK_FILE_LEVEL_KNOWN_[k].tag, 4);
        s.offset = offset;
        s.count = counts[k];
        s.record_size = KEK_FILE_LEVEL_KNOWN_[k].record_size;
        kek_file_level_put_(w, &s, sizeof(s));
        offset += s.count * s.record_size;
    }

    for (int k = 0; k < 2; ++k) {
        const char* const* paths = k == 0 ? desc->textures : desc->models;
        uint16_t count = k == 0 ? desc->textures_count : desc->models_count;
        for (uint16_t i = 0; i < count; ++i) {
            kek_file_level_put_(w, paths[i], strlen(paths[i]) + 1u);
        }
    }
    for (int k = 0; k < 2; ++k) {
        const char* const* paths = k == 0 ? desc->textures : desc->models;
        uint16_t count = k == 0 ? desc->textures_count : desc->models_count;
        for (uint16_t i = 0; i < count; ++i) {
            KEK_FileLevel_Path p;
            p.path = string_at;
            string_at += (uint32_t)strlen(paths[i]) + 1u;
            kek_file_level_put_(w, &p, sizeof(p));
        }
    }
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        KEK_FileLevel_Room room = kek_file_level_room_record_(&desc->rooms[r], &first);
        kek_file_level_put_(w, &room, sizeof(room));
    }
    for (uint16_t r = 0; r < desc->rooms_count; ++r) {
        for (unsigned g = 0; g < KEK_LEVEL_ROOM_MODELS; ++g) {
            const KEK_FileLevelGroup* group = &desc->rooms[r].models[g];
            for (uint16_t i = 0; i < group->count; ++i) {
                KEK_FileLevel_Brush b = kek_file_level_brush_record_(&group->brushes[i]);
                kek_file_level_put_(w, &b, sizeof(b));
            }
        }
    }
    for (uint16_t i = 0; i < desc->portals_count; ++i) {
        const KEK_LevelPortalDesc* p = &desc->portals[i];
        KEK_FileLevel_Portal out;
        memset(&out, 0, sizeof(out));
        out.rect = kek_file_level_box_(p->rect);
        out.rooms[0] = p->rooms[0];
        out.rooms[1] = p->rooms[1];
        out.closed = p->closed ? 1u : 0u;
        kek_file_level_put_(w, &out, sizeof(out));
    }
    spawn.position[0] = desc->spawn.x;
    spawn.position[1] = desc->spawn.y;
    spawn.position[2] = desc->spawn.z;
    spawn.yaw = desc->spawn_yaw;
    kek_file_level_put_(w, &spawn, sizeof(spawn));
    for (uint16_t i = 0; i < desc->instances_count; ++i) {
        KEK_FileLevel_Instance in = kek_file_level_instance_record_(&desc->instances[i]);
        kek_file_level_put_(w, &in, sizeof(in));
    }
    for (uint16_t i = 0; i < lights; ++i) {
        KEK_FileLevel_Light l = kek_file_level_light_record_(&desc->lighting->lights[i]);
        kek_file_level_put_(w, &l, sizeof(l));
    }
    if (baked) {
        KEK_FileLevel_Bake bake;
        memset(&bake, 0, sizeof(bake));
        bake.grid = baked->grid;
        bake.ambient = desc->lighting ? desc->lighting->ambient : 0.f;
        kek_file_level_put_(w, &bake, sizeof(bake));
        kek_file_level_put_(w, baked->cuts, baked->cuts_count);
        kek_file_level_put_(w, baked->shades, baked->shades_count);
        for (uint16_t r = 0; r < desc->rooms_count; ++r) {
            KEK_FileLevel_RoomLight l = kek_file_level_room_light_record_(&baked->rooms[r]);
            kek_file_level_put_(w, &l, sizeof(l));
        }
    }
}

KEK_FileLevelError kek_file_level_write(KEK_AssetProvider* provider, const char* path,
                                        const KEK_FileLevelDesc* desc, uint16_t* out_index) {
    KEK_FileLevelWriter_ w;
    KEK_FileLevelError error = KEK_FILE_LEVEL_OK;
    uint16_t index = 0;
    uint32_t strings = 0, brushes = 0;
    int flushed;

    if (out_index) {
        *out_index = 0;
    }
    if (!provider || !path || !desc) {
        return KEK_FILE_LEVEL_NO_FILE;
    }
    error = kek_file_level_check_desc_(desc, &brushes, &index);
    if (error == KEK_FILE_LEVEL_OK) {
        strings = kek_file_level_strings_size_(desc, &error, &index);
    }
    if (error != KEK_FILE_LEVEL_OK) {
        if (out_index) {
            *out_index = index;
        }
        return error;
    }

    w.failed = 0;
    if (!kek_asset_open_write(provider, path, &w.stream)) {
        return KEK_FILE_LEVEL_NO_FILE;
    }
    kek_file_level_write_body_(&w, desc, strings, brushes);
    flushed = kek_asset_flush(&w.stream);
    kek_asset_close(&w.stream);
    return w.failed || !flushed ? KEK_FILE_LEVEL_WRITE_FAILED : KEK_FILE_LEVEL_OK;
}
