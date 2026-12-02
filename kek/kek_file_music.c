#include <string.h>
#include "kek_file_music.h"
#include "kek_internal.h"

static int kek_file_music_read_(KEK_AssetStream* stream, void* out, size_t size) {
    return size > 0 && kek_asset_read(stream, out, size) == size;
}

static int kek_file_music_sample_valid_(const KEK_FileMusic_Sample* s, uint32_t data_size) {
    if (s->finetune < -8 || s->finetune > 7 || s->volume > 64u) {
        return 0;
    }
    if (s->data_offset > data_size || s->length > data_size - s->data_offset) {
        return 0;
    }
    if (s->loop_length != 0u) {
        /* Compared without adding, which could wrap. */
        if (s->loop_length < 2u || s->loop_start > s->length || s->loop_length > s->length - s->loop_start) {
            return 0;
        }
    } else if (s->loop_start != 0u) {
        return 0;
    }
    return 1;
}

static KEK_FileMusicError kek_file_music_load_(KEK_engine* e, KEK_AssetStream* stream,
                                               size_t file_size, KEK_Song* song) {
    KEK_FileMusic_Header hdr;
    KEK_FileMusic_Sample samples[KEK_SONG_SAMPLES_MAX];
    uint8_t orders[KEK_SONG_ORDERS_MAX];
    size_t pattern_bytes;
    size_t fixed_bytes;
    size_t block = 0u;
    /* One arena block: the cells, then the samples. Typed views of it come
       from the void* the arena returns, not by casting a byte pointer. */
    void* mem;
    uint8_t* payload;
    const KEK_SongCell* cells;
    const int8_t* sample_data;

    if (!kek_file_music_read_(stream, &hdr, sizeof(hdr))) {
        return KEK_FILEMUSIC_TRUNCATED;
    }
    if (memcmp(hdr.magic, "KMUS", 4) != 0
        || hdr.version != 1u
        || hdr.channels < KEK_SONG_CHANNELS_MIN
        || hdr.channels > KEK_SONG_CHANNELS_MAX
        || hdr.samples_count == 0u
        || hdr.samples_count > KEK_SONG_SAMPLES_MAX
        || hdr.orders_count == 0u
        || hdr.orders_count > KEK_SONG_ORDERS_MAX
        || hdr.restart_order >= hdr.orders_count
        || hdr.patterns_count == 0u
        || hdr.patterns_count > KEK_SONG_PATTERNS_MAX
        || hdr.reserved != 0u) {
        return KEK_FILEMUSIC_BAD_HEADER;
    }

    for (uint32_t i = 0u; i < hdr.samples_count; ++i) {
        if (!kek_file_music_read_(stream, &samples[i], sizeof(samples[i]))) {
            return KEK_FILEMUSIC_TRUNCATED;
        }
        if (!kek_file_music_sample_valid_(&samples[i], hdr.data_size)) {
            return KEK_FILEMUSIC_BAD_SAMPLE;
        }
    }
    if (!kek_file_music_read_(stream, orders, sizeof(orders))) {
        return KEK_FILEMUSIC_TRUNCATED;
    }
    for (uint32_t i = 0u; i < hdr.orders_count; ++i) {
        if (orders[i] >= hdr.patterns_count) {
            return KEK_FILEMUSIC_BAD_ORDERS;
        }
    }

    pattern_bytes = (size_t)hdr.patterns_count * KEK_SONG_ROWS * hdr.channels * sizeof(KEK_SongCell);
    fixed_bytes = sizeof(hdr) + (size_t)hdr.samples_count * sizeof(samples[0]) + sizeof(orders);
    if (file_size < fixed_bytes || pattern_bytes + (size_t)hdr.data_size > file_size - fixed_bytes) {
        return KEK_FILEMUSIC_TRUNCATED;
    }

    mem = kek_arena_alloc(&e->arena, pattern_bytes + hdr.data_size, &block);
    if (!mem) {
        return KEK_FILEMUSIC_NO_MEMORY;
    }
    payload = mem;
    cells = mem;
    sample_data = (const int8_t*)payload + pattern_bytes;
    if (!kek_file_music_read_(stream, payload, pattern_bytes)
        || (hdr.data_size != 0u && !kek_file_music_read_(stream, payload + pattern_bytes, hdr.data_size))) {
        kek_arena_free(&e->arena, block);
        return KEK_FILEMUSIC_TRUNCATED;
    }

    for (size_t i = 0u; i < pattern_bytes / sizeof(KEK_SongCell); ++i) {
        const KEK_SongCell* cell = &cells[i];
        if (cell->note > KEK_SONG_NOTES || cell->sample > hdr.samples_count || cell->effect > 15u) {
            kek_arena_free(&e->arena, block);
            return KEK_FILEMUSIC_BAD_PATTERN;
        }
    }

    song->channels = hdr.channels;
    song->samples_count = hdr.samples_count;
    song->orders_count = hdr.orders_count;
    song->restart_order = hdr.restart_order;
    song->patterns_count = hdr.patterns_count;
    memcpy(song->orders, orders, sizeof(song->orders));
    song->cells = cells;
    song->arena_block = block;
    for (uint32_t i = 0u; i < hdr.samples_count; ++i) {
        KEK_SongSample* dst = &song->samples[i];
        const KEK_FileMusic_Sample* src = &samples[i];

        dst->length = src->length;
        dst->data = src->length ? sample_data + src->data_offset : 0;
        dst->loop_start = src->loop_start;
        dst->loop_length = src->loop_length;
        dst->finetune = src->finetune;
        dst->volume = src->volume;
    }
    return KEK_FILEMUSIC_OK;
}

KEK_FileMusicError kek_file_music_load(KEK_engine* e, const char* path, KEK_Song* song) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileMusicError error;

    if (!song) {
        return KEK_FILEMUSIC_NO_FILE;
    }
    memset(song, 0, sizeof(*song));
    if (!e || !path || !e->assets || !e->assets->stat(e->assets, path, &info)
        || !e->assets->open(e->assets, path, &stream)) {
        return KEK_FILEMUSIC_NO_FILE;
    }

    error = kek_file_music_load_(e, &stream, info.size, song);
    kek_asset_close(&stream);
    if (error != KEK_FILEMUSIC_OK) {
        memset(song, 0, sizeof(*song));
    }
    return error;
}
