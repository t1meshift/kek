#ifndef KEK_FILE_MUSIC_H
#define KEK_FILE_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_macro.h"
#include "kek_music.h"

/* KMU, a tracker song: a ProTracker module with its patterns unpacked into
   fixed cells, for kek_music.h (docs/formats.md). */

typedef struct KEK_FileMusic_Header {
    char magic[4];           /* "KMUS" */
    uint16_t version;        /* 1 */
    uint8_t channels;        /* 4..8 */
    uint8_t samples_count;   /* 1..31 */
    uint8_t orders_count;    /* 1..128 */
    uint8_t restart_order;   /* < orders_count */
    uint16_t patterns_count; /* 1..64 */
    uint32_t data_size;      /* bytes of sample data after the patterns */
    uint32_t reserved;       /* 0 */
} KEK_FileMusic_Header;

typedef struct KEK_FileMusic_Sample {
    char name[22];          /* NUL-padded text, not interpreted */
    int8_t finetune;        /* -8..7 */
    uint8_t volume;         /* 0..64 */
    uint32_t data_offset;   /* into the sample data */
    uint32_t length;        /* bytes, 0 for an empty slot */
    uint32_t loop_start;
    uint32_t loop_length;   /* 0: no loop, else >= 2 and loop_start + loop_length <= length */
} KEK_FileMusic_Sample;

/* Read with one read each, so the layout is the format. Has to keep matching
   scripts/mod_to_kmu.py: KMU_HEADER_STRUCT = "<4sHBBBBHII",
   KMU_SAMPLE_STRUCT = "<22sbBIIII". See docs/formats.md. */
KEK_STATIC_ASSERT_DECL(kmu_header_size, sizeof(KEK_FileMusic_Header) == 20);
KEK_STATIC_ASSERT_DECL(kmu_header_magic, offsetof(KEK_FileMusic_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(kmu_header_version, offsetof(KEK_FileMusic_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(kmu_header_channels, offsetof(KEK_FileMusic_Header, channels) == 6);
KEK_STATIC_ASSERT_DECL(kmu_header_samples, offsetof(KEK_FileMusic_Header, samples_count) == 7);
KEK_STATIC_ASSERT_DECL(kmu_header_orders, offsetof(KEK_FileMusic_Header, orders_count) == 8);
KEK_STATIC_ASSERT_DECL(kmu_header_restart, offsetof(KEK_FileMusic_Header, restart_order) == 9);
KEK_STATIC_ASSERT_DECL(kmu_header_patterns, offsetof(KEK_FileMusic_Header, patterns_count) == 10);
KEK_STATIC_ASSERT_DECL(kmu_header_data_size, offsetof(KEK_FileMusic_Header, data_size) == 12);
KEK_STATIC_ASSERT_DECL(kmu_header_reserved, offsetof(KEK_FileMusic_Header, reserved) == 16);

KEK_STATIC_ASSERT_DECL(kmu_sample_size, sizeof(KEK_FileMusic_Sample) == 40);
KEK_STATIC_ASSERT_DECL(kmu_sample_name, offsetof(KEK_FileMusic_Sample, name) == 0);
KEK_STATIC_ASSERT_DECL(kmu_sample_finetune, offsetof(KEK_FileMusic_Sample, finetune) == 22);
KEK_STATIC_ASSERT_DECL(kmu_sample_volume, offsetof(KEK_FileMusic_Sample, volume) == 23);
KEK_STATIC_ASSERT_DECL(kmu_sample_offset, offsetof(KEK_FileMusic_Sample, data_offset) == 24);
KEK_STATIC_ASSERT_DECL(kmu_sample_length, offsetof(KEK_FileMusic_Sample, length) == 28);
KEK_STATIC_ASSERT_DECL(kmu_sample_loop_start, offsetof(KEK_FileMusic_Sample, loop_start) == 32);
KEK_STATIC_ASSERT_DECL(kmu_sample_loop_length, offsetof(KEK_FileMusic_Sample, loop_length) == 36);

/* A cell is read straight into the arena as a KEK_SongCell. */
KEK_STATIC_ASSERT_DECL(kmu_cell_size, sizeof(KEK_SongCell) == 4);
KEK_STATIC_ASSERT_DECL(kmu_cell_note, offsetof(KEK_SongCell, note) == 0);
KEK_STATIC_ASSERT_DECL(kmu_cell_sample, offsetof(KEK_SongCell, sample) == 1);
KEK_STATIC_ASSERT_DECL(kmu_cell_effect, offsetof(KEK_SongCell, effect) == 2);
KEK_STATIC_ASSERT_DECL(kmu_cell_param, offsetof(KEK_SongCell, param) == 3);

typedef enum KEK_FileMusicError {
    KEK_FILEMUSIC_OK = 0,
    KEK_FILEMUSIC_NO_FILE,     /* null argument, missing asset provider/file, or open failed */
    KEK_FILEMUSIC_TRUNCATED,   /* file ends before the header, a table, the patterns or the sample data complete */
    KEK_FILEMUSIC_BAD_HEADER,  /* wrong magic/version, a count out of range, a bad restart order, or non-zero reserved */
    KEK_FILEMUSIC_BAD_ORDERS,  /* an order names a pattern the file does not have */
    KEK_FILEMUSIC_BAD_SAMPLE,  /* finetune, volume, loop or extent out of range */
    KEK_FILEMUSIC_BAD_PATTERN, /* a cell with a note, sample or effect out of range */
    KEK_FILEMUSIC_NO_MEMORY    /* patterns and sample data do not fit in the engine's arena */
} KEK_FileMusicError;

/* Loads a .kmu song into *song, allocating the patterns and the sample data
   as one block of e->arena. *song is cleared on entry and on any error, and a
   block taken before a failing check is freed, so a failed load leaks no
   arena. Play it with kek_music_play(); releasing an arena mark taken before
   this call stops the music if it is playing from this song. */
KEK_FileMusicError kek_file_music_load(KEK_engine* e, const char* path, KEK_Song* song);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_MUSIC_H
