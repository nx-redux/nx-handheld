#ifndef UI_RICHLISTVIEW_H
#define UI_RICHLISTVIEW_H

#include <stdbool.h>
#include "sdl.h"
#include "ui_list.h"
#include "ui_listview.h" // ListViewAction

// The list of thumbnail rows: a capsule with a round thumbnail at its left end and two lines of text (a title, and a
// second line of up to UI_RICHLIST_SPANS coloured spans). The ListView (ui_listview.h) of such rows, with the same
// main-loop contract: HandleInput each frame, dirty while Busy, Render when dirty, TickIdle in the idle branch.

// ---- Thumbnail cache ----

// The decoded thumbnails of a list, one slot per row: a row's is decoded when it is asked for (before it is drawn), the
// others one per idle frame if the app ticks the cache, so opening a long list doesn't wait for all of them. A missing
// picture is looked for once.
typedef struct {
	SDL_Surface** surfs;
	bool* tried;
	int count;
	int next;								  // every row before it was tried
	SDL_Surface* (*load)(void* ctx, int row); // row's picture (UI_circleThumbFromSurface), NULL when it has none
	void* ctx;
} UIThumbCache;

void UI_thumbCacheInit(UIThumbCache* t, int count, SDL_Surface* (*load)(void* ctx, int row), void* ctx);
// Row's picture, decoded now if it wasn't yet. The cache owns it.
SDL_Surface* UI_thumbCacheGet(UIThumbCache* t, int row);
// Decode at most one more. For the idle branch; skip it where decoding rows never scrolled to costs too much.
void UI_thumbCacheTickIdle(UIThumbCache* t);
void UI_thumbCacheFree(UIThumbCache* t);

// ---- List ----

typedef enum {
	UI_RICHLIST_FIT = 0, // 1.5 x pill rows fitted to whole rows, the capsule as wide as its text (UI_renderRichRow)
	UI_RICHLIST_WIDE,	 // 40 (logical) px rows, the capsule across the screen, the title at the list label's size
} UIRichListStyle;

#define UI_RICHLIST_SPANS 6
typedef struct {
	const char* text; // NULL ends the line
	SDL_Color color;  // while the row isn't selected
} UIRichSpan;

// One row, filled by the provider (zeroed before the call). Called for the visible rows, the selected one more than
// once a frame; the strings must stay valid until the next call.
typedef struct {
	const char* title;
	const SDL_Color* title_color; // while the row isn't selected; NULL: the list text colour
	UIRichSpan spans[UI_RICHLIST_SPANS];
	SDL_Surface* thumb; // round, UI_richListViewThumbSize px; NULL: none (see fallback_asset)
} UIRichListRow;

typedef struct {
	// -- config (caller fills) --
	UIRichListStyle style;
	const char* title; // menu bar title; NULL: the caller draws its own
	int count;
	void (*get_row)(void* ctx, int i, UIRichListRow* out);
	void* ctx;
	const void* list_id;		// content identity: a change snaps the glide and drops the marquee
	const char* empty_title;	// for count == 0, with B's label from hint_pairs (BACK without one); NULL: draws none
	const char* empty_subtitle; // optional
	char** hint_pairs;			// UI_renderButtonHintBar pairs, must outlive Render; NULL: the caller draws them
	int fallback_asset;			// drawn in Color 1 on a dark disc for a row without a thumb; 0: nothing
	bool ellipsis;				// text over the row's width ends in "..." instead of being cut
	bool glide;					// the capsule glides to a neighbouring row (a wrap snaps)
	bool marquee;				// the selected row's title scrolls when it is over the row's width
	// -- state (widget-owned; zero-init valid) --
	int selected;
	int scroll; // first visible row
	ListGlide glide_state;
	ScrollTextState marquee_state;
	// -- internal --
	bool input_pending;
	const void* drawn_id;
	int drawn_count;
	int drawn_title_px;
} UIRichListView;

// UP/DOWN move the selection, wrapping. A => ACTIVATED{index}, B => BACK, X/Y => BUTTON{btn,index}. On an empty list the
// buttons still report, with index -1 (A as BUTTON).
ListViewAction UI_richListViewHandleInput(UIRichListView* v);
// Render one frame; the caller clears the screen first. Clamps the selection to count.
void UI_richListViewRender(UIRichListView* v, SDL_Surface* screen);
// Redraw while true: a pending move, a travelling capsule, or a marquee waiting to start.
bool UI_richListViewBusy(UIRichListView* v);
// The marquee's tick, for the idle branch.
void UI_richListViewTickIdle(UIRichListView* v);
// New content: selection and scroll to 0, glide snapped, marquee dropped. Also call it (or ScrollText_clear) when a list
// with a marquee leaves the screen.
void UI_richListViewReset(UIRichListView* v, int count, const void* list_id);
// The thumbnails' diameter in this style (px): what the loader makes them at.
int UI_richListViewThumbSize(UIRichListStyle style, SDL_Surface* screen);

// The rows a page shows in this style.
int UI_richListViewPageRows(UIRichListStyle style, SDL_Surface* screen);

#endif // UI_RICHLISTVIEW_H
