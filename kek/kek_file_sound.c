#include <string.h>
#include "kek_file_sound.h"
#include "kek_internal.h"

#define KEK_FILESOUND_RATE_MIN 4000u
#define KEK_FILESOUND_RATE_MAX 48000u

static int kek_file_sound_read_(KEK_AssetStream* stream, void* out, size_t size) {
    return size > 0 && kek_asset_read(stream, out, size) == size;
}

static int kek_file_sound_entry_valid_(const KEK_FileSound_Entry* ent, uint32_t data_size,
                                       const KEK_FileSound_Entry* prev, uint16_t prev_count) {
    if (!memchr(ent->name, '\0', KEK_SOUND_NAME_MAX) || ent->name[0] == '\0') {
        return 0;
    }
    for (uint16_t i = 0u; i < prev_count; ++i) {
        if (strncmp(prev[i].name, ent->name, KEK_SOUND_NAME_MAX) == 0) {
            return 0;
        }
    }
    if (ent->sample_count == 0u
        || ent->sample_rate < KEK_FILESOUND_RATE_MIN
        || ent->sample_rate > KEK_FILESOUND_RATE_MAX
        || ent->codec > KEK_SOUND_IMA_ADPCM
        || (ent->flags & ~KEK_SOUND_FLAG_LOOP) != 0u) {
        return 0;
    }

    switch (ent->codec) {
        case KEK_SOUND_PCM8:
            if (ent->byte_size != ent->sample_count) {
                return 0;
            }
            break;
        case KEK_SOUND_PCM16:
            if (ent->sample_count > UINT32_MAX / 2u || ent->byte_size != ent->sample_count * 2u) {
                return 0;
            }
            break;
        case KEK_SOUND_IMA_ADPCM:
            if (ent->byte_size != 4u + (ent->sample_count / 2u)) {
                return 0;
            }
            break;
        default:
            return 0;
    }

    if (ent->data_offset > data_size || ent->byte_size > data_size - ent->data_offset) {
        return 0;
    }
    return 1;
}

static KEK_FileSoundError kek_file_sound_load_(KEK_engine* e, KEK_AssetStream* stream,
                                               size_t file_size, KEK_SoundBank* bank) {
    KEK_FileSound_Header hdr;
    KEK_FileSound_Entry entries[KEK_SOUND_BANK_MAX];
    size_t table_bytes;
    size_t block = 0u;
    uint8_t* payload;

    if (!kek_file_sound_read_(stream, &hdr, sizeof(hdr))) {
        return KEK_FILESOUND_TRUNCATED;
    }
    if (memcmp(hdr.magic, "KSND", 4) != 0
        || hdr.version != 1u
        || hdr.sounds_count == 0u
        || hdr.sounds_count > KEK_SOUND_BANK_MAX
        || hdr.data_size == 0u
        || hdr.reserved != 0u) {
        return KEK_FILESOUND_BAD_HEADER;
    }

    for (uint16_t i = 0u; i < hdr.sounds_count; ++i) {
        if (!kek_file_sound_read_(stream, &entries[i], sizeof(entries[i]))) {
            return KEK_FILESOUND_TRUNCATED;
        }
        if (!kek_file_sound_entry_valid_(&entries[i], hdr.data_size, entries, i)) {
            return KEK_FILESOUND_BAD_ENTRY;
        }
    }

    table_bytes = sizeof(hdr) + (size_t)hdr.sounds_count * sizeof(entries[0]);
    if (file_size < table_bytes || (size_t)hdr.data_size > file_size - table_bytes) {
        return KEK_FILESOUND_TRUNCATED;
    }

    payload = (uint8_t*)kek_arena_alloc(&e->arena, hdr.data_size, &block);
    if (!payload) {
        return KEK_FILESOUND_NO_MEMORY;
    }

    if (!kek_file_sound_read_(stream, payload, hdr.data_size)) {
        kek_arena_free(&e->arena, block);
        return KEK_FILESOUND_TRUNCATED;
    }

    for (uint16_t i = 0u; i < hdr.sounds_count; ++i) {
        if (entries[i].codec == KEK_SOUND_IMA_ADPCM) {
            const uint8_t* adpcm = payload + entries[i].data_offset;
            if (adpcm[2] > 88u || adpcm[3] != 0u) {
                kek_arena_free(&e->arena, block);
                return KEK_FILESOUND_BAD_ENTRY;
            }
        }
    }

    bank->sounds_count = hdr.sounds_count;
    bank->data = payload;
    bank->data_size = hdr.data_size;
    bank->arena_block = block;
    for (uint16_t i = 0u; i < hdr.sounds_count; ++i) {
        KEK_Sound* dst = &bank->sounds[i];
        const KEK_FileSound_Entry* src = &entries[i];

        memcpy(dst->name, src->name, KEK_SOUND_NAME_MAX);
        dst->data = payload + src->data_offset;
        dst->byte_size = src->byte_size;
        dst->sample_count = src->sample_count;
        dst->sample_rate = src->sample_rate;
        dst->codec = src->codec;
        dst->flags = src->flags;
        dst->arena_block = block;
    }
    return KEK_FILESOUND_OK;
}

KEK_FileSoundError kek_file_sound_load(KEK_engine* e, const char* path, KEK_SoundBank* bank) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileSoundError error;

    if (!bank) {
        return KEK_FILESOUND_NO_FILE;
    }
    memset(bank, 0, sizeof(*bank));
    if (!e || !path || !e->assets || !e->assets->stat(e->assets, path, &info)
        || !e->assets->open(e->assets, path, &stream)) {
        return KEK_FILESOUND_NO_FILE;
    }

    error = kek_file_sound_load_(e, &stream, info.size, bank);
    kek_asset_close(&stream);
    if (error != KEK_FILESOUND_OK) {
        memset(bank, 0, sizeof(*bank));
    }
    return error;
}
