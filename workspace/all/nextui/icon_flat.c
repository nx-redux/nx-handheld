// Colour icon -> flat white shape. SDL-free, host-tested by common/tests/test_icon_flat.c.

#include "icon_flat.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define VISIBLE_ALPHA 200	// over this a pixel's colour counts
#define FLAT_DIST 40		// this near the main colour is the main colour...
#define FLAT_SHARE 0.97f	// ...and with this share of the pixels there, the icon is flat already
#define TILE_FILL 0.85f		// a tile covers this share of its box...
#define TILE_ASPECT 1.15f	// ...and is about square
#define SPLIT_MIN 24		// the least colour distance that tells two areas apart
#define HAIRLINE_FILL 0.06f // a piece covering less of its box than this is a leftover of the tile's edge
#define KEPT_MIN 0.03f		// less than this share of the icon left: nothing to see
#define KEPT_MAX 0.97f		// more than this: a solid block, its details lost
#define PIECE_ALPHA 8		// a piece's pixels are at least this opaque

typedef struct {
	int x0, y0, x1, y1; // inclusive
} Box;

static void grow(Box* b, int x, int y) {
	if (x < b->x0)
		b->x0 = x;
	if (x > b->x1)
		b->x1 = x;
	if (y < b->y0)
		b->y0 = y;
	if (y > b->y1)
		b->y1 = y;
}

static int channel(uint32_t p, int c) {
	return (p >> (16 - 8 * c)) & 0xFF;
}

static int bin(uint32_t p) {
	return (channel(p, 0) >> 4) << 8 | (channel(p, 1) >> 4) << 4 | channel(p, 2) >> 4;
}

// The most common colour of the visible pixels: the mean of the fullest of 16x16x16 bins and its neighbours
static void mainColor(const uint32_t* px, int w, int h, int stride, float out[3]) {
	int count[4096] = {0};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (px[y * stride + x] >> 24 > VISIBLE_ALPHA)
				count[bin(px[y * stride + x])]++;
	int best = 0;
	for (int i = 1; i < 4096; i++)
		if (count[i] > count[best])
			best = i;
	float sum[3] = {0};
	int n = 0;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			uint32_t p = px[y * stride + x];
			int b = bin(p);
			if (p >> 24 <= VISIBLE_ALPHA || abs((b >> 8) - (best >> 8)) > 1 ||
				abs((b >> 4 & 15) - (best >> 4 & 15)) > 1 || abs((b & 15) - (best & 15)) > 1)
				continue;
			for (int c = 0; c < 3; c++)
				sum[c] += channel(p, c);
			n++;
		}
	for (int c = 0; c < 3; c++)
		out[c] = n ? sum[c] / n : 0;
}

// Otsu's threshold: the distance that best splits the pixels into near and far
static int splitDistance(const int hist[256], int n) {
	double total = 0, near_sum = 0, best = 0;
	for (int i = 0; i < 256; i++)
		total += (double)i * hist[i];
	int near_n = 0, split = 0;
	for (int i = 0; i < 256; i++) {
		near_n += hist[i];
		near_sum += (double)i * hist[i];
		if (!near_n || near_n == n)
			continue;
		double d = near_sum / near_n - (total - near_sum) / (n - near_n);
		double between = (double)near_n * (n - near_n) * d * d;
		if (between > best)
			best = between, split = i;
	}
	return split > SPLIT_MIN ? split : SPLIT_MIN;
}

// 0 at from, 1 at to, eased between: keeps the edges anti-aliased
static float ease(float v, float from, float to) {
	float t = (v - from) / (to - from);
	if (t < 0)
		t = 0;
	if (t > 1)
		t = 1;
	return t * t * (3 - 2 * t);
}

