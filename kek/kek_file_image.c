#include <stddef.h>
#include "kek_file_image.h"
#include "kek_internal.h"
#include "kek_texture.h"

/* Every way out after the texture is made discards it rather than destroying
   it: it is named from the start, and kek_texture_destroy refuses a named
   one, but until this returns nobody else can have found it. */
KEK_TextureHandle kek_file_image_load(KEK_engine* e, const char* path) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FileImage_Header hdr;
    KEK_TextureHandle handle;
    KEK_texture* out_texture;
    size_t pixel_count;
    size_t bytes_read;
    size_t written;

    if (!e || !path) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }
    handle = kek_pool_texture_find(e, path);
    if (handle != KEK_TEXTURE_HANDLE_INVALID) {
        return handle;
    }
    if (!e->assets) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    if (!e->assets->stat(e->assets, path, &info) || info.size < sizeof(hdr)) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    if (!e->assets->open(e->assets, path, &stream)) {
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    if (kek_asset_read(&stream, &hdr, sizeof(hdr)) < sizeof(hdr)) {
        kek_asset_close(&stream);
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    if (hdr.magic[0] != 'K' || hdr.magic[1] != 'I' || hdr.magic[2] != 'M' || hdr.magic[3] != 'G' ||
        hdr.version != 1 ||
        hdr.width == 0 || hdr.height == 0) {
        kek_asset_close(&stream);
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    /* No limit of its own: what the arena cannot hold, the pool refuses. */
    pixel_count = (size_t)hdr.width * (size_t)hdr.height;
    handle = kek_pool_texture_create_named(e, hdr.width, hdr.height, path);
    if (handle == KEK_TEXTURE_HANDLE_INVALID) {
        kek_asset_close(&stream);
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    out_texture = kek_texture_get(e, handle);
    if (!out_texture || !out_texture->data) {
        kek_asset_close(&stream);
        kek_pool_texture_discard(e, handle);
        return KEK_TEXTURE_HANDLE_INVALID;
    }

    if (hdr.encoding == 0) {
        if (info.size < sizeof(hdr) + pixel_count) {
            kek_asset_close(&stream);
            kek_pool_texture_discard(e, handle);
            return KEK_TEXTURE_HANDLE_INVALID;
        }

        bytes_read = kek_asset_read(&stream, out_texture->data, pixel_count);
        kek_asset_close(&stream);
        if (bytes_read < pixel_count) {
            kek_pool_texture_discard(e, handle);
            return KEK_TEXTURE_HANDLE_INVALID;
        }
        return handle;
    }

    if (hdr.encoding == 1) {
        written = 0;
        while (written < pixel_count) {
            uint8_t run[2];
            uint8_t count;
            uint8_t value;

            if (kek_asset_read(&stream, run, sizeof(run)) < sizeof(run)) {
                kek_asset_close(&stream);
                kek_pool_texture_discard(e, handle);
                return KEK_TEXTURE_HANDLE_INVALID;
            }

            count = run[0];
            value = run[1];
            if (count == 0 || written + count > pixel_count) {
                kek_asset_close(&stream);
                kek_pool_texture_discard(e, handle);
                return KEK_TEXTURE_HANDLE_INVALID;
            }

            for (size_t i = 0; i < count; ++i) {
                out_texture->data[written + i] = value;
            }
            written += count;
        }

        kek_asset_close(&stream);
        return handle;
    }

    kek_asset_close(&stream);
    kek_pool_texture_discard(e, handle);
    return KEK_TEXTURE_HANDLE_INVALID;
}
