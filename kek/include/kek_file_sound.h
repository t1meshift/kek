#ifndef KEK_FILE_SOUND_H
#define KEK_FILE_SOUND_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_audio.h"
#include "kek_macro.h"

/* KSB, a sound bank: named PCM8, PCM16 or IMA-ADPCM sound buffers packed
   into one arena payload block (docs/formats.md). */

typedef struct KEK_FileSound_Header {
    char magic[4];         /* "KSND" */
    uint16_t version;      /* 1 */
    uint16_t sounds_count; /* 1..KEK_SOUND_BANK_MAX */
    uint32_t data_size;    /* bytes of audio payload following the entry table */
    uint32_t reserved;     /* 0 */
} KEK_FileSound_Header;

typedef struct KEK_FileSound_Entry {
    char name[16];         /* NUL-terminated, NUL-padded, not empty, unique */
    uint32_t data_offset;  /* byte offset inside the audio payload */
    uint32_t byte_size;    /* byte size of this sound's encoded payload */
    uint32_t sample_count; /* at least 1 */
    uint16_t sample_rate;  /* 4000..48000 */
    uint8_t codec;         /* KEK_SoundCodec: 0 = PCM8, 1 = PCM16, 2 = IMA-ADPCM */
    uint8_t flags;         /* bit 0: KEK_SOUND_FLAG_LOOP */
} KEK_FileSound_Entry;

/* Read with one read each, so the layout is the format. Has to keep matching
   scripts/wav_to_ksb.py: KSB_HEADER_STRUCT = "<4sHHII",
   KSB_ENTRY_STRUCT = "<16sIIIHBB". See docs/formats.md. */
KEK_STATIC_ASSERT_DECL(ksb_header_size, sizeof(KEK_FileSound_Header) == 16);
KEK_STATIC_ASSERT_DECL(ksb_header_magic, offsetof(KEK_FileSound_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(ksb_header_version, offsetof(KEK_FileSound_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(ksb_header_sounds, offsetof(KEK_FileSound_Header, sounds_count) == 6);
KEK_STATIC_ASSERT_DECL(ksb_header_data_size, offsetof(KEK_FileSound_Header, data_size) == 8);
KEK_STATIC_ASSERT_DECL(ksb_header_reserved, offsetof(KEK_FileSound_Header, reserved) == 12);

KEK_STATIC_ASSERT_DECL(ksb_entry_size, sizeof(KEK_FileSound_Entry) == 32);
KEK_STATIC_ASSERT_DECL(ksb_entry_name, offsetof(KEK_FileSound_Entry, name) == 0);
KEK_STATIC_ASSERT_DECL(ksb_entry_offset, offsetof(KEK_FileSound_Entry, data_offset) == 16);
KEK_STATIC_ASSERT_DECL(ksb_entry_bytes, offsetof(KEK_FileSound_Entry, byte_size) == 20);
KEK_STATIC_ASSERT_DECL(ksb_entry_samples, offsetof(KEK_FileSound_Entry, sample_count) == 24);
KEK_STATIC_ASSERT_DECL(ksb_entry_rate, offsetof(KEK_FileSound_Entry, sample_rate) == 28);
KEK_STATIC_ASSERT_DECL(ksb_entry_codec, offsetof(KEK_FileSound_Entry, codec) == 30);
KEK_STATIC_ASSERT_DECL(ksb_entry_flags, offsetof(KEK_FileSound_Entry, flags) == 31);
KEK_STATIC_ASSERT_DECL(ksb_entry_name_fits, sizeof(((KEK_FileSound_Entry*)0)->name) == KEK_SOUND_NAME_MAX);

typedef enum KEK_FileSoundError {
    KEK_FILESOUND_OK = 0,
    KEK_FILESOUND_NO_FILE,    /* null argument, missing asset provider/file, or open failed */
    KEK_FILESOUND_TRUNCATED,  /* file ends before header, entry table or payload completes */
    KEK_FILESOUND_BAD_HEADER, /* wrong magic/version, invalid sounds_count, zero data_size, or non-zero reserved */
    KEK_FILESOUND_BAD_ENTRY,  /* invalid/duplicate name, codec, flags, sample_rate, sample_count, byte_size, offset, or ADPCM header */
    KEK_FILESOUND_NO_MEMORY   /* payload does not fit in the engine's arena */
} KEK_FileSoundError;

/* Loads a .ksb sound bank into *bank, allocating the shared sample payload
   once in e->arena. *bank is cleared on entry and on any error, and any
   allocation made before a payload/ADPCM validation failure is freed so failed
   loads leak zero arena bytes. */
KEK_FileSoundError kek_file_sound_load(KEK_engine* e, const char* path, KEK_SoundBank* bank);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_SOUND_H
