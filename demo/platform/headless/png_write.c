#include "png_write.h"

#include <stddef.h>
#include <stdio.h>

/* The longest row, filter byte included, that the static buffer takes: a
   1024-pixel frame at 16x. */
#define PNG_ROW_MAX 16385u
/* A stored deflate block holds at most 65535 bytes. Each one goes out as its
   own IDAT chunk; PNG concatenates them back into one zlib stream. */
#define PNG_BLOCK_MAX 65535u

typedef struct PNG_Writer {
    FILE* file;
    int ok;
    uint32_t adler_a;
    uint32_t adler_b;
    /* Five bytes of stored-block header, then the block's data. */
    uint8_t block[5u + PNG_BLOCK_MAX];
    uint32_t block_size;
} PNG_Writer;

static uint32_t PNG_CRC_TABLE_[256];
static int PNG_CRC_READY_ = 0;
static PNG_Writer PNG_WRITER_;
static uint8_t PNG_ROW_[PNG_ROW_MAX];

static void png_crc_init_(void) {
    for (uint32_t n = 0; n < 256u; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        PNG_CRC_TABLE_[n] = c;
    }
    PNG_CRC_READY_ = 1;
}

/* crc is the running value before the final inversion, as PNG chains it
   across a chunk's type and data. */
static uint32_t png_crc_update_(uint32_t crc, const uint8_t* data, uint32_t size) {
    if (!PNG_CRC_READY_) {
        png_crc_init_();
    }
    for (uint32_t i = 0; i < size; ++i) {
        crc = PNG_CRC_TABLE_[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

uint32_t png_crc32(const uint8_t* data, uint32_t size) {
    return png_crc_update_(0xFFFFFFFFu, data, size) ^ 0xFFFFFFFFu;
}

static void png_put_u32_(uint8_t* dst, uint32_t v) {
    dst[0] = (uint8_t)(v >> 24);
    dst[1] = (uint8_t)(v >> 16);
    dst[2] = (uint8_t)(v >> 8);
    dst[3] = (uint8_t)v;
}

static void png_write_bytes_(PNG_Writer* w, const uint8_t* data, size_t size) {
    if (w->ok && size && fwrite(data, 1, size, w->file) != size) {
        w->ok = 0;
    }
}

static void png_chunk_(PNG_Writer* w, const char type[4], const uint8_t* data, uint32_t size) {
    uint8_t head[8];
    uint8_t tail[4];
    uint32_t crc;

    png_put_u32_(head, size);
    for (int i = 0; i < 4; ++i) {
        head[4 + i] = (uint8_t)type[i];
    }
    crc = png_crc_update_(0xFFFFFFFFu, head + 4, 4);
    crc = png_crc_update_(crc, data, size) ^ 0xFFFFFFFFu;
    png_put_u32_(tail, crc);

    png_write_bytes_(w, head, sizeof head);
    png_write_bytes_(w, data, size);
    png_write_bytes_(w, tail, sizeof tail);
}

static void png_flush_block_(PNG_Writer* w, int final) {
    uint32_t len = w->block_size;
    w->block[0] = (uint8_t)(final ? 1u : 0u); /* BFINAL, BTYPE 00: stored */
    w->block[1] = (uint8_t)(len & 0xFFu);
    w->block[2] = (uint8_t)(len >> 8);
    w->block[3] = (uint8_t)(~len & 0xFFu);
    w->block[4] = (uint8_t)((~len >> 8) & 0xFFu);
    png_chunk_(w, "IDAT", w->block, 5u + len);
    w->block_size = 0;
}

static void png_deflate_bytes_(PNG_Writer* w, const uint8_t* data, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) {
        w->adler_a = (w->adler_a + data[i]) % 65521u;
        w->adler_b = (w->adler_b + w->adler_a) % 65521u;
        w->block[5u + w->block_size++] = data[i];
        if (w->block_size == PNG_BLOCK_MAX) {
            png_flush_block_(w, 0);
        }
    }
}

int png_write_indexed(const char* path, const uint8_t* pixels, uint32_t width, uint32_t height,
                      uint32_t scale, const uint8_t rgb[768]) {
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    static const uint8_t zlib_header[2] = {0x78, 0x01}; /* deflate, 32 KB window, no dictionary */
    PNG_Writer* w = &PNG_WRITER_;
    uint8_t ihdr[13];
    uint8_t adler[4];
    uint32_t out_w;
    uint32_t out_h;

    if (!path || !pixels || !rgb || !width || !height || scale < 1u || scale > 16u) {
        return 0;
    }
    out_w = width * scale;
    out_h = height * scale;
    if (out_w + 1u > PNG_ROW_MAX) {
        return 0;
    }

    w->file = fopen(path, "wb");
    if (!w->file) {
        return 0;
    }
    w->ok = 1;
    w->adler_a = 1;
    w->adler_b = 0;
    w->block_size = 0;

    png_write_bytes_(w, signature, sizeof signature);

    png_put_u32_(ihdr, out_w);
    png_put_u32_(ihdr + 4, out_h);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 3;  /* colour type: indexed */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filtering, every row filter 0 here */
    ihdr[12] = 0; /* no interlace */
    png_chunk_(w, "IHDR", ihdr, sizeof ihdr);
    png_chunk_(w, "PLTE", rgb, 768);

    png_chunk_(w, "IDAT", zlib_header, sizeof zlib_header);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = pixels + (size_t)y * width;
        uint32_t n = 0;
        PNG_ROW_[n++] = 0; /* filter: none */
        for (uint32_t x = 0; x < width; ++x) {
            for (uint32_t s = 0; s < scale; ++s) {
                PNG_ROW_[n++] = src[x];
            }
        }
        for (uint32_t s = 0; s < scale; ++s) {
            png_deflate_bytes_(w, PNG_ROW_, n);
        }
    }
    png_flush_block_(w, 1);
    png_put_u32_(adler, w->adler_b << 16 | w->adler_a);
    png_chunk_(w, "IDAT", adler, sizeof adler);
    png_chunk_(w, "IEND", NULL, 0);

    if (fclose(w->file) != 0) {
        w->ok = 0;
    }
    w->file = NULL;
    return w->ok;
}
