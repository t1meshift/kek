#ifndef KEK_FILE_PALETTE_H
#define KEK_FILE_PALETTE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_macro.h"
#include "kek_palette.h"

#define KEK_FILE_PALETTE_VERSION 1u
#define KEK_FILE_PALETTE_SHADING_LEVELS_MAX 64u

typedef struct KEK_FilePalette_Header {
    char magic[4];           /* "KPAL", not NUL-terminated */
    uint16_t version;        /* 1 */
    uint16_t shading_levels; /* 0 = no shading table stored; >0 = shading_levels * 256 bytes follow */
    uint32_t reserved;       /* written as 0 */
} KEK_FilePalette_Header;

/* Read with a single read(sizeof(hdr)), so the layout is the format rather than
   a detail. Has to keep matching KPF_HEADER_STRUCT = "<4sHHI" in
   scripts/kek_palette.py. See docs/formats.md. */
KEK_STATIC_ASSERT_DECL(kpf_header_size, sizeof(KEK_FilePalette_Header) == 12);
KEK_STATIC_ASSERT_DECL(kpf_header_magic, offsetof(KEK_FilePalette_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(kpf_header_version, offsetof(KEK_FilePalette_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(kpf_header_shading_levels, offsetof(KEK_FilePalette_Header, shading_levels) == 6);
KEK_STATIC_ASSERT_DECL(kpf_header_reserved, offsetof(KEK_FilePalette_Header, reserved) == 8);

/* Reads a .kpf (KPAL) palette file from provider into out_palette (and
   optionally out_shading). Validates the header, 6-bit VGA channel range
   (0..63), and exact payload size.

   If the file carries shading_levels > 0, out_shading is non-NULL, and the
   file's shading_levels matches shading_levels, the shading table is read into
   out_shading and *out_has_shading is set to 1; otherwise any shading bytes in
   the file are validated/skipped and *out_has_shading is set to 0.
   out_has_shading may be NULL.

   Returns 1 on success, 0 on failure. On failure out_palette, out_shading, and
   *out_has_shading are left untouched. */
int kek_file_palette_read(KEK_AssetProvider* provider, const char* path, KEK_palette_item out_palette[256],
                          uint8_t* out_shading, uint16_t shading_levels, int* out_has_shading);

/* Loads a .kpf palette file through e->assets and installs it on e.
   When the file contains a shading table matching KEK_PALETTE_SHADING_LEVELS,
   it is installed directly via kek_set_shading_palette without recomputing;
   otherwise kek_set_palette computes the shading table from the palette.

   Returns 1 on success, 0 on failure without modifying e->palette or
   e->shading_palette. */
int kek_file_palette_load(KEK_engine* e, const char* path);

#ifdef __cplusplus
}
#endif

#endif /* KEK_FILE_PALETTE_H */
