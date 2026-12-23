#include "png_write.h"
#include "file_util.h"

#include <stdlib.h>

bool PngWrite_writeChunkFile(FILE* f, const char type[4], const uint8_t* data, uint32_t len) {
	uint8_t head[8];
	PngWrite_putBE32(head, len);
	memcpy(head + 4, type, 4);
	uLong crc = crc32(0L, (const Bytef*)type, 4);
	if (len)
		crc = crc32(crc, data, len);
	uint8_t tail[4];
	PngWrite_putBE32(tail, (uint32_t)crc);
	return fwrite(head, 1, 8, f) == 8 &&
		   (!len || fwrite(data, 1, len, f) == len) &&
		   fwrite(tail, 1, 4, f) == 4;
}

typedef enum {
	PNG_SRC_ARGB_TO_RGB,
	PNG_SRC_ARGB_TO_RGBA,
	PNG_SRC_RGBA8,
} PngSrcKind;

static bool save_png_stream(const char* path, const void* pixels, int w, int h, int pitch_bytes,
							PngSrcKind kind, int zlib_level) {
	if (!path || !pixels || w <= 0 || h <= 0 || pitch_bytes < w * 4)
		return false;

	char tmp[PATH_MAX + 8];
	FILE* f = file_atomic_open(path, tmp, sizeof(tmp));
	if (!f)
		return false;

	int bpp = (kind == PNG_SRC_ARGB_TO_RGB) ? 3 : 4;
	uint8_t color_type = (kind == PNG_SRC_ARGB_TO_RGB) ? 2 : 6;
	size_t row_len = 1 + (size_t)w * (size_t)bpp;
	uint8_t* row = (uint8_t*)malloc(row_len);
	size_t out_cap = 256 * 1024;
	uint8_t* out = (uint8_t*)malloc(out_cap);
	z_stream z;
	memset(&z, 0, sizeof(z));
	bool z_inited = false;
	bool ok = row && out;
	if (ok) {
		z_inited = (deflateInit(&z, zlib_level) == Z_OK);
		ok = z_inited;
	}

	uint8_t ihdr[13];
	PngWrite_putBE32(ihdr, (uint32_t)w);
	PngWrite_putBE32(ihdr + 4, (uint32_t)h);
	ihdr[8] = 8;
	ihdr[9] = color_type;
	ihdr[10] = 0; // deflate
	ihdr[11] = 0; // adaptive filtering (row filter 0)
	ihdr[12] = 0; // non-interlaced

	ok = ok && fwrite(PNG_SIGNATURE, 1, sizeof(PNG_SIGNATURE), f) == sizeof(PNG_SIGNATURE) &&
		 PngWrite_writeChunkFile(f, "IHDR", ihdr, 13);

	for (int y = 0; ok && y <= h; y++) {
		int flush = (y == h) ? Z_FINISH : Z_NO_FLUSH;
		if (y < h) {
			const uint8_t* src_row = (const uint8_t*)pixels + (size_t)y * (size_t)pitch_bytes;
			uint8_t* dst = row;
			*dst++ = 0; // filter: none
			if (kind == PNG_SRC_RGBA8) {
				memcpy(dst, src_row, (size_t)w * 4);
			} else if (kind == PNG_SRC_ARGB_TO_RGB) {
				const uint32_t* src = (const uint32_t*)src_row;
				for (int x = 0; x < w; x++) {
					uint32_t p = src[x];
					*dst++ = (uint8_t)(p >> 16);
					*dst++ = (uint8_t)(p >> 8);
					*dst++ = (uint8_t)p;
				}
			} else {
				const uint32_t* src = (const uint32_t*)src_row;
				for (int x = 0; x < w; x++) {
					uint32_t p = src[x];
					*dst++ = (uint8_t)(p >> 16);
					*dst++ = (uint8_t)(p >> 8);
					*dst++ = (uint8_t)p;
					*dst++ = (uint8_t)(p >> 24);
				}
			}
			z.next_in = row;
			z.avail_in = (uInt)row_len;
		} else {
			z.next_in = NULL;
			z.avail_in = 0;
		}
		int ret = Z_OK;
		do {
			z.next_out = out;
			z.avail_out = (uInt)out_cap;
			ret = deflate(&z, flush);
			if (ret == Z_STREAM_ERROR) {
				ok = false;
				break;
			}
			uint32_t have = (uint32_t)(out_cap - z.avail_out);
			if (have && !PngWrite_writeChunkFile(f, "IDAT", out, have))
				ok = false;
		} while (ok && z.avail_out == 0);
		if (flush == Z_FINISH && ret != Z_STREAM_END)
			ok = false;
	}
	ok = ok && PngWrite_writeChunkFile(f, "IEND", NULL, 0);

	if (z_inited)
		deflateEnd(&z);
	free(row);
	free(out);
	return file_atomic_finish(f, tmp, path, ok);
}

bool PngWrite_saveARGB_toRGB(const char* path, const uint32_t* argb, int w, int h, int pitch_bytes, int zlib_level) {
	return save_png_stream(path, argb, w, h, pitch_bytes, PNG_SRC_ARGB_TO_RGB, zlib_level);
}

bool PngWrite_saveARGB_toRGBA(const char* path, const uint32_t* argb, int w, int h, int pitch_bytes, int zlib_level) {
	return save_png_stream(path, argb, w, h, pitch_bytes, PNG_SRC_ARGB_TO_RGBA, zlib_level);
}

bool PngWrite_saveRGBA8(const char* path, const uint8_t* rgba, int w, int h, int pitch_bytes, int zlib_level) {
	return save_png_stream(path, rgba, w, h, pitch_bytes, PNG_SRC_RGBA8, zlib_level);
}
