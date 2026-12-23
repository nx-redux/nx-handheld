#ifndef UI_LIST_H
#define UI_LIST_H

#include <stdbool.h>
#include <stdint.h>
#include "sdl.h"
#include "ui_scrolltext.h"

// ---- List Layout ----

// A list is a block of whole rows with a margin strip of equal height (half a row) directly above
// the first row and below the last (a list that scrolls shows scroll fades over its first and last rows,
// UI_renderScrollFades), and the block is centred between the page title's letters (UI_pageTitleBandTop) and the hint
// bar's icons (UI_buttonHintIconTop). The math is the pure UI_listBlock (common/ui_list_layout.h).
typedef struct {
	int list_y;			// Y of the first row
	int list_h;			// Height of the rows (items_per_page * item_h)
	int item_h;			// Height per item
	int items_per_page; // Visible item count
	int max_width;		// Max content width (the pill from UI_listPillX to as far short of the right edge)
	int avail_top;		// band the block is centred in (kept so a caller can re-block, see
	int avail_bottom;	//   UI_listLayoutSetRowHeight)
	int strip;			// height of each margin strip (0: none, an options page)
	bool titled;		// the page has a title (true from UI_calcListLayout*); an untitled options page
						//   (UI_renderSettingsPage) keeps the pill list's top gutter instead of centring
} ListLayout;

// The standard pill list: SCALE1(PILL_SIZE) rows, as many as fit, under a page title and over a hint bar.
// The apps' main lists (a ListView in the large font): their text on this device (ui_text_sizes.h TEXT_MENU_LIST). The
// font is font.large where the sizes match.
TTF_Font* UI_mainListFont(void);

// The arrow art (ASSET_SCROLL_UP / _DOWN at the UI scale), white at UI_SCROLL_ARROW_ALPHA in their pixels' alpha: the
// PIN dialog's digit up/down marks (lists scroll with fades, UI_renderScrollFades).
#define UI_SCROLL_ARROW_ALPHA 115 // 45%
SDL_Surface* UI_scrollArrow(bool up);

ListLayout UI_calcListLayout(SDL_Surface* screen);
// The same in a chosen band: avail_top < 0 is the title's letters, avail_bottom < 0 the hint icons. Rows of
// row_h; rows_wanted > 0 caps the count. For a list under its own header pass the header's bottom
// as avail_top (ListView.list_y_override does): the up strip then sits between the header and the first row.
ListLayout UI_calcListLayoutEx(SDL_Surface* screen, int avail_top, int avail_bottom, int row_h, int rows_wanted);
// Re-block an existing layout's band for another row height (rich rows: SCALE1(PILL_SIZE) * 3 / 2).
void UI_listLayoutSetRowHeight(ListLayout* layout, int row_h, int rows_wanted);

// A list row's text starts at UI_listTextX(), the screen's side margin (nx_edge.h NX_EDGE_DP); its selection pill's
// edge is at UI_listPillX(), 14 dp (SCALE1(BUTTON_PADDING)) left of the text. Every shared renderer below uses them,
// and the default page title x (UI_pageTitleX) is the same text start.
// The pill's end off the screen's sides (px): UI_listPillX, about 6 dp, on both sides.
int UI_listEdgeInset(void);
int UI_listTextX(void);
int UI_listPillX(void);
// The pill edge for a row whose text starts at text_x (14 dp left of it, never off screen).
int UI_listPillXFor(int text_x);

// ---- Pill Rendering (stateless) ----

typedef struct {
	int pill_width;
	int text_x;
	int text_y;
} ListItemPos;

// `truncated` (here and in the UI_render*Pill* helpers below) is the caller's
// buffer of at least UI_LIST_TRUNC_SIZE bytes; the fitted text never exceeds it.
#define UI_LIST_TRUNC_SIZE 256
int UI_calcListPillWidth(TTF_Font* font, const char* text, char* truncated,
						 int max_width, int prefix_width);
void UI_drawListItemBg(SDL_Surface* dst, SDL_Rect* rect, bool selected);
SDL_Color UI_getListTextColor(bool selected);
// The List drawn on the GPU (nextui's game lists): the selection pill (UI_drawListItemBg's) and a row's text
// (UI_renderListItemText's without a marquee, UI_renderListItemTextDimSuffix's) added as sprites over the screen. False
// when one couldn't be (an uncacheable text): the caller draws it the software way.
bool UI_listItemBgSprites(const SDL_Rect* rect, const SDL_Rect* clip);
bool UI_listItemTextSprite(const char* text, TTF_Font* font, int text_x, int text_y, int max_text_width, bool selected);
// The text fits max_text_width as it is (a selected row needs no marquee: it can be a sprite as well).
bool UI_listItemTextFits(const char* text, TTF_Font* font, int max_text_width, bool selected);
bool UI_listItemTextDimSuffixSprite(const char* name, const char* suffix, TTF_Font* font, int text_x, int text_y,
									int max_text_width, bool selected);
// The selected row's marquee title while it holds still (the pre-scroll delay, or a title with nothing to scroll) as a
// sprite: ScrollText_render blits it into the screen, under the sprite pill that would hide it. Call after
// UI_renderListItemText with the same state; shows what that blit shows (the right edge of an overflowing RTL title).
// Returns the sprite's texture, to drop with PLAT_spriteRemove once the GPU scroll takes over between full frames; NULL
// when the state is scrolling (its layer draws the title) or no sprite could be made.
SDL_Texture* UI_listItemMarqueeHoldSprite(const ScrollTextState* state, TTF_Font* font, int text_x, int text_y,
										  bool selected);

