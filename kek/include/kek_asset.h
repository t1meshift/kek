#ifndef KEK_ASSET_H
#define KEK_ASSET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

typedef struct KEK_AssetStream KEK_AssetStream;
typedef struct KEK_AssetProvider KEK_AssetProvider;

typedef struct KEK_AssetInfo {
    size_t size;
} KEK_AssetInfo;

/* Files come through a provider, which the platform implements: the library
   does no I/O of its own. A stream is opened either to read (open) or to
   write (open_write), and a stream of one kind leaves the other kind's
   entries null; the kek_asset_* wrappers below treat a null entry as a
   failure, so a caller never has to check the table itself.

   Writing is for what the engine and its tools produce: a level written by
   an editor or exporter, a game's saves. A written stream starts empty at
   offset 0; write appends at the current offset and moves it on, and seek
   goes back within what has been written, so a header whose counts are
   known only at the end can be written as a placeholder first and filled in
   afterwards. size is how much has been written. flush reports whether
   everything written so far made it out: close cannot say, and a writer
   that wants to know whether its file is whole calls flush before close. */
typedef struct KEK_AssetStreamVTable {
    size_t (*read)(KEK_AssetStream* stream, void* dst, size_t size);
    int (*seek)(KEK_AssetStream* stream, size_t offset);
    size_t (*tell)(KEK_AssetStream* stream);
    size_t (*size)(KEK_AssetStream* stream);
    void (*close)(KEK_AssetStream* stream);
    /* Null on a stream opened for reading. Returns the bytes written, fewer
       than asked when the medium is full or failing. */
    size_t (*write)(KEK_AssetStream* stream, const void* src, size_t size);
    /* Null on a stream opened for reading. 1 when every write so far is out
       of the stream's hands, 0 when any of them failed. */
    int (*flush)(KEK_AssetStream* stream);
} KEK_AssetStreamVTable;

struct KEK_AssetStream {
    const KEK_AssetStreamVTable* vt;
    unsigned char impl[64];
};

struct KEK_AssetProvider {
    int (*stat)(struct KEK_AssetProvider* provider, const char* path, KEK_AssetInfo* out_info);
    int (*open)(struct KEK_AssetProvider* provider, const char* path, KEK_AssetStream* out_stream);
    /* Opens path to write, replacing what was there; null for a provider that
       only reads (a ROM image, assets linked into the executable). What a
       write that fails part way leaves behind is the provider's: a file
       system keeps the part written, so a game that must not lose its last
       save writes to a second name and keeps the first until the second
       flushes. */
    int (*open_write)(struct KEK_AssetProvider* provider, const char* path, KEK_AssetStream* out_stream);
};

/* 0, with out_stream's vt null, when the provider does not write or the open
   fails; the stream is then safe to pass to every call below and to close. */
static inline int kek_asset_open_write(KEK_AssetProvider* provider, const char* path, KEK_AssetStream* out_stream) {
    if (!out_stream) {
        return 0;
    }
    out_stream->vt = 0;
    if (!provider || !provider->open_write || !path) {
        return 0;
    }

    if (!provider->open_write(provider, path, out_stream)) {
        out_stream->vt = 0;
        return 0;
    }
    return 1;
}

static inline size_t kek_asset_write(KEK_AssetStream* stream, const void* src, size_t size) {
    if (!stream || !stream->vt || !stream->vt->write || !src || size == 0) {
        return 0;
    }

    return stream->vt->write(stream, src, size);
}

static inline int kek_asset_flush(KEK_AssetStream* stream) {
    if (!stream || !stream->vt || !stream->vt->flush) {
        return 0;
    }

    return stream->vt->flush(stream);
}

static inline size_t kek_asset_read(KEK_AssetStream* stream, void* dst, size_t size) {
    if (!stream || !stream->vt || !stream->vt->read) {
        return 0;
    }

    return stream->vt->read(stream, dst, size);
}

static inline int kek_asset_seek(KEK_AssetStream* stream, size_t offset) {
    if (!stream || !stream->vt || !stream->vt->seek) {
        return 0;
    }

    return stream->vt->seek(stream, offset);
}

static inline size_t kek_asset_tell(KEK_AssetStream* stream) {
    if (!stream || !stream->vt || !stream->vt->tell) {
        return 0;
    }

    return stream->vt->tell(stream);
}

static inline size_t kek_asset_size(KEK_AssetStream* stream) {
    if (!stream || !stream->vt || !stream->vt->size) {
        return 0;
    }

    return stream->vt->size(stream);
}

static inline void kek_asset_close(KEK_AssetStream* stream) {
    if (!stream || !stream->vt) {
        return;
    }

    if (stream->vt->close) {
        stream->vt->close(stream);
    }
    stream->vt = 0;
}

#ifdef __cplusplus
}
#endif

#endif // KEK_ASSET_H
