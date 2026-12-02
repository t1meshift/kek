#ifndef KEK_FILE_IMAGE_H
#define KEK_FILE_IMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_macro.h"

typedef struct KEK_FileImage_Header {
    char magic[4];      // "KIMG"
    uint16_t version;   // 1
    uint16_t width;     // 1..1024
    uint16_t height;    // 1..1024
    uint8_t encoding;   // 0 = raw indexed8, 1 = RLE indexed8
    uint8_t reserved[5];
} KEK_FileImage_Header;

/* Read with a single read(sizeof(hdr)), so the layout is the format rather than
   a detail. Has to keep matching KIF_HEADER_STRUCT = "<4sHHHB5x" in
   scripts/bmp_to_kif.py. See docs/formats.md. */
KEK_STATIC_ASSERT_DECL(kif_header_size, sizeof(KEK_FileImage_Header) == 16);
KEK_STATIC_ASSERT_DECL(kif_header_magic, offsetof(KEK_FileImage_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(kif_header_version, offsetof(KEK_FileImage_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(kif_header_width, offsetof(KEK_FileImage_Header, width) == 6);
KEK_STATIC_ASSERT_DECL(kif_header_height, offsetof(KEK_FileImage_Header, height) == 8);
KEK_STATIC_ASSERT_DECL(kif_header_encoding, offsetof(KEK_FileImage_Header, encoding) == 10);
KEK_STATIC_ASSERT_DECL(kif_header_reserved, offsetof(KEK_FileImage_Header, reserved) == 11);

/* Loads a KIF into the texture pool by name: when a live texture was loaded
   from the same path, byte for byte, that texture's handle comes back and
   nothing is read or allocated. A KMF naming its texture, a .klf's TEXS,
   and a game calling this directly all come through here, so two models
   naming one KIF share it.

   A texture loaded by name lives by arena marks, not by handle:
   kek_texture_destroy and kek_model_destroy leave it, and a release to a
   mark taken before it was loaded takes it. Because the arena is a stack,
   a texture found by its name was loaded before whoever found it, so it
   lives at least as long as anything loaded after it: a level released
   to its mark takes its own textures and leaves those it found from
   before the mark. A handle kept anywhere else (a game's struct) goes
   stale with the release, as every handle does.

   The path is kept with the pixels, in the same arena block, at its own
   length. KEK_TEXTURE_HANDLE_INVALID for no engine, no path, a file that
   is missing or not a KIF, or an arena or handle table that is full; a
   failed load leaves the arena as it was. */
KEK_TextureHandle kek_file_image_load(KEK_engine* e, const char* path);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_IMAGE_H
