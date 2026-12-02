#include <stddef.h>
#include <string.h>
#include "kek_file_palette.h"
#include "kek_config.h"
#include "kek_internal.h"

static int kek_file_palette_read_exact_(KEK_AssetStream* stream, void* dst, size_t size) {
    return size > 0 && kek_asset_read(stream, dst, size) == size;
}

static int kek_file_palette_validate_(const KEK_palette_item palette[256]) {
    for (int i = 0; i < 256; ++i) {
        if (palette[i].r > 63u || palette[i].g > 63u || palette[i].b > 63u) {
            return 0;
        }
    }
    return 1;
}

static int kek_file_palette_read_shading_(KEK_AssetStream* stream, uint16_t levels, uint8_t* out_shading) {
    uint8_t staging[KEK_FILE_PALETTE_SHADING_LEVELS_MAX * 256u];
    size_t total = (size_t)levels * 256u;
    uint8_t extra;

    if (!kek_file_palette_read_exact_(stream, staging, total)) {
        return 0;
    }
    if (kek_asset_read(stream, &extra, 1u) != 0) {
        return 0;
    }
    memcpy(out_shading, staging, total);
    return 1;
}

static int kek_file_palette_skip_shading_(KEK_AssetStream* stream, uint16_t levels) {
    uint8_t row[256];
    uint8_t extra;

    for (uint16_t i = 0; i < levels; ++i) {
        if (!kek_file_palette_read_exact_(stream, row, sizeof(row))) {
            return 0;
        }
    }
    return kek_asset_read(stream, &extra, 1u) == 0;
}

int kek_file_palette_read(KEK_AssetProvider* provider, const char* path, KEK_palette_item out_palette[256],
                          uint8_t* out_shading, uint16_t shading_levels, int* out_has_shading) {
    KEK_AssetInfo info;
    KEK_AssetStream stream;
    KEK_FilePalette_Header hdr;
    KEK_palette_item palette_buf[256];
    size_t expected_size;
    int has_shading = 0;
    uint8_t extra;

    if (!provider || !path || !out_palette || !provider->stat || !provider->open) {
        return 0;
    }

    if (!provider->stat(provider, path, &info) || info.size < sizeof(hdr) + sizeof(palette_buf)) {
        return 0;
    }

    if (!provider->open(provider, path, &stream)) {
        return 0;
    }

    if (!kek_file_palette_read_exact_(&stream, &hdr, sizeof(hdr))) {
        kek_asset_close(&stream);
        return 0;
    }

    if (hdr.magic[0] != 'K' || hdr.magic[1] != 'P' || hdr.magic[2] != 'A' || hdr.magic[3] != 'L'
        || hdr.version != KEK_FILE_PALETTE_VERSION
        || hdr.shading_levels > KEK_FILE_PALETTE_SHADING_LEVELS_MAX) {
        kek_asset_close(&stream);
        return 0;
    }

    expected_size = sizeof(hdr) + sizeof(palette_buf) + (size_t)hdr.shading_levels * 256u;
    if (info.size != expected_size) {
        kek_asset_close(&stream);
        return 0;
    }

    if (!kek_file_palette_read_exact_(&stream, palette_buf, sizeof(palette_buf))
        || !kek_file_palette_validate_(palette_buf)) {
        kek_asset_close(&stream);
        return 0;
    }

    if (hdr.shading_levels == 0u) {
        if (kek_asset_read(&stream, &extra, 1u) != 0) {
            kek_asset_close(&stream);
            return 0;
        }
        has_shading = 0;
    } else if (out_shading && hdr.shading_levels == shading_levels) {
        if (!kek_file_palette_read_shading_(&stream, hdr.shading_levels, out_shading)) {
            kek_asset_close(&stream);
            return 0;
        }
        has_shading = 1;
    } else {
        if (!kek_file_palette_skip_shading_(&stream, hdr.shading_levels)) {
            kek_asset_close(&stream);
            return 0;
        }
        has_shading = 0;
    }

    kek_asset_close(&stream);
    memcpy(out_palette, palette_buf, sizeof(palette_buf));
    if (out_has_shading) {
        *out_has_shading = has_shading;
    }
    return 1;
}

int kek_file_palette_load(KEK_engine* e, const char* path) {
    KEK_palette_item palette[256];
    uint8_t shading[256u * (size_t)KEK_PALETTE_SHADING_LEVELS];
    int has_shading = 0;

    if (!e || !e->assets || !e->palette || !e->shading_palette || !path) {
        return 0;
    }

    if (!kek_file_palette_read(e->assets, path, palette, shading,
                               (uint16_t)KEK_PALETTE_SHADING_LEVELS, &has_shading)) {
        return 0;
    }

    if (has_shading) {
        kek_set_display_palette(e, palette);
        kek_set_shading_palette(e, shading);
    } else {
        kek_set_palette(e, palette);
    }
    return 1;
}
