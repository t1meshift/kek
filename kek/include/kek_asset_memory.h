#ifndef KEK_ASSET_MEMORY_H
#define KEK_ASSET_MEMORY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include "kek_asset.h"

/*
A KEK_AssetProvider over a table of files already in memory: assets linked
into the executable, a ROM image, or test input built on the fly. Pure C — no
stdio, no allocation — so it works on every target the engine does, including
the ones with no file system at all.

The provider neither copies nor owns anything. The table, every path in it and
every byte it points at have to outlive the provider and every stream opened on
it.

It can also be written to, given files to write into: buffers the caller
owns, each with a fixed capacity, which open_write fills in. That is how a
writer is tested without a file system, by writing a file and reading it
back, and how a target with no disk keeps a save in memory it can put
somewhere else (a battery-backed RAM, a memory card) itself.
*/

typedef struct KEK_MemoryAsset {
    const char* path;  /* matched exactly, byte for byte */
    const void* bytes; /* may be null only when size is 0 */
    size_t size;
} KEK_MemoryAsset;

/* Longest path a written file can have, with its terminating zero. */
#define KEK_MEMORY_FILE_PATH_MAX 64u

/* A file the provider writes into. The caller sets bytes and capacity and
   leaves path empty; open_write takes the first file already at the path, or
   else the first with an empty path, copies the path in and empties it.
   Writes past capacity are cut short, which a writer sees as a short write.
   Clearing path frees the file for another. */
typedef struct KEK_MemoryFile {
    char path[KEK_MEMORY_FILE_PATH_MAX];
    unsigned char* bytes;
    size_t capacity;
    size_t size;
} KEK_MemoryFile;

typedef struct KEK_MemoryAssetProvider {
    /* First, so that &provider->base is what the engine is handed and the
       callbacks can cast it back. */
    KEK_AssetProvider base;
    const KEK_MemoryAsset* assets;
    size_t count;
    KEK_MemoryFile* files;
    size_t files_count;
} KEK_MemoryAssetProvider;

/* When two entries share a path, the first one wins. Read-only: open_write
   stays null until kek_asset_memory_set_files. */
void kek_asset_memory_init(KEK_MemoryAssetProvider* provider, const KEK_MemoryAsset* assets, size_t count);

/* Gives the provider files to write into, and sets its open_write; null or
   none takes it away again. A written file is read through the same provider,
   and shadows an entry of the table with the same path, as a save shadows the
   one the game shipped with. A stream reading a file sees it as it was when
   the stream was opened, as long as nothing writes to it meanwhile. */
void kek_asset_memory_set_files(KEK_MemoryAssetProvider* provider, KEK_MemoryFile* files, size_t count);

#ifdef __cplusplus
}
#endif

#endif // KEK_ASSET_MEMORY_H
