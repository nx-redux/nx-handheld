// Core pixel formats to the RGBA the renderer takes.

#include "ma_pixel_conv.h"

// ARM NEON SIMD optimization for pixel format conversion
#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>

// Convert 8 RGB565 pixels to RGBA using NEON (processes 16 bytes → 32 bytes)
static inline void convert_rgb565_to_rgba_neon(const uint16_t* __restrict src, uint32_t* __restrict dst) {
	// Load 8 RGB565 pixels (128 bits)
	uint16x8_t rgb565 = vld1q_u16(src);

	// Extract RGB components using bit manipulation
	// R: bits 11-15 (5 bits) → scale to 8 bits
	// G: bits 5-10 (6 bits) → scale to 8 bits
	// B: bits 0-4 (5 bits) → scale to 8 bits

	uint8x8_t r5 = vmovn_u16(vshrq_n_u16(vandq_u16(rgb565, vdupq_n_u16(0xF800)), 11));
	uint8x8_t g6 = vmovn_u16(vshrq_n_u16(vandq_u16(rgb565, vdupq_n_u16(0x07E0)), 5));
	uint8x8_t b5 = vmovn_u16(vandq_u16(rgb565, vdupq_n_u16(0x001F)));

	// Scale 5-bit to 8-bit: (val * 255) / 31 ≈ (val << 3) | (val >> 2)
	// Scale 6-bit to 8-bit: (val * 255) / 63 ≈ (val << 2) | (val >> 4)
	uint8x8_t r8 = vorr_u8(vshl_n_u8(r5, 3), vshr_n_u8(r5, 2));
	uint8x8_t g8 = vorr_u8(vshl_n_u8(g6, 2), vshr_n_u8(g6, 4));
	uint8x8_t b8 = vorr_u8(vshl_n_u8(b5, 3), vshr_n_u8(b5, 2));
	uint8x8_t a8 = vdup_n_u8(0xFF);

	// Interleave RGBA
	uint8x8x4_t rgba;
	rgba.val[0] = r8;
	rgba.val[1] = g8;
	rgba.val[2] = b8;
	rgba.val[3] = a8;

	// Store as RGBA (32 bytes)
	vst4_u8((uint8_t*)dst, rgba);
}

// Convert 4 XRGB8888 pixels to RGBA using NEON (processes 16 bytes → 16 bytes)
static inline void convert_xrgb8888_to_rgba_neon(const uint32_t* __restrict src, uint32_t* __restrict dst) {
	// Load 4 XRGB8888 pixels
	uint32x4_t xrgb = vld1q_u32(src);

	// XRGB8888: 0xXXRRGGBB → RGBA: 0xAABBGGRR
	// Extract components
	uint32x4_t r = vandq_u32(vshrq_n_u32(xrgb, 16), vdupq_n_u32(0xFF));
	uint32x4_t g = vandq_u32(vshrq_n_u32(xrgb, 8), vdupq_n_u32(0xFF));
	uint32x4_t b = vandq_u32(xrgb, vdupq_n_u32(0xFF));
	uint32x4_t a = vdupq_n_u32(0xFF);

	// Reconstruct as RGBA
	uint32x4_t rgba = vorrq_u32(vorrq_u32(r, vshlq_n_u32(g, 8)), vorrq_u32(vshlq_n_u32(b, 16), vshlq_n_u32(a, 24)));

	vst1q_u32(dst, rgba);
}
#endif

// Convert XRGB8888 to RGBA format (handles pitch correctly)
void convert_xrgb8888_to_rgba(const void* src, uint32_t* dst, unsigned width, unsigned height, size_t pitch) {
	const uint32_t* srcData = (const uint32_t*)src;
	unsigned srcPitchInPixels = pitch / sizeof(uint32_t);

	for (unsigned y = 0; y < height; y++) {
		const uint32_t* srcRow = srcData + y * srcPitchInPixels;
		uint32_t* dstRow = dst + y * width;
		unsigned x = 0;

#if defined(__ARM_NEON) || defined(__aarch64__)
		// NEON: process 4 pixels at a time
		for (; x + 3 < width; x += 4) {
			convert_xrgb8888_to_rgba_neon(srcRow + x, dstRow + x);
		}
#endif
		// Handle remaining pixels in the row
		for (; x < width; x++) {
			uint32_t pixel = srcRow[x];
			dstRow[x] = (pixel & 0x0000FF00) | ((pixel & 0x00FF0000) >> 16) | ((pixel & 0x000000FF) << 16) | 0xFF000000;
		}
	}
}

// Convert RGB565 to RGBA format (handles pitch correctly)
void convert_rgb565_to_rgba(const void* src, uint32_t* dst, unsigned width, unsigned height, size_t pitch) {
	const uint16_t* srcData = (const uint16_t*)src;
	unsigned srcPitchInPixels = pitch / sizeof(uint16_t);

	for (unsigned y = 0; y < height; y++) {
		const uint16_t* srcRow = srcData + y * srcPitchInPixels;
		uint32_t* dstRow = dst + y * width;
		unsigned x = 0;

#if defined(__ARM_NEON) || defined(__aarch64__)
		// NEON: process 8 pixels at a time
		for (; x + 7 < width; x += 8) {
			convert_rgb565_to_rgba_neon(srcRow + x, dstRow + x);
		}
#endif
		// Handle remaining pixels in the row
		for (; x < width; x++) {
			uint16_t pixel = srcRow[x];
			uint8_t r = (pixel >> 11) & 0x1F;
			uint8_t g = (pixel >> 5) & 0x3F;
			uint8_t b = pixel & 0x1F;

			r = (r << 3) | (r >> 2);
			g = (g << 2) | (g >> 4);
			b = (b << 3) | (b >> 2);

			dstRow[x] = (0xFF << 24) | (b << 16) | (g << 8) | r;
		}
	}
}
