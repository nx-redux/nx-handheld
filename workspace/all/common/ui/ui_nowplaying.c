#include "ui_nowplaying.h"
#include "api.h"
#include "defines.h"
#include <stdbool.h>
#include <stdint.h>

int UI_renderMediaBadge(SDL_Surface* dst, const char* text, int x, int y, int box_h, int* out_h) {
	SDL_Surface* surf = GFX_renderText(font.tiny, text, COLOR_GRAY);
	int h = box_h > 0 ? box_h : surf ? surf->h + SCALE1(4)
									 : SCALE1(16);
	if (out_h)
		*out_h = h;
	if (!surf)
		return 0;

	int w = surf->w + SCALE1(10);
	int text_y = box_h > 0 ? y + (h - surf->h) / 2 : y + SCALE1(2);
	SDL_FillRect(dst, &(SDL_Rect){x, y, w, h}, RGB_GRAY);
	SDL_FillRect(dst, &(SDL_Rect){x + 1, y + 1, w - 2, h - 2}, RGB_BLACK);
	SDL_BlitSurface(surf, NULL, dst, &(SDL_Rect){x + SCALE1(5), text_y});
	SDL_FreeSurface(surf);
	return w;
}

void UI_renderMediaCounter(SDL_Surface* dst, const char* text, int x, int y, int box_h) {
	SDL_Surface* surf = GFX_renderText(font.tiny, text, COLOR_GRAY);
	if (!surf)
		return;
	SDL_BlitSurface(surf, NULL, dst, &(SDL_Rect){x, y + (box_h - surf->h) / 2});
	SDL_FreeSurface(surf);
}

void UI_drawMediaBar(SDL_Surface* dst, int x, int y, int w, int h, int fill_w) {
	SDL_FillRect(dst, &(SDL_Rect){x, y, w, h}, SDL_MapRGBA(dst->format, 60, 60, 60, 255));
	if (fill_w > 0)
		SDL_FillRect(dst, &(SDL_Rect){x, y, fill_w, h}, SDL_MapRGBA(dst->format, 255, 255, 255, 255));
}

void UI_presentMediaLayer(SDL_Surface* surface, int x, int y, int layer) {
	PLAT_clearLayers(layer);
	PLAT_drawOnLayer(surface, x, y, surface->w, surface->h, 1.0f, false, layer);
	SDL_FreeSurface(surface);
	PLAT_GPU_Flip();
}

// The faded backdrop, and what it was made from
static SDL_Surface* cached_bg_surface = NULL;
static SDL_Surface* cached_bg_art_ptr = NULL; // Track pointer for cache invalidation
static int cached_bg_art_w = 0;				  // Track source dimensions for cache invalidation
static int cached_bg_art_h = 0;
static int cached_screen_w = 0; // Track screen dimensions
static int cached_screen_h = 0;

