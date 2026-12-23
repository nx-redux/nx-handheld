#ifndef UI_LIST_RICH_H
#define UI_LIST_RICH_H

#include <stdbool.h>
#include "sdl.h"
#include "ui_list.h" // ListLayout

// ---- Badged Pill Rendering ----

// Position information returned by UI_renderListItemPillBadged
typedef struct {
	int pill_width;		// Width of the title (inner) pill
	int text_x;			// X position for title text
	int text_y;			// Y position for title text (row 1)
	int subtitle_x;		// X position for subtitle text (row 2)
	int subtitle_y;		// Y position for subtitle text (row 2)
	int badge_x;		// X position for badge content start
	int badge_y;		// Y position for badge content (centered)
	int total_width;	// Total width of title pill + badge area
	int text_max_width; // Max width for text content
} ListItemBadgedPos;

// Render a two-row list item pill with optional right-side badge area.
// Item height is layout->item_h when taller than PILL_SIZE (fitted rows), else 1.5x PILL_SIZE.
// Title (title_font) + subtitle (subtitle_font).
// When badge_width > 0 and selected: THEME_COLOR2 outer capsule + THEME_COLOR1 inner.
// When badge_width == 0: single THEME_COLOR1 capsule.
// Caller renders badge content at badge_x, badge_y.
ListItemBadgedPos UI_renderListItemPillBadged(
	SDL_Surface* screen, ListLayout* layout,
	TTF_Font* title_font, TTF_Font* subtitle_font, TTF_Font* badge_font,
	const char* text, const char* subtitle, char* truncated,
	int y, bool selected, int badge_width, int extra_subtitle_width);

// ---- Rich Pill Rendering ----

// Position information returned by UI_renderListItemPillRich
typedef struct {
	int pill_width;				// Width of the rendered pill
	int title_x, title_y;		// Row 1 position (medium font)
	int subtitle_x, subtitle_y; // Row 2 position (small font)
	int image_x, image_y;		// Image position (top-left corner)
	int image_size;				// Image width & height (square)
	int text_max_width;			// Max width for text (for scrolling)
} ListItemRichPos;

// Render a 2-row list item pill with image area on the left
// Height is layout->item_h when taller than PILL_SIZE (fitted rows), else 1.5x PILL_SIZE. Image is square,
// vertically centered (item_h - 2 x SCALE1(4)).
// Row 1: title (medium font), Row 2: subtitle (small font)
// Caller renders image at image_x/image_y and text via UI_renderListItemText()
ListItemRichPos UI_renderListItemPillRich(SDL_Surface* screen, ListLayout* layout,
										  const char* title, const char* subtitle,
										  char* truncated,
										  int y, bool selected, bool has_image,
										  int extra_subtitle_width);

// ---- Rich Row ----

// A thumbnail row: a full-round capsule whose left end holds a circular thumbnail 4 dp in from its left, top and
// bottom edges, with the thumbnail's left edge on the list text start (UI_listTextX, the page title's x), so the
// capsule edge sits 4 dp left of that. The text starts 14 dp after the thumbnail and ends half a row before the
// capsule's right end. Title = the secondary role (0.8 x the list label) capped at row / 2.16, second line 0.8 x
// the title (the caption role); each line's box is 1.2 x its size, the pair centred in the row (UI_richRowText).
// Row height: layout->item_h (use UI_listFitRowHeight for whole rows).
typedef struct {
	int capsule_x, capsule_w;	// the capsule (drawn when selected)
	int image_x, image_y;		// thumbnail top-left
	int image_size;				// thumbnail diameter (row - 2 x 4 dp); load it round (radius image_size / 2)
	int text_x, text_max_width; // both lines
	int title_y, second_y;		// glyph tops (the font height centred in its line box)
	int title_px, second_px;	// font sizes: fetch each with UIFont_getPx(px, false) right where it's drawn (a
								//   UIFont pointer is only valid until the next UIFont_get)
} RichRowPos;

// Thumbnail diameter for rows of row_h (load the images at this size).
int UI_richRowImageSize(int row_h);
// Draw the capsule when selected and return the positions; the caller blits the thumbnail and draws the text
// (UI_renderListItemText with UIFont_getPx(pos.title_px), then the second line in UIFont_getPx(pos.second_px)).
RichRowPos UI_renderRichRow(SDL_Surface* screen, const ListLayout* layout, const char* title,
							const char* second, int y, bool selected);

#endif // UI_LIST_RICH_H
