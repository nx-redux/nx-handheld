#ifndef UI_SCROLLTEXT_H
#define UI_SCROLLTEXT_H

#include <stdbool.h>
#include <stdint.h>
#include "sdl.h"

// Scrolling text state for marquee animation
typedef struct {
	char text[512];		 // Text to display
	int text_width;		 // Full text width in pixels
	int max_width;		 // Maximum display width
	uint32_t start_time; // Animation start time
	bool needs_scroll;	 // True if text is wider than max_width
	int scroll_offset;	 // Current pixel offset for smooth scrolling
	bool use_gpu_scroll; // True = use GPU layer (every caller), False = software
	int last_x, last_y;	 // Last render position (for animate-only mode)
	// Last font used (for animate-only mode, which draws with it on later frames): must be a long-lived font
	// (font.* from api.h), never a UIFont_get / UI_textRole pointer, which a later UIFont_get may evict and close.
	TTF_Font* last_font;
	SDL_Color last_color;				// Last color used (for animate-only mode)
	SDL_Surface* cached_scroll_surface; // ScrollText_renderGPU_NoBg's strip, built on its first draw
	unsigned strip_video_gen;			// the strip's GPU texture belongs to this PLAT_videoGeneration
	bool scroll_active;					// True once GPU scroll has actually started (after delay)
	bool rtl;							// True if the text's base direction is RTL (Arabic) — reverses scroll
	// The GPU scroll's strip (its opaque accent ground) kept inside this rect, set by the caller before an update:
	// the selection pill when it is shorter than the font's line (w 0: none).
	SDL_Rect clip;
	// the GPU strip draws the text alone over what is under it (a Minimal name), not on the accent pill's opaque
	// ground; ScrollText_reset and ScrollText_clear set it false
	bool clear_ground;
} ScrollTextState;

void ScrollText_reset(ScrollTextState* state, const char* text,
					  TTF_Font* font, int max_width, bool use_gpu);
// Free the cached scroll surface and return the state to inactive/empty.
// Call when the scrolled row leaves the screen (screen switch, list exit).
void ScrollText_clear(ScrollTextState* state);
bool ScrollText_isScrolling(ScrollTextState* state);
bool ScrollText_needsRender(ScrollTextState* state);
void ScrollText_activateAfterDelay(ScrollTextState* state);
void ScrollText_animateOnly(ScrollTextState* state);
void ScrollText_render(ScrollTextState* state, TTF_Font* font,
					   SDL_Color color, SDL_Surface* screen, int x, int y);

// Unified update: checks for text change, resets if needed, and renders
// use_gpu: true for lists (GPU layer with pill bg), false for software (no bg); every caller passes true
void ScrollText_update(ScrollTextState* state, const char* text, TTF_Font* font,
					   int max_width, SDL_Color color, SDL_Surface* screen, int x, int y, bool use_gpu);

// GPU scroll without background (for player title)
// Uses PLAT_drawOnLayer to render to GPU layer without pill background
void ScrollText_renderGPU_NoBg(ScrollTextState* state, TTF_Font* font,
							   SDL_Color color, int x, int y);

#endif // UI_SCROLLTEXT_H