#define UI_LIST_NAME_ALPHA 179 // the frame's List: an unselected name at 70%
// The frame's List rows (gamelist.c), from Begin to End: every row's text sprite is clipped to `area` as well (a row
// partly past the body), and a row's text not under the pill (selected false) is drawn at unlit_alpha, as a sprite
// (PLAT_spriteAdd's alpha) or blitted (the surface's alpha mod, put back to 255 after). area NULL: no extra clip.
// Every other list keeps full ink.
void UI_listRowsBegin(const SDL_Rect* area, Uint8 unlit_alpha);
void UI_listRowsEnd(void);

// Render a list item's pill background and calculate text position
// Combines: UI_calcListPillWidth + UI_drawListItemBg + text position calculation
// prefix_width: extra width to account for (e.g., checkbox, indicator)
ListItemPos UI_renderListItemPill(SDL_Surface* screen, ListLayout* layout,
								  TTF_Font* font, const char* text,
								  char* truncated, int y, bool selected,
								  int prefix_width);

void UI_renderListItemText(SDL_Surface* screen, ScrollTextState* scroll_state,
						   const char* text, TTF_Font* font,
						   int text_x, int text_y, int max_text_width,
						   bool selected);

// Like UI_renderListItemText, but for a "unique" duplicate-name label whose
// text is `name` immediately followed by `suffix` (e.g. "Zelda" + " (GBA)").
// The name is drawn in the normal list colour and the suffix in
// COLOR_DARK_TEXT so the disambiguating part reads as secondary. Static (non-marquee) path only: callers use
// UI_renderListItemText with a scroll state for the marquee row.
void UI_renderListItemTextDimSuffix(SDL_Surface* screen,
									const char* name, const char* suffix,
									TTF_Font* font, int text_x, int text_y,
									int max_text_width, bool selected);

// ---- Settings Page Component ----

typedef struct {
	const char* label; // Left-side text
	const char* value; // Right-side text (NULL for none)
	int swatch;		   // Color swatch (-1 for none)
	int cycleable;	   // Show "< >" arrows when selected
	const char* desc;  // Description shown when item is selected
	void (*custom_draw)(SDL_Surface* screen, void* ctx,
						int x, int y, int w, int h, int selected);
	void* custom_draw_ctx;
} UISettingsItem;

// Render a compact settings (options) page. Handles layout calculation, scrolling, item
// rendering, scroll fades, status message, and description text.
// Options pages: rows at 0.75 x the pill list pitch (UI_optionsRowHeight); a titled page is
// top-anchored, its first row UI_optionsTitleGap under the title's letters whether it fits or scrolls, the rows down
// to the hint icons with no strips (a page that scrolls shows scroll fades, its selection a row clear of them); an
// untitled page (layout->titled = false) keeps the pill list's first-row y. Reserves 1.5 rows below the list for the selected
// item's description (two lines). selected -1 draws no selection.
void UI_renderSettingsPage(SDL_Surface* screen, ListLayout* layout,
						   UISettingsItem* items, int count,
						   int selected, int* scroll,
						   const char* status_msg);

// As above, but `desc_rows` sets how many rows are reserved for the
// description area (clamped to at least 1). A page with no per-item
// descriptions passes 1 to fit one more item.
void UI_renderSettingsPageEx(SDL_Surface* screen, ListLayout* layout,
							 UISettingsItem* items, int count,
							 int selected, int* scroll,
							 const char* status_msg, int desc_rows);

// A group label (an options menu's header): the label upper case in font.tiny, the
// list text colour at 50% (white by default), drawn at x, centred in the row_h row at y, cut to max_w; no pill.
void UI_renderGroupLabel(SDL_Surface* dst, const char* label, int x, int y, int row_h, int max_w);
// Its drawn width (upper case, font.tiny), uncut.
int UI_groupLabelWidth(const char* label);

// ---- Scroll Helpers ----

void UI_adjustListScroll(int selected, int* scroll, int items_per_page);
// Scroll fades: black, 20 dp tall, from alpha 0 on the inner side to 230 (90%) at the edge
// on a smoothstep-like curve, over the top (top) and bottom (bottom) of the rect (x, y, w, h); each only while content
// lies beyond that edge. A list that draws them keeps its selection a row clear of them (UI_scrollKeepClear,
// ListNav_windowKeepClear).
void UI_renderScrollFades(SDL_Surface* screen, int x, int y, int w, int h, bool top, bool bottom);
// The fades over a layout's rows (list_y .. list_y + items_per_page * item_h, the screen's width): top when
// scroll > 0, bottom when rows follow.
void UI_renderScrollIndicatorsAt(SDL_Surface* screen, const ListLayout* layout, int scroll,
								 int items_per_page, int total_count);

// ---- Menu Item Pill Rendering ----

// Position information returned by UI_renderMenuItemPill
typedef struct {
	int pill_width; // Width of the rendered pill
	int text_x;		// X position for text (after padding)
	int text_y;		// Y position for text (vertically centered in pill)
	int item_y;		// Y position of this menu item
} MenuItemPos;

// Render a menu item's pill background and calculate text position
// Menu items use PILL_SIZE height. index: menu item index (0-based)
// prefix_width: extra width to account for (e.g., icon)
MenuItemPos UI_renderMenuItemPill(SDL_Surface* screen, ListLayout* layout,
								  const char* text, char* truncated,
								  int index, bool selected, int prefix_width);

// ---- Rounded Rectangle Background ----

// Render a filled rounded rectangle background
// Works at any height (unlike pill asset which requires PILL_SIZE)
void UI_renderRoundedRectBg(SDL_Surface* screen, int x, int y, int w, int h, uint32_t color);

// The list's other parts, one component per file; included here so a list user needs only this header.
#include "ui_list_glide.h"
#include "ui_list_rich.h"

#endif // UI_LIST_H
