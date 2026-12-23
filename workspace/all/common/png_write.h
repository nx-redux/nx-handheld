#ifndef PNG_WRITE_H
#define PNG_WRITE_H

// Unified zlib PNG writer and chunk helpers (NO SDL). Shared by minarch
// save-state thumbnails (ARGB8888 -> RGB8), nextui placeholder art cache
// (ARGB8888 -> RGB8), osdmusic accent tinting (RGBA32 -> RGBA8), and
// common/png_palette.c (indexed PNG chunks).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

static const uint8_t PNG_SIGNATURE[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

static inline void PngWrite_putBE32(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

// Append one PNG chunk (length, type, data, CRC over type + data) into `buf` at *pos.
static inline void PngWrite_putChunkBuf(uint8_t* buf, size_t* pos, const char type[4],
										const uint8_t* data, uint32_t len) {
	uint8_t* p = buf + *pos;
	PngWrite_putBE32(p, len);
	memcpy(p + 4, type, 4);
	if (len)
		memcpy(p + 8, data, len);
	uint32_t crc = (uint32_t)crc32(0L, p + 4, len + 4);
	PngWrite_putBE32(p + 8 + len, crc);
	*pos += 12 + (size_t)len;
}

// Stream one PNG chunk to `f`.
bool PngWrite_writeChunkFile(FILE* f, const char type[4], const uint8_t* data, uint32_t len);

// Streaming deflate (256 KB IDAT chunks, filter 0) + atomic <path>.tmp -> fsync -> rename.
// `pitch_bytes` is the source row stride in BYTES.
// `zlib_level`: Z_BEST_SPEED (1) .. Z_BEST_COMPRESSION (9) or Z_DEFAULT_COMPRESSION (-1).
bool PngWrite_saveARGB_toRGB(const char* path, const uint32_t* argb, int w, int h, int pitch_bytes, int zlib_level);
bool PngWrite_saveARGB_toRGBA(const char* path, const uint32_t* argb, int w, int h, int pitch_bytes, int zlib_level);
bool PngWrite_saveRGBA8(const char* path, const uint8_t* rgba, int w, int h, int pitch_bytes, int zlib_level);

#endif // PNG_WRITE_H