// Clears the hairline pieces of a (w x h alphas). stack: room for w * h; seen: w * h zeroes.
static void dropHairlines(uint8_t* a, int w, int h, int* stack, uint8_t* seen) {
	for (int start = 0; start < w * h; start++) {
		if (seen[start] || a[start] < PIECE_ALPHA)
			continue;
		// a piece is listed in stack as it is found, so its pixels are all there at the end
		int n = 0;
		float ink = 0;
		Box b = {w, h, -1, -1};
		stack[n++] = start;
		seen[start] = 1;
		for (int i = 0; i < n; i++) {
			int x = stack[i] % w, y = stack[i] / w;
			grow(&b, x, y);
			ink += a[stack[i]] / 255.0f;
			for (int ny = y > 0 ? y - 1 : 0; ny <= y + 1 && ny < h; ny++)
				for (int nx = x > 0 ? x - 1 : 0; nx <= x + 1 && nx < w; nx++) {
					int j = ny * w + nx;
					if (!seen[j] && a[j] >= PIECE_ALPHA) {
						seen[j] = 1;
						stack[n++] = j;
					}
				}
		}
		if (ink < HAIRLINE_FILL * (b.x1 - b.x0 + 1) * (b.y1 - b.y0 + 1))
			for (int i = 0; i < n; i++)
				a[stack[i]] = 0;
	}
}

bool IconFlat_argb(uint32_t* px, int w, int h, int stride) {
	if (!px || w < 1 || h < 1 || w > ICON_FLAT_MAX_SIDE || h > ICON_FLAT_MAX_SIDE)
		return false;
	size_t size = (size_t)w * h;
	float* dist = malloc(size * sizeof(*dist));
	int* stack = malloc(size * sizeof(*stack));
	uint8_t* seen = calloc(size, 1);
	uint8_t* alpha = malloc(size);
	bool ok = false;
	if (!dist || !stack || !seen || !alpha)
		goto done;

	float base[3];
	mainColor(px, w, h, stride, base);
	int hist[256] = {0};
	int n = 0, near = 0;
	float before = 0, after = 0;
	Box box = {w, h, -1, -1};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			uint32_t p = px[y * stride + x];
			float sq = 0;
			for (int c = 0; c < 3; c++)
				sq += (channel(p, c) - base[c]) * (channel(p, c) - base[c]);
			float d = sqrtf(sq / 3);
			dist[y * w + x] = d;
			alpha[y * w + x] = p >> 24;
			before += p >> 24;
			if (p >> 24 <= VISIBLE_ALPHA)
				continue;
			n++;
			near += d < FLAT_DIST;
			hist[d < 255 ? (int)d : 255]++;
			grow(&box, x, y);
		}
	if (!n)
		goto done;

	if (near < n * FLAT_SHARE) {
		int bw = box.x1 - box.x0 + 1, bh = box.y1 - box.y0 + 1;
		int longer = bw > bh ? bw : bh, shorter = bw > bh ? bh : bw;
		bool tile = n > TILE_FILL * bw * bh && longer <= TILE_ASPECT * shorter;
		int split = splitDistance(hist, n);
		for (size_t i = 0; i < size; i++) {
			float far = ease(dist[i], split * 0.75f, split * 1.25f);
			alpha[i] = (uint8_t)(alpha[i] * (tile ? far : 1 - far) + 0.5f);
		}
		if (tile)
			dropHairlines(alpha, w, h, stack, seen);
		for (size_t i = 0; i < size; i++)
			after += alpha[i];
		if (after < before * KEPT_MIN || after > before * KEPT_MAX)
			goto done;
	}
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			px[y * stride + x] = (uint32_t)alpha[y * w + x] << 24 | 0xFFFFFF;
	ok = true;
done:
	free(dist);
	free(stack);
	free(seen);
	free(alpha);
	return ok;
}

bool IconFlat_bounds(const uint32_t* px, int w, int h, int stride, int* bx, int* by, int* bw, int* bh) {
	Box b = {w, h, -1, -1};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (px[y * stride + x] >> 24 > 16)
				grow(&b, x, y);
	if (b.x1 < 0)
		return false;
	*bx = b.x0, *by = b.y0, *bw = b.x1 - b.x0 + 1, *bh = b.y1 - b.y0 + 1;
	return true;
}
