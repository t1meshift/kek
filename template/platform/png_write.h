#ifndef PNG_WRITE_H
#define PNG_WRITE_H

#include <stdint.h>

/* Writes an 8-bit indexed PNG: the engine's frame as it is, one byte a pixel,
   with its palette as PLTE. The image data goes out as stored (uncompressed)
   deflate blocks, so the writer needs no zlib and no heap; a 320x200 frame is
   ~65 KB on disk. rgb is 256 entries of three 0..255 bytes. Each pixel becomes
   a scale x scale square, 1..16, for a picture a person can read.
   Returns 1 on success, 0 on bad arguments, a frame too wide for the row
   buffer (width * scale over 16384) or an I/O error. */
int png_write_indexed(const char* path, const uint8_t* pixels, uint32_t width, uint32_t height,
                      uint32_t scale, const uint8_t rgb[768]);

/* CRC-32 (IEEE 802.3, the one PNG and zip use) of a buffer, from 0. The
   headless runner prints it per frame so two runs can be compared without
   diffing images. */
uint32_t png_crc32(const uint8_t* data, uint32_t size);

#endif // PNG_WRITE_H