void UI_renderArtworkBackdrop(SDL_Surface* screen, SDL_Surface* artwork) {
	if (!artwork || !screen)
		return;
	if (artwork->w <= 0 || artwork->h <= 0)
		return;

	int hw = screen->w;
	int hh = screen->h;

	// Check if we need to regenerate the cached surface
	// Track both pointer and dimensions to detect changes
	bool needs_regen = (cached_bg_surface == NULL) ||
					   (cached_bg_art_ptr != artwork) ||
					   (cached_bg_art_w != artwork->w) ||
					   (cached_bg_art_h != artwork->h) ||
					   (cached_screen_w != hw) ||
					   (cached_screen_h != hh);

	if (needs_regen) {
		// Free old cached surface
		if (cached_bg_surface) {
			SDL_FreeSurface(cached_bg_surface);
			cached_bg_surface = NULL;
		}

		// Calculate dimensions: square background matching screen height
		// Shifted right so 25% of album art is off-screen, showing more of center
		int bg_size = hh; // Square size = screen height (for square album art)
		int bg_width = bg_size;
		int bg_height = bg_size;
		int bg_x = hw - bg_width + (int)(bg_width * 0.25f); // Shift right, hiding 25% off right edge
		int grad_x = hw - bg_width;							// Gradient stays at original right-edge position
		int bg_y = 0;										// Top edge (full height)

		// Create RGBA surface for the masked background
		cached_bg_surface = SDL_CreateRGBSurfaceWithFormat(0, hw, hh, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!cached_bg_surface)
			return;

		// Fill with transparent
		SDL_FillRect(cached_bg_surface, NULL, 0);

		// Scale album art to cover the square region
		SDL_Surface* scaled_art = SDL_CreateRGBSurfaceWithFormat(0, bg_width, bg_height, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!scaled_art) {
			SDL_FreeSurface(cached_bg_surface);
			cached_bg_surface = NULL;
			return;
		}

		// Scale the album art to fill the region (crop if needed)
		int src_w = artwork->w;
		int src_h = artwork->h;

		// Calculate scale to fill (crop excess)
		float scale_w = (float)bg_width / src_w;
		float scale_h = (float)bg_height / src_h;
		float scale = (scale_w > scale_h) ? scale_w : scale_h;

		int crop_w = (int)(bg_width / scale);
		int crop_h = (int)(bg_height / scale);
		int crop_x = (src_w - crop_w) / 2;
		int crop_y = (src_h - crop_h) / 2;

		if (crop_x < 0)
			crop_x = 0;
		if (crop_y < 0)
			crop_y = 0;
		if (crop_x + crop_w > src_w)
			crop_w = src_w - crop_x;
		if (crop_y + crop_h > src_h)
			crop_h = src_h - crop_y;

		SDL_Rect src_rect = {crop_x, crop_y, crop_w, crop_h};
		SDL_Rect dst_rect = {0, 0, bg_width, bg_height};
		SDL_BlitScaled(artwork, &src_rect, scaled_art, &dst_rect);

		// Apply triangular alpha mask with gradient
		// Lock surfaces for pixel access
		if (SDL_LockSurface(scaled_art) != 0 || SDL_LockSurface(cached_bg_surface) != 0) {
			SDL_FreeSurface(scaled_art);
			SDL_FreeSurface(cached_bg_surface);
			cached_bg_surface = NULL;
			return;
		}

		uint32_t* src_pixels = (uint32_t*)scaled_art->pixels;
		uint32_t* dst_pixels = (uint32_t*)cached_bg_surface->pixels;
		int src_pitch = scaled_art->pitch / 4;
		int dst_pitch = cached_bg_surface->pitch / 4;

		float max_opacity = 0.80f;				// 80% max opacity at right edge
		float feather_width = bg_width * 0.15f; // Feather zone: 15% of background width for soft edge

		for (int y = 0; y < bg_height; y++) {
			// Diagonal in SCREEN coordinates: from bottom-left of square to upper portion of square
			// Gradient uses original right-edge position (grad_x), not shifted album art position
			float t = (float)y / bg_height;

			// Screen coordinates of the diagonal line (based on original position)
			// At y=0 (top of square): screen_diag_x = grad_x + bg_width*0.35 (35% from left)
			// At y=bg_height (bottom of square): screen_diag_x = grad_x - bg_width*0.15 (15% further left)
			// This shifts the gradient left, showing more album art
			float screen_diag = grad_x + (bg_width * 0.35f) * (1.0f - t) - (bg_width * 0.15f);

			// Convert to local coordinates (relative to shifted bg_x for pixel mapping)
			float diag_x = screen_diag - bg_x;
			if (diag_x < 0)
				diag_x = 0; // Clamp to region bounds

			for (int x = 0; x < bg_width; x++) {
				// Calculate distance from diagonal line (can be negative for feathering)
				float dist_from_diag = (float)x - diag_x;

				// Calculate opacity based on distance from diagonal with feathering
				float opacity = 0.0f;

				// Total fade distance: from (diag_x - feather_width) to right edge
				// This creates one continuous smooth gradient
				float total_width = (bg_width - diag_x) + feather_width;
				float adjusted_dist = dist_from_diag + feather_width; // Shift so feather zone starts at 0

				if (adjusted_dist > 0 && total_width > 0) {
					float fade = adjusted_dist / total_width;
					if (fade > 1.0f)
						fade = 1.0f;

					// Apply smooth easing (smoothstep) for seamless transition
					fade = fade * fade * (3.0f - 2.0f * fade);

					opacity = fade * max_opacity;
				}

				if (opacity > 0.001f) {
					// Get source pixel
					uint32_t src_pixel = src_pixels[y * src_pitch + x];

					// Use SDL functions to properly extract/map colors for the pixel format
					uint8_t r, g, b, a;
					SDL_GetRGBA(src_pixel, scaled_art->format, &r, &g, &b, &a);

					uint8_t alpha = (uint8_t)(opacity * 255.0f);

					// Write to destination at correct screen position
					int dst_x = bg_x + x;
					int dst_y = bg_y + y;
					if (dst_x >= 0 && dst_x < hw && dst_y >= 0 && dst_y < hh) {
						dst_pixels[dst_y * dst_pitch + dst_x] = SDL_MapRGBA(cached_bg_surface->format, r, g, b, alpha);
					}
				}
			}
		}

		SDL_UnlockSurface(cached_bg_surface);
		SDL_UnlockSurface(scaled_art);
		SDL_FreeSurface(scaled_art);

		// Remember source info for cache validation
		cached_bg_art_ptr = artwork;
		cached_bg_art_w = artwork->w;
		cached_bg_art_h = artwork->h;
		cached_screen_w = hw;
		cached_screen_h = hh;
	}

	// Blit the cached background surface
	if (cached_bg_surface) {
		SDL_SetSurfaceBlendMode(cached_bg_surface, SDL_BLENDMODE_BLEND);
		SDL_BlitSurface(cached_bg_surface, NULL, screen, NULL);
	}
}

void UI_clearArtworkBackdrop(void) {
	if (cached_bg_surface) {
		SDL_FreeSurface(cached_bg_surface);
		cached_bg_surface = NULL;
	}
	cached_bg_art_ptr = NULL;
	cached_bg_art_w = 0;
	cached_bg_art_h = 0;
	cached_screen_w = 0;
	cached_screen_h = 0;
}
