// Host test for common/png_write.c: verifies ARGB->RGB8, ARGB->RGBA8, and
// RGBA32->RGBA8 streaming PNG round-trips, chunk CRCs, IHDR fields, and atomic
// unwritable-path failure.
#include "../png_write.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int fails = 0;
#define CHECK(c, msg)                  \
	do {                               \
		if (!(c)) {                    \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		} else                         \
			printf("PASS: %s\n", msg); \
	} while (0)

static uint32_t get32(const unsigned char* p) {
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static unsigned char* decode_png(const char* path, int w, int h, uint8_t want_color_type, size_t* out_raw_len) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	rewind(f);
	unsigned char* d = malloc((size_t)n);
	if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(d);
		return NULL;
	}
	fclose(f);
	CHECK(n > 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0, "PNG signature");

	unsigned char* idat = NULL;
	size_t idat_len = 0;
	int crc_ok = 1, ihdr_ok = 0, iend = 0;
	for (long i = 8; i + 12 <= n;) {
		uint32_t len = get32(d + i);
		const unsigned char* type = d + i + 4;
		if (crc32(crc32(0L, type, 4), type + 4, len) != get32(type + 4 + len))
			crc_ok = 0;
		if (!memcmp(type, "IHDR", 4))
			ihdr_ok = get32(type + 4) == (uint32_t)w && get32(type + 8) == (uint32_t)h &&
					  type[12] == 8 && type[13] == want_color_type;
		if (!memcmp(type, "IDAT", 4)) {
			idat = realloc(idat, idat_len + len);
			memcpy(idat + idat_len, type + 4, len);
			idat_len += len;
		}
		if (!memcmp(type, "IEND", 4))
			iend = 1;
		i += 12 + (long)len;
	}
	CHECK(crc_ok, "every chunk CRC matches");
	CHECK(ihdr_ok, "IHDR size, depth, color type");
	CHECK(iend, "ends with IEND");

	int bpp = (want_color_type == 2) ? 3 : 4;
	uLongf raw_len = (uLongf)h * (uLongf)(1 + w * bpp);
	unsigned char* raw = malloc(raw_len);
	CHECK(raw && uncompress(raw, &raw_len, idat, (uLong)idat_len) == Z_OK &&
			  raw_len == (uLongf)h * (uLongf)(1 + w * bpp),
		  "IDAT inflates to h rows");
	*out_raw_len = (size_t)raw_len;
	free(idat);
	free(d);
	return raw;
}

int main(void) {
	const int w = 37, h = 23, pitch = w * 4 + 12; // odd size, padded rows
	uint32_t* argb = calloc((size_t)h, (size_t)pitch);
	uint8_t* rgba = calloc((size_t)h, (size_t)pitch);
	for (int y = 0; y < h; y++) {
		uint32_t* ar = (uint32_t*)((uint8_t*)argb + (size_t)y * (size_t)pitch);
		uint8_t* rr = rgba + (size_t)y * (size_t)pitch;
		for (int x = 0; x < w; x++) {
			uint8_t a = (uint8_t)(0x40 + ((x + y) & 0x7F));
			uint8_t r = (uint8_t)(x * 7);
			uint8_t g = (uint8_t)(y * 11);
			uint8_t b = (uint8_t)((x ^ y) & 0xFF);
			ar[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
			rr[x * 4 + 0] = r;
			rr[x * 4 + 1] = g;
			rr[x * 4 + 2] = b;
			rr[x * 4 + 3] = a;
		}
	}

	const char* path = "/tmp/nx_test_png_write.png";
	size_t raw_len = 0;

	// 1. ARGB -> RGB8
	CHECK(PngWrite_saveARGB_toRGB(path, argb, w, h, pitch, Z_BEST_SPEED), "saveARGB_toRGB writes file");
	unsigned char* raw = decode_png(path, w, h, 2, &raw_len);
	int same = raw != NULL;
	for (int y = 0; same && y < h; y++) {
		const unsigned char* r = raw + y * (1 + w * 3);
		if (r[0] != 0)
			same = 0;
		for (int x = 0; x < w; x++) {
			uint32_t p = ((uint32_t*)((uint8_t*)argb + (size_t)y * (size_t)pitch))[x];
			if (r[1 + x * 3] != (uint8_t)(p >> 16) || r[2 + x * 3] != (uint8_t)(p >> 8) || r[3 + x * 3] != (uint8_t)p)
				same = 0;
		}
	}
	CHECK(same, "ARGB->RGB8 pixels round-trip");
	free(raw);

	// 2. ARGB -> RGBA8
	CHECK(PngWrite_saveARGB_toRGBA(path, argb, w, h, pitch, Z_DEFAULT_COMPRESSION), "saveARGB_toRGBA writes file");
	raw = decode_png(path, w, h, 6, &raw_len);
	same = raw != NULL;
	for (int y = 0; same && y < h; y++) {
		const unsigned char* r = raw + y * (1 + w * 4);
		if (r[0] != 0)
			same = 0;
		for (int x = 0; x < w; x++) {
			uint32_t p = ((uint32_t*)((uint8_t*)argb + (size_t)y * (size_t)pitch))[x];
			if (r[1 + x * 4] != (uint8_t)(p >> 16) || r[2 + x * 4] != (uint8_t)(p >> 8) ||
				r[3 + x * 4] != (uint8_t)p || r[4 + x * 4] != (uint8_t)(p >> 24))
				same = 0;
		}
	}
	CHECK(same, "ARGB->RGBA8 pixels round-trip");
	free(raw);

	// 3. RGBA8 -> RGBA8
	CHECK(PngWrite_saveRGBA8(path, rgba, w, h, pitch, Z_DEFAULT_COMPRESSION), "saveRGBA8 writes file");
	raw = decode_png(path, w, h, 6, &raw_len);
	same = raw != NULL;
	for (int y = 0; same && y < h; y++) {
		const unsigned char* r = raw + y * (1 + w * 4);
		const uint8_t* src = rgba + (size_t)y * (size_t)pitch;
		if (r[0] != 0 || memcmp(r + 1, src, (size_t)w * 4) != 0)
			same = 0;
	}
	CHECK(same, "RGBA8 pixels round-trip");
	free(raw);

	CHECK(!PngWrite_saveARGB_toRGB("/nonexistent-dir/x.png", argb, w, h, pitch, Z_BEST_SPEED), "unwritable path fails");
	remove(path);
	free(argb);
	free(rgba);
	printf(fails ? "test_png_write: %d FAILED\n" : "test_png_write: OK\n", fails);
	return fails != 0;
}
