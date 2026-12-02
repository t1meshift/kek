#ifndef KEK_CFG_H
#define KEK_CFG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_asset.h"

/*
INI-style configuration reader and writer over KEK_AssetProvider/KEK_AssetStream.
Pure C99 with fixed stack buffers (no allocation, no stdio, no locale):

    [section]
    key = value
    # or ; at the start of a line (after optional whitespace) is a comment

Lines may end in LF or CRLF. Leading and trailing ASCII spaces and tabs are
trimmed around section names, keys and values. Lines longer than the fixed
reader buffer or without '=' / valid '[section]' are skipped safely.
*/

#define KEK_CFG_LINE_MAX 256u

typedef void (*KEK_CfgCallback)(const char* section, const char* key, const char* value, void* ctx);

/* Streams an open INI file and invokes cb for every valid key = value entry.
   Keys before any [section] header receive section "". Returns 1 on success,
   0 on invalid arguments (null/unreadable stream or null callback). */
int kek_cfg_read_stream(KEK_AssetStream* stream, KEK_CfgCallback cb, void* ctx);

/* Opens path through provider and parses it with kek_cfg_read_stream.
   Returns 1 if the file was opened and parsed, 0 if missing or unreadable. */
int kek_cfg_read(KEK_AssetProvider* provider, const char* path, KEK_CfgCallback cb, void* ctx);

/* Pure-ASCII typed parsers. Leading and trailing ASCII spaces/tabs are
   ignored. Return 1 on a valid parse, 0 leaving *out untouched on failure. */
int kek_cfg_parse_int(const char* value, int32_t* out);
int kek_cfg_parse_float(const char* value, float* out);
/* Accepts 1/0, true/false, on/off, yes/no (ASCII case-insensitive). */
int kek_cfg_parse_bool(const char* value, int* out);

/* Writer helpers over a stream opened with kek_asset_open_write.
   Return 1 on full write, 0 on short write or invalid arguments. */
int kek_cfg_write_section(KEK_AssetStream* stream, const char* section);
int kek_cfg_write_str(KEK_AssetStream* stream, const char* key, const char* value);
int kek_cfg_write_int(KEK_AssetStream* stream, const char* key, int32_t value);
int kek_cfg_write_float(KEK_AssetStream* stream, const char* key, float value);
int kek_cfg_write_bool(KEK_AssetStream* stream, const char* key, int value);

#ifdef __cplusplus
}
#endif

#endif // KEK_CFG_H
