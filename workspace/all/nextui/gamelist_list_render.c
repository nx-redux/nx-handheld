// The game list screen drawn: the List's rows, pill, marquee, art, hints and info band, and the frame handed to Home,
// the Grid, the Carousel or the Minimal when one of them is the layout shown.

#include "gamelist_internal.h"

#include "gamelist.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h"
#include "ui_fade.h"
#include "ui_font.h"
#include "ui_message.h"
#include "ui_contextmenu.h"
#include "ui_accent.h"
#include "ui_list.h"
#include "ui_text_sizes.h"
#include "utils.h"

#include "games_sort.h"
#include "gameswitcher.h"
#include "imgloader.h"
#include "collections.h"
#include "gameentry.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "gridview.h"
#include "minview.h"
#include "carousel_picture.h"
#include "rowview.h"
#include "home.h"
#include "infoband.h"
#include "launcher.h"
#include "list_body.h"
#include "list_window.h"
#include "layoutpanel.h"
#include "scroll_fade.h"
#include "menuart.h"
#include "controller_art.h"
#include "controller_art_model.h"
#include "menulogo.h"
#include "menutabs.h"
#include "types.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Selection-pill slide animation: the highlight glides to the selected row
// instead of snapping. list_pill_target tracks the last target y so we only
// (re)start the glide when the selection actually moves (-1 = first render,
// which snaps).
static PillAnimState list_pill_anim = {0};
static int list_pill_target = -1;
// Previous selected index, to detect a wrap (last<->first) so the pill enters
// from the near edge in the travel direction instead of sliding the whole list.
static int list_pill_prev_sel = -1;
// Previous directory, to detect a page/list change (folder enter/exit) so the
// pill snaps to the new list's selection instead of gliding from the stale row.
static unsigned list_pill_prev_top = 0; // the Directory serial (0 = none)
static unsigned list_pill_prev_gen = 0;

// the List's Consoles controller art (or logo) was still on the art loader's thread in the last render
static bool list_art_waiting = false;
// the last render was a List whose rows all went to the GPU: nothing drawn into the screen between the header's fade
// and the hint bar but, at most, the selected row's marquee in list_body_row (h 0: none) (GameList_listBodyClear)
static bool list_body_clear = false;
static SDL_Rect list_body_row;

// True while the selection pill is mid-glide — nextui.c forces a redraw each
// frame until it settles (like GameList_scrollBusy for the marquee).
bool GameList_pillAnimating(void) {
	return UI_pillAnimIsActive(&list_pill_anim);
}

bool GameList_artWaiting(void) {
	return list_art_waiting && !GridView_active() && !RowView_active() && !MinView_active() &&
		   (!Home_active() || Home_isList());
}

// The rows' text: the frame's List names at their per-device size, the Game Switcher's at the UI scale's.
static TTF_Font* listFont(void) {
	if (GameSwitcher_isList())
		return font.large;
	TTF_Font* f = UIFont_getPx((int)TextPx_for(TEXT_LIST_NAME, UIScale_deviceIndex(UI_DEVICE_NAME)), false);
	return f ? f : font.large;
}

// What the info band last put on LAYER_OVERLAY (the band's block), and the layer's serial right after: while neither
// changed, the layer still holds it and nothing is redrawn (a redraw is a texture made and uploaded, a few ms a
// frame). nextui.c leaves the layer to this while a List frame keeps it (GameList_keepsOverlay); anyone else's draw or
// clear changes the serial, and the next frame redraws.
static struct {
	bool valid;
	unsigned serial, band_gen;
	int band_top;
} overlay;

// The Game Switcher's selected game's play time and achievements show in the hint bar's row: Layouts > Button hints
// hidden, its INFO shown, a game with a shown part to show (renderInfoBand draws the line). The bar's scrim goes under
// it only then.
static bool infoLineInBar(void) {
	if (bottomRowShown() || !listInfoShown())
		return false;
	Directory* list = shownList();
	if (!list || list->entries->count <= 0 || list->selected < 0 || list->selected >= list->entries->count)
		return false;
	Entry* entry = list->entries->items[list->selected];
	if (!GameList_selectedIsGame(entry))
		return false;
	GameInfo info;
	return GameInfo_get(entry->path, &info) && GameInfo_forPage(INFO_PAGE_SWITCHER, &info);
}

static void renderInfoBand(void) {
	// Only the Game Switcher's List uses the info band overlay; framed Lists have no info line.
	if (ContextMenu_isOpen() || !GameSwitcher_isList()) {
		overlay.valid = false;
		return;
	}
	Directory* list = shownList();
	int total = list->entries->count;
	InfoBandLayout layout = switcherLayout();
	layout.text_x = GameList_textX(); // the info line's left limit: in line with the rows' text
	// On LAYER_OVERLAY, above the thumbnail layer (which would otherwise cover it on 4:3 screens), kept there while
	// unchanged (overlay above). The band stays reserved even with no text so rows never shift.
	Entry* entry = total > 0 ? list->entries->items[list->selected] : NULL;
	unsigned gen;
	// Play time and achievements show only while button hints are hidden, each part following its INFO toggle.
	if (entry && GameList_selectedIsGame(entry)) {
		GameInfo info;
		InfoSeg segs[GAMEINFO_MAX_SEGS];
		int n = 0;
		InfoPage page = INFO_PAGE_SWITCHER;
		if (!bottomRowShown() && GameInfo_pageShows(page) && GameInfo_get(entry->path, &info) &&
			GameInfo_forPage(page, &info))
			n = GameInfo_segmentsOf(&info, segs);
		// the hint bar's row is empty (only its scrim): the info line moves down into it, centred
		if (n > 0) {
			int bar_top = UI_buttonHintBarTop(screen->h);
			layout.info_top = bar_top + (screen->h - bar_top - layout.text_h) / 2;
		}
		gen = InfoBand_prepare(&layout, segs, n);
	} else {
		gen = InfoBand_prepare(&layout, NULL, 0);
	}

	if (overlay.valid && overlay.serial == PLAT_layerSerial(LAYER_OVERLAY) && overlay.band_gen == gen &&
		overlay.band_top == layout.band_top)
		return; // still on the layer as drawn
	GFX_clearLayers(LAYER_OVERLAY);
	InfoBand_draw(LAYER_OVERLAY);
	overlay.valid = true;
	overlay.serial = PLAT_layerSerial(LAYER_OVERLAY);
	overlay.band_gen = gen;
	overlay.band_top = layout.band_top;
}

bool GameList_listBodyClear(SDL_Rect* row) {
	if (row)
		*row = list_body_row;
	return list_body_clear;
}

bool GameList_keepsOverlay(void) {
	return !ContextMenu_isOpen() && !LayoutPanel_isOpen() && GameSwitcher_isList();
}

// nextui.c's re-add after a slide, outside GameList_render.
void GameList_renderInfoLayer(void) {
	renderInfoBand();
}

// Button hints hidden, on the Game Switcher's List: the hint bar's 90% scrim alone, no hints (a game's info line sits
// in it)
static void renderHintScrim(SDL_Surface* screen) {
	static SDL_Surface* scrim = NULL;
	SDL_Surface* s = UI_getScrimAlpha(&scrim, screen->w, BAR_HEIGHT, UI_MENU_BAR_ALPHA);
	if (s) // black at one alpha: the row darkening, not SDL's per-pixel blend (~2 ms a frame on the Brick)
		UI_blitFade(s, NULL, screen, 0, UI_buttonHintBarTop(screen->h));
}

// The hint bar of a List or Grid screen (main-menu tabs and game lists): one copy of the pairs, the four-pair cap
// and the START drop rule.
static void renderHints(SDL_Surface* screen, IndicatorType show_setting) {
	// Button hints hidden (Layouts > Button hints): no bar at all, a volume or brightness change included
	if (!CFG_getButtonHints())
		return;
	int total = top->entries->count;
	Entry* entry = total > 0 ? top->entries->items[top->selected] : NULL;
	char* right_pairs[16] = {NULL};
	int p = 0;

	// main menu tabs: the Game Switcher first
	if (stack->count == 1 && CFG_getShowRecentHint()) {
		right_pairs[p++] = "SELECT";
		right_pairs[p++] = "RECENT";
	}

	// search hint at root (hint only — START still opens search when the
	// "Show search hint" Appearance setting hides it)
	if (CFG_getShowSearchHint() && !show_setting &&
		stack->count == 1 && total > 0) {
		right_pairs[p++] = "START";
		right_pairs[p++] = "SEARCH";
	}

	// navigation actions
	if (total == 0) {
		if (stack->count > 1) {
			right_pairs[p++] = "B";
			right_pairs[p++] = "BACK";
		}
	} else {
		bool netplay_hint = CFG_getShowNetplayHint() && GameEntry_netplayCapable(entry); // Y still starts netplay when hidden
		if (stack->count > 1) {
			right_pairs[p++] = "B";
			right_pairs[p++] = "BACK";
		}
		if (netplay_hint) {
			right_pairs[p++] = "Y";
			right_pairs[p++] = "NETPLAY";
		}
		if (resume.can_resume) {
			right_pairs[p++] = "X";
			right_pairs[p++] = "RESUME";
		}
		if (Collections_isRow(entry)) { // Rename and Delete
			right_pairs[p++] = "MENU";
			right_pairs[p++] = "OPTIONS";
		}
		right_pairs[p++] = "A";
		right_pairs[p++] = "OPEN";
	}

	// past four (or the screen's width) the bar drops the least needed itself, B BACK first (UI_hintDropRank); over a
	// List its first hint starts in line with the rows' text, over the Grid, Carousel and Minimal on the side margin
	// (a Carousel's ground over its Backdrop picture lighter, so the picture shows through)
	if (right_pairs[0])
		UI_renderButtonHintBarAt(screen, right_pairs, RowView_active() ? CarPicture_rowAlpha() : UI_MENU_BAR_ALPHA,
								 GameList_listShown() ? GameList_textX() : NX_DP(NX_MENU_GUTTER_DP));
}

// A console's logo dimmed on the right behind the rows, centred on them (band_y, band_h): a GPU sprite under the
// screen, decoded on the art loader's thread. True while it is still decoding.
static bool listLogoSprite(SDL_Surface* screen, const char* file, int band_y, int band_h) {
	bool pending = false;
	SDL_Surface* logo = MenuArt_peek(file, screen->w * 40 / 100, band_h * 60 / 100, &pending);
	SDL_Texture* lt = logo ? PLAT_textureForSurface(logo) : NULL;
	if (lt) // white at 16%: the PNG's off-white (0xE0) at 18.4%
		PLAT_spriteAddUnder(lt, NULL,
							&(SDL_Rect){screen->w - SCALE1(23) - logo->w, band_y + (band_h - logo->h) / 2, logo->w,
										logo->h},
							47, NULL);
	return pending;
}

// The tag the ROM index gave the ROM's Roms folder (content_cache.c indexRomDir): its emulator tag, else the folder's
// name.
static void indexFolderTag(const char* path, char* out, size_t size) {
	char emu[MAX_PATH];
	getEmuName(path, emu);
	char* tag = emu;
	trimSortingMeta(&tag);
	snprintf(out, size, "%s", tag);
}

// A List row's name and its console tag (Content_listRowName): the Games tab's and Search's rows are the ROM index's.
static const char* listRowName(const Directory* list, const Entry* entry, char* name, char* unique, char* buf,
							   size_t size, char* tag, size_t tag_size) {
	GameRowsKind kind = GAME_ROWS_OTHER;
	if (list && list->path && exactMatch(list->path, FAUX_GAMES_PATH))
		kind = GAME_ROWS_GAMES;
	else if (list && list->path && exactMatch(list->path, FAUX_SEARCH_PATH))
		kind = GAME_ROWS_SEARCH;
	char folder_tag[MAX_PATH] = "";
	if (kind == GAME_ROWS_SEARCH && !unique)
		indexFolderTag(entry->path, folder_tag, sizeof(folder_tag));
	return Content_listRowName(kind, name, unique, folder_tag, buf, size, tag, tag_size);
}

// Search's console tag: the name's secondary text, a step (0.8) smaller, two of the name's spaces after it; unlit in the
// hint grey, lit the on-accent ink at 55%.
static TTF_Font* searchTagFont(void) {
	float name_px = TextPx_for(TEXT_LIST_NAME, UIScale_deviceIndex(UI_DEVICE_NAME));
	return UIFont_getPx((int)(name_px * 0.8f + 0.5f), false);
}

static int searchTagGap(TTF_Font* name_font) {
	int w = 0;
	TTF_SizeUTF8(name_font, "  ", &w, NULL);
	return w;
}

// The room the tag takes after the name (its gap and its word), 0 with none.
static int searchTagWidth(TTF_Font* name_font, const char* tag) {
	TTF_Font* f = tag && tag[0] ? searchTagFont() : NULL;
	int w = 0;
	if (!f || TTF_SizeUTF8(f, tag, &w, NULL) != 0)
		return 0;
	return searchTagGap(name_font) + w;
}

// The tag after the name ending at x, on the name's baseline; a sprite when the rows are, else into dst (its clip the
// rows' body).
static void drawSearchTag(SDL_Surface* dst, const char* tag, TTF_Font* name_font, int x, int text_y, bool lit,
						  bool sprite, const SDL_Rect* clip) {
	TTF_Font* f = searchTagFont();
	SDL_Surface* s = f ? GFX_getCachedText(f, tag, lit ? UI_onAccent() : COLOR_GRAY) : NULL;
	if (!s)
		return;
	Uint8 alpha = lit ? 140 : 255;
	SDL_Rect r = {x + searchTagGap(name_font), text_y + TTF_FontAscent(name_font) - TTF_FontAscent(f), s->w, s->h};
	SDL_Texture* tex = sprite ? PLAT_textureForSurface(s) : NULL;
	if (tex) {
		PLAT_spriteAdd(tex, NULL, &r, alpha, clip);
		return;
	}
	SDL_SetSurfaceAlphaMod(s, alpha); // the cached surface is shared: put back
	SDL_BlitSurface(s, NULL, dst, &r);
	SDL_SetSurfaceAlphaMod(s, 255);
}

// Each fade is 90% black at the edge, over whatever the body drew (rows, names, the List's picture); with the bottom
// row dropped, the 90% ground lies under the body's end, in the hint bar's rows, and the body itself stays clear.
void GameList_bodyFades(SDL_Surface* screen, int top, int bottom, int fade, bool above, bool below, bool sprites) {
	for (int edge = 0; edge < 2; edge++) {
		bool top_edge = edge == 0;
		if (!(top_edge ? above : below))
			continue;
		// When the top row is dropped (top < BAR_HEIGHT), keep the top fade clear of the status icons on the right.
		int fade_w = (top_edge && top < BAR_HEIGHT) ? MenuTabs_topRowRight(screen->w) : screen->w;
		if (fade_w <= 0)
			continue;
		SDL_Surface* f = UI_smoothFadeSurface(fade_w, fade, 0.9f, top_edge);
		if (!f)
			continue;
		SDL_Rect rect = {0, top_edge ? top : bottom - fade, fade_w, fade};
		SDL_Texture* tex = sprites ? PLAT_textureForSurface(f) : NULL;
		if (tex) {
			PLAT_spriteAdd(tex, NULL, &rect, 255, NULL);
		} else {
			UI_blitFade(f, NULL, screen, rect.x, rect.y);
			list_body_clear = false; // the fade is in the screen's body: it has to go up with it
		}
	}
	if (below && bottom > screen->h - BAR_HEIGHT) // the body reaches into the bottom row's place: the row dropped
		UI_dimRect(screen, &(SDL_Rect){0, bottom, screen->w, screen->h - bottom}, UI_MENU_BAR_ALPHA);
}

// Waking from sleep, the page fades in from black.
static void renderWakeFade(SDL_Surface* screen, int lastScreen, SDL_Surface* blackBG) {
	if (lastScreen == SCREEN_OFF)
		GFX_animateSurfaceOpacity(blackBG, 0, 0, screen->w, screen->h, 255, 0,
								  CFG_getMenuTransitions() ? 200 : 20, LAYER_THUMBNAIL);
}

// One frame of the List: what it shows and where, filled in by the steps below in order.
typedef struct {
	Directory* list;
	int total;
	Entry* entry; // the selected row's, NULL in an empty list
	// Home's List (Layouts > Home layout: List) is this List over Home's own rows: Continue, the pinned games and the
	// shown shelves' games, each game but a pin tagged after its name; its art and hints (its pinned tools on the
	// bottom row) its own
	bool home_list;
	bool sw_list; // the Game Switcher's
	bool at_root; // a main-menu tab's list (tab), else a game list
	MenuTabId tab;
	bool boxed;		  // the art sits in a box on the right
	bool framed;	  // on the frame's body (list_body.h); the Game Switcher's keeps its own geometry
	bool row_sprites; // the rows and the pill are GPU sprites
	ListBody body;
	SDL_Rect area;
	int scroll, first, shown_end; // the px scrolled, the rows shown (first to before shown_end)
	TTF_Font* font;
	int rows_end, status_limit; // the rows' right end, and the top row's status icons' left
	int text_x, pill_x;
	int selected_row; // -1: none (Home's bottom row holds the focus)
	int pill_off;	  // the pill's top in its row
	int pill_y;		  // the pill's row top as it glides, for tinting the row it is over; -1: no pill
	bool pill_animating;
	bool pill_sprite; // the pill went to the GPU (over the screen: it hides what the screen has under it)
	struct {
		bool on;
		char text[sizeof(list_scroll.text)]; // a copy: the row's name may live in the row's own buffer
		int x, y, w;
		bool over;
	} marquee; // the selected row's, drawn after the rows
} ListFrame;

// The background behind the rows and the selected game's art; sets f->boxed.
static void renderListPicture(ListFrame* f, int lastScreen) {
	Entry* entry = f->entry;
	// None (a game list's Layouts > List art, Home's Layouts > Home > List art, or the Consoles tab's Layouts >
	// Consoles background): a plain list on black, no game art, controller or background picture
	bool plain = f->at_root ? (f->tab == MENU_TAB_CONSOLES && CFG_getConsoleArt() == CONSOLE_ART_NONE) ||
								  (f->tab == MENU_TAB_HOME && CFG_getHomeListArt() == GAME_LIST_ART_NONE)
							: CFG_getGameListArt() == GAME_LIST_ART_NONE;
	// Home holds games; Consoles, Collections and Tools draw no game art (only a user's own
	// .media background, below; plain lists for Collections and Tools)
	bool game_art = (!f->at_root || f->tab == MENU_TAB_HOME) && !plain;
	// A boxed List art (Mix, box art, Wheel) sits on black, its picture at full strength: no bg.png around it, for
	// every game while the setting holds (one falling back to its screenshot too), so the page never flips between
	// black and a background from one game to the next; on Home's List and a list of games only (a folder of folders
	// or a game's discs never show a box). The Game Switcher's List shows the resume frame, never a box.
	f->boxed = game_art && !f->sw_list && listArtBoxed(f->home_list ? CFG_getHomeListArt() : CFG_getGameListArt()) &&
			   (f->home_list || listHoldsGames(f->list));

	// load folder background. Every main-menu tab shows the global bg.png (no
	// entry): pinned shortcuts and tools would otherwise clear it or show a
	// tool's own background. Game lists keep the per-entry background. The
	// Consoles and Collections tabs show the selected row's own .media
	// background instead when the card has one (tabBackground).
	if (plain || f->boxed)
		clearBackground();
	else
		resolveAndLoadBackground(f->at_root ? NULL : entry, f->at_root ? tabBackground(f->tab, entry) : NULL);

	// load game thumbnails
	if (!game_art) {
		// Clear the art the way a game without any does: an empty path loads
		// nothing, so the loader drops thumbbmp and the thumbnail layer (or the
		// background style's art) empties once the miss comes back. Once per
		// switch to a tab without art (or return from another screen, which may
		// have loaded art), not every frame: each clear re-uploads the layer.
		if (!list_art_cleared || lastScreen != SCREEN_GAMELIST) {
			startLoadThumb("", THUMB_COMPOSE_BG);
			list_art_cleared = true;
		}
	} else if (f->total > 0) {
		list_art_cleared = false;
		// The game's screenshot as the background art behind the list, or with Layouts > List art =
		// Mix, 3D box art, 2D box art or Wheel and that picture on the card, it fitted into a hard-edged box on the right; or
		// nothing. The screenshot paints behind the rows, so the title runs the full screen width (matching an
		// art-less row) and a long title may reach over the image's bright side; the box is solid, so the titles
		// stop short of it.
		// Home's List by its own List art: a box as above, else Continue's resume frame first, a game without a
		// screenshot its abstract picture, none while the bottom row's tools hold the focus
		char thumbpath[1024];
		bool fit = false;
		if (f->home_list)
			fit = Home_listArtPath(thumbpath, MAX_PATH); // a key too long for the loader's MAX_PATH falls back
		else if (f->sw_list)
			GameSwitcher_listArtPath(thumbpath, MAX_PATH); // the resume frame, as Home's List's Continue
		else											   // else the screenshot: scraped, else the root .media picture
			fit = listArtFor(f->list, entry, thumbpath, sizeof(thumbpath));
		startLoadThumb(thumbpath, fit ? THUMB_COMPOSE_FIT : THUMB_COMPOSE_BG);
	}
}

// Where the rows go: their ends, their body and the scroll.
static void layoutListRows(SDL_Surface* screen, ListFrame* f) {
	// The rows' pills end a highlight's room past the side margin, their names on it; with a boxed List art 8 dp short
	// of the box instead, whether or not this game has the picture (a screenshot falling back), so the names never
	// jump between games.
	f->rows_end = screen->w - UI_listEdgeInset();
	if (f->boxed)
		f->rows_end = thumbFitRect().x - NX_DP(8);

	f->body = shownBody();
	f->area = (SDL_Rect){0, f->body.top, screen->w, f->body.view};
	// The scroll (px) and the rows it shows, whatever set the window: the frame's List follows the selection a row
	// clear of an edge with more past it, in px (a partly shown row at an end); the Game Switcher's in whole rows, a
	// row clear of its own fades. Row i's top: body.top + i * pitch - scroll.
	if (f->total > 0 && f->framed) {
		ListBody_follow(&f->body, f->total, f->list->selected, &f->list->scroll, &f->list->start, &f->list->end);
		f->scroll = f->list->scroll;
		ListBody_shown(&f->body, f->total, f->scroll, &f->first, &f->shown_end);
	} else if (f->total > 0) {
		ListWindow_keepMargin(f->total, LIST_FADE_MARGIN, f->list->selected, &f->list->start, &f->list->end);
		f->scroll = f->list->start * f->body.pitch;
		f->first = f->list->start;
		f->shown_end = f->list->end;
	}
	f->font = listFont();
}

// Consoles tab: the selected console's controller (Layouts > Consoles background), else its logo, dimmed, on the
// right behind the rows (the page background, cropped only by the screen edges). Background or None, the right side stays empty for every console.
static void renderConsoleArt(SDL_Surface* screen, const ListFrame* f) {
	Entry* entry = f->entry;
	if (f->total > 0 && f->at_root && f->tab == MENU_TAB_CONSOLES && CFG_getMenuControllerArt()) {
		const char* slash = strrchr(entry->path, '/');
		const char* folder = slash ? slash + 1 : entry->path;
		const char* pad_id = Pad_idForFolder(folder);
		char logo[MAX_PATH];
		const char* logo_file = MenuLogo_fileFor(entry->path, logo, sizeof(logo));
		// Both are GPU sprites under the screen (PLAT_spriteAddUnder), seen through its clear body under the rows and
		// dimmed by the hint bar's scrim where they reach into it, and both decode on the art loader's thread: a step
		// never waits on a PNG, and a pad still decoding draws nothing (not the logo) until it lands
		// (GameList_artWaiting keeps the redraws coming; GameList_prefetchIdle asks for the neighbours' ahead).
		int pad_x, pad_y;
		SDL_Surface* pad = pad_id ? ControllerArt_list(pad_id, screen->w, screen->h, &pad_x, &pad_y) : NULL;
		bool pad_pending = pad_id && ControllerArt_listPending();
		list_art_waiting = pad_pending;
		SDL_Texture* tex = pad ? PLAT_textureForSurface(pad) : NULL;
		if (tex) // baked at its 35%, placed and rotated for this screen
			PLAT_spriteAddUnder(tex, NULL, &(SDL_Rect){pad_x, pad_y, pad->w, pad->h}, 255, NULL);
		else if (!pad_pending && logo_file)
			list_art_waiting = listLogoSprite(screen, logo_file, f->body.top, f->body.view);
	} else {
		list_art_waiting = false;
	}
}

static void renderListHints(SDL_Surface* screen, const ListFrame* f, IndicatorType show_setting) {
	if (f->sw_list && CFG_getButtonHints())
		GameSwitcher_renderListHints(screen); // the switcher's own (B BACK, Y REMOVE, A RESUME), as on Full screen
	else if (f->sw_list && infoLineInBar())
		renderHintScrim(screen); // a game's info line sits in the bar's row
	else if (f->home_list && Home_bottomRow())
		Home_renderListHints(screen); // Home's own row (its tools, A RESUME / PLAY / the tool's name), as its Grid's
	else if (CFG_getButtonHints())
		renderHints(screen, show_setting);
}

// Glide the selection pill to the selected row. Drawn apart from the
// rows, so it can sit between two of them mid-slide; renderListRow
// then draws text only (no per-row pill background).
static void renderListPill(SDL_Surface* screen, ListFrame* f) {
	Entry* sel = f->list->entries->items[f->list->selected];
	char* sel_name = sel->name;
	char* sel_unique = sel->unique;
	trimSortingMeta(&sel_name);
	if (sel_unique)
		trimSortingMeta(&sel_unique);
	char sel_buf[sizeof(list_scroll.text)], sel_tag[64];
	const char* sel_text =
		listRowName(f->list, sel, sel_name, sel_unique, sel_buf, sizeof(sel_buf), sel_tag, sizeof(sel_tag));
	int target_y = f->body.top + f->selected_row * f->body.pitch - f->scroll;
	int sel_end = (f->framed && target_y + f->pill_off < BAR_HEIGHT && f->status_limit < f->rows_end) ? f->status_limit : f->rows_end;
	int sel_avail = MAX(0, sel_end - f->pill_x);
	char sel_trunc[256];
	int sel_pill_w =
		UI_calcListPillWidth(f->font, sel_text, sel_trunc, sel_avail,
							 f->home_list ? Home_listTagWidth(f->list->selected)
										  : searchTagWidth(f->font, sel_tag)); // the pill wraps name and tag
	// A page/list change (folder enter/exit, a tab switch: the `top` Directory's serial
	// changes) snaps the pill to the new selection instead of gliding in
	// from the previous list's row, which would briefly flash the old position.
	// Keyed on the serial, not the pointer: a freed Directory's address is often reused.
	bool list_changed = f->list->serial != list_pill_prev_top ||
						MenuTabs_generation() != list_pill_prev_gen;
	list_pill_prev_top = f->list->serial;
	list_pill_prev_gen = MenuTabs_generation();
	// On a wrap (last<->first), enter from the near edge in the direction of
	// travel instead of sliding the whole list: forward wrap (last->first)
	// drops in from just above the first row; backward wrap (first->last)
	// rises up from just below the last row. Done by seeding the glide's
	// start position (current_y) one row off the target edge.
	int cur_sel = f->list->selected;
	bool wrap_fwd = !list_changed && list_pill_prev_sel == f->total - 1 && cur_sel == 0 && f->total > 1;
	bool wrap_bwd = !list_changed && list_pill_prev_sel == 0 && cur_sel == f->total - 1 && f->total > 1;
	list_pill_prev_sel = cur_sel;
	if (target_y != list_pill_target || list_changed) {
		bool animate = list_pill_target >= 0 && !ContextMenu_isOpen() && !list_changed;
		if (wrap_fwd)
			list_pill_anim.current_y = target_y - f->body.pitch;
		else if (wrap_bwd)
			list_pill_anim.current_y = target_y + f->body.pitch;
		UI_pillAnimSetTarget(&list_pill_anim, target_y, sel_pill_w, animate);
		list_pill_target = target_y;
	}
	f->pill_y = UI_pillAnimTick(&list_pill_anim);
	f->pill_animating = UI_pillAnimIsActive(&list_pill_anim);
	if (!f->pill_animating) {
		// Width changes outside a glide (e.g. a thumbnail arriving
		// re-truncates the selected title) snap directly — only
		// selection moves are animated.
		list_pill_anim.current_w = sel_pill_w;
		list_pill_anim.target_w = sel_pill_w;
	}
	// Clipped to the rows: a wrap glide seeds the pill one row beyond the list's edge, and unclipped it would
	// slide over the top row, the bottom one or a short list's empty space under its last row; clipped, the
	// incoming pill shows only through the first or last row.
	int below = f->body.pill_h + f->pill_off - f->body.pitch; // the overhang under the last row, when the pill is taller
	// the last row shown: the frame's in px, the Game Switcher's last whole row
	int rows_h = f->framed ? f->total * f->body.pitch - f->scroll : (f->list->end - f->list->start) * f->body.pitch;
	int rows_bottom = f->body.top + rows_h + (below > 0 ? below : 0);
	SDL_Rect pill_clip = f->area;
	if (rows_bottom < f->body.bottom)
		pill_clip.h = rows_bottom - f->body.top;
	SDL_Rect prev_clip;
	SDL_GetClipRect(screen, &prev_clip);
	SDL_SetClipRect(screen, &pill_clip);
	int pill_w = list_pill_anim.current_w;
	if (f->framed && f->pill_y + f->pill_off < BAR_HEIGHT && f->pill_x + pill_w > f->status_limit)
		pill_w = MAX(0, f->status_limit - f->pill_x);
	SDL_Rect pill = {f->pill_x, f->pill_y + f->pill_off, pill_w, f->body.pill_h};
	f->pill_sprite = f->row_sprites && UI_listItemBgSprites(&pill, &pill_clip);
	if (!f->pill_sprite) {
		UI_drawListItemBg(screen, &pill, true);
		list_body_clear = false;
	}
	SDL_SetClipRect(screen, &prev_clip);
}

// Row i's text and tag. The selected one's marquee is only noted in f->marquee when the rows are sprites.
static void renderListRow(SDL_Surface* screen, ListFrame* f, int i) {
	Entry* entry = f->list->entries->items[i];
	char* entry_name = entry->name;
	char* entry_unique = entry->unique;
	bool row_is_selected = (i == f->selected_row);

	int y = f->body.top + i * f->body.pitch - f->scroll;
	int row_end = (f->framed && y + f->pill_off < BAR_HEIGHT && f->status_limit < f->rows_end) ? f->status_limit : f->rows_end;
	int available_width = MAX(0, row_end - f->pill_x); // the pill's room, its text 14 dp in at each end

	// Prepare display text: prefer unique name, fall back to entry name
	trimSortingMeta(&entry_name);
	if (entry_unique)
		trimSortingMeta(&entry_unique);
	char name_buf[sizeof(list_scroll.text)], row_tag[64];
	const char* display_text =
		listRowName(f->list, entry, entry_name, entry_unique, name_buf, sizeof(name_buf), row_tag, sizeof(row_tag));

	char truncated[256];
	ListLayout item_layout = {
		.item_h = f->body.pitch,
		.max_width = available_width,
	};
	// selected=false: the selection background is the moving pill
	// (renderListPill), not a per-row static pill.
	// Home's List: a row's reason tag after its name, Search's the console's; the name's room short of it
	// (it ellipsizes first)
	int row_tag_w = f->home_list ? Home_listTagWidth(i) : searchTagWidth(f->font, row_tag);
	ListItemPos pos = UI_renderListItemPill(
		screen, &item_layout, f->font,
		display_text, truncated, y, false, row_tag_w);
	pos.text_x = f->text_x; // the frame's own text start (GameList_textX)
	int text_width = pos.pill_width - SCALE1(BUTTON_PADDING * 2) - row_tag_w;
	// Gated off below, the marquee doesn't resync: after a context action that changes the selection
	// (Delete, Pin, Refresh games) its state would still name the old title at the old row, and the guard
	// frames after the menu closes would animate that over the list. Cleared, not reset: ScrollText_reset
	// leaves needsRender() true with the old last_x/last_y/last_font.
	if (row_is_selected && ContextMenu_isOpen() &&
		strcmp(list_scroll.text, display_text) != 0)
		ScrollText_clear(&list_scroll);
	// Freeze the marquee while the context menu is up: its GPU path
	// presents the screen itself (ScrollText_render ->
	// GFX_scrollTextTexture -> PLAT_GPU_Flip), so it would show one
	// full vsync frame *after* nextui.c cleared LAYER_OVERLAY but
	// *before* ContextMenu_render — the undimmed, menu-less list =
	// a full-screen flash on every keypress. Passing NULL takes the
	// static/truncated path (no present), which is also the correct
	// modal behaviour.
	//
	// Tint the row the pill is physically over, so the selected colour
	// (picked to sit on the pill) swaps in lockstep with the glide: the
	// old row stays lit until the pill leaves it and the new row lights
	// the moment the pill arrives, rather than the colour flipping only
	// when the animation ends. "Over" = the pill covers a majority of
	// the row, which also guarantees the colour never shows on bare
	// background. The marquee still waits until the pill has fully
	// settled on the actual selection (and the context menu is closed).
	bool pill_over = f->pill_y >= 0 &&
					 abs(f->pill_y - y) * 2 < f->body.pitch;
	bool use_marquee = row_is_selected && !f->pill_animating &&
					   !ContextMenu_isOpen();
	// a selected title that fits has nothing to scroll: a sprite like the rest (its marquee state
	// dropped, so the idle tick has nothing stale to draw)
	if (use_marquee && f->row_sprites && !entry_unique &&
		UI_listItemTextFits(display_text, f->font, text_width, pill_over)) {
		use_marquee = false;
		if (list_scroll.text[0])
			ScrollText_clear(&list_scroll);
	}
	// A row that doesn't scroll shows its name ellipsized to its room (the tag's kept: the name gives way
	// first); the scrolling one its whole name, its strip kept inside the pill (shorter than the line).
	const char* shown_text = use_marquee ? display_text : truncated;
	if (use_marquee)
		list_scroll.clip = (SDL_Rect){0, y + f->pill_off, screen->w, f->body.pill_h};
	// the tag tints with the row (pill_over): drawn with it, a sprite when the rows are; after the name as
	// drawn, or the room's end while it scrolls
	if (row_tag_w > 0) {
		int name_w = 0;
		TTF_SizeUTF8(f->font, shown_text, &name_w, NULL);
		if (name_w > text_width)
			name_w = text_width;
		if (f->home_list)
			Home_listDrawTag(screen, i, pos.text_x + name_w, pos.text_y, TTF_FontHeight(f->font),
							 pill_over, f->row_sprites, &f->area);
		else
			drawSearchTag(screen, row_tag, f->font, pos.text_x + name_w, pos.text_y, pill_over,
						  f->row_sprites, &f->area);
	}
	if (entry_unique && !use_marquee &&
		strncmp(entry_unique, entry_name, strlen(entry_name)) == 0) {
		// Duplicate-name row: name in the list colour, disambiguating
		// suffix ("(EMU)" or the filename remainder) dimmed. The marquee row stays single-colour: the
		// scroll texture is one surface. Ellipsized (the same text, its
		// end swapped for "..."): cut in the suffix, the dots end the dim
		// part; cut in the name, the name alone with its dots.
		size_t name_len = strlen(entry_name);
		bool name_whole = strncmp(truncated, entry_name, name_len) == 0;
		const char* dim_name = name_whole ? entry_name : truncated;
		const char* dim_suffix = name_whole ? truncated + name_len : "";
		if (!f->row_sprites ||
			!UI_listItemTextDimSuffixSprite(dim_name, dim_suffix, f->font, pos.text_x, pos.text_y,
											text_width, pill_over)) {
			list_body_clear = false; // this row is in the screen
			UI_renderListItemTextDimSuffix(screen, dim_name, dim_suffix, f->font, pos.text_x,
										   pos.text_y, text_width, pill_over);
		}
	} else if (use_marquee || !f->row_sprites ||
			   !UI_listItemTextSprite(shown_text, f->font, pos.text_x, pos.text_y, text_width,
									  pill_over)) {
		// this row is in the screen: the selected one's marquee is the one row the body may hold
		if (use_marquee && f->row_sprites) {
			list_body_row = (SDL_Rect){0, pos.text_y, screen->w, TTF_FontHeight(f->font)};
			f->marquee.on = true, f->marquee.x = pos.text_x;
			snprintf(f->marquee.text, sizeof(f->marquee.text), "%s", display_text);
			f->marquee.y = pos.text_y, f->marquee.w = text_width, f->marquee.over = pill_over;
		} else {
			list_body_clear = false;
			UI_renderListItemText(screen,
								  use_marquee ? &list_scroll : NULL,
								  shown_text, f->font,
								  pos.text_x, pos.text_y, text_width, pill_over);
		}
	}
}

static void renderListRows(SDL_Surface* screen, ListFrame* f) {
	// Home's bottom row holding the focus: no row is selected meanwhile (no pill, no lit text, no marquee)
	bool no_sel = f->home_list && Home_barFocused();
	f->selected_row = no_sel ? -1 : f->list->selected;
	// Row text start (GameList_textX): the text on the side margin, the pill's edge its 14 dp
	// (SCALE1(BUTTON_PADDING)) outside it.
	f->text_x = GameList_textX();
	f->pill_x = UI_listPillXFor(f->text_x);

	// the pill centred on the row like the row's text: the frame's split down, the Game Switcher's rounded (its
	// pill may overhang its row by a px or two)
	f->pill_off = f->framed ? (f->body.pitch - f->body.pill_h) / 2 : (int)floorf((f->body.pitch - f->body.pill_h) / 2.0f + 0.5f);
	// the Game Switcher's pill and rows fade at an edge with more rows past it (ended before the marquee: its GPU
	// scroll presents a frame itself)
	if (!f->framed)
		ScrollFade_begin(screen, &(ScrollFade){f->body.top, f->body.fade, f->body.top + f->body.rows * f->body.pitch, f->body.fade,
											   true, f->row_sprites});
	f->pill_y = -1;
	if (no_sel) {
		list_pill_target = -1; // back on a row, the pill snaps there instead of gliding in from where it was
		ScrollText_clear(&list_scroll);
	}
	f->status_limit = MenuTabs_topRowRight(screen->w);
	if (!no_sel)
		renderListPill(screen, f);

	// the frame's rows: clipped to the body (a row partly past it), the names not under the pill at 70%
	SDL_Rect prev_rows_clip = {0, 0, 0, 0};
	if (f->framed) {
		UI_listRowsBegin(&f->area, UI_LIST_NAME_ALPHA);
		if (!f->row_sprites) {
			SDL_GetClipRect(screen, &prev_rows_clip);
			SDL_SetClipRect(screen, &f->area);
		}
	}
	for (int i = f->first; i < f->shown_end; i++)
		renderListRow(screen, f, i);
	if (f->framed) {
		if (!f->row_sprites)
			SDL_SetClipRect(screen, &prev_rows_clip);
		GameList_bodyFades(screen, f->body.top, f->body.bottom, f->body.fade, f->scroll > 0, ListBody_moreBelow(&f->body, f->total, f->scroll),
						   f->row_sprites);
	} else {
		ScrollFade_end(screen, f->list->start > 0, f->list->end < f->total);
	}
	// the selected row's marquee, drawn after the others when the rows are sprites: its GPU scroll presents a frame
	// itself (ScrollText -> PLAT_GPU_Flip), and by then every row's sprite must be in (no rows missing below it)
	if (f->marquee.on) {
		list_scroll_font_px = UIFont_pxFor(f->font);
		list_scroll_font_bold = false;
		UI_renderListItemText(screen, &list_scroll, f->marquee.text, f->font, f->marquee.x, f->marquee.y, f->marquee.w,
							  f->marquee.over);
		// held still (the pre-scroll delay, or nothing to scroll), the title it blitted into the screen sits under
		// the sprite pill: the same title as a sprite over it. Scrolling, the scroll layer (over the sprites) has it.
		// (A row clipped away entirely leaves the state as it was.)
		if (f->pill_sprite && strcmp(list_scroll.text, f->marquee.text) == 0)
			list_hold_tex =
				UI_listItemMarqueeHoldSprite(&list_scroll, f->font, f->marquee.x, f->marquee.y, f->marquee.over);
	}
	if (f->framed)
		UI_listRowsEnd();
}

static void renderFrame(SDL_Surface* screen, int lastScreen, IndicatorType show_setting, SDL_Surface* blackBG) {
	list_body_clear = false; // only a List render with all its rows on the GPU sets it
	list_body_row = (SDL_Rect){0, 0, 0, 0};
	list_hold_tex = NULL; // the frame's sprites start over (nextui.c's PLAT_spritesClear)
	if (Home_active() && !Home_isList()) {
		if (CFG_getHomeStyle() != HOME_STYLE_MINIMAL)
			ScrollText_clear(&list_scroll);
		// the global bg.png, as on every main-menu tab, and no thumbnail (Home draws its own pictures)
		resolveAndLoadBackground(NULL, NULL);
		if (!list_art_cleared || lastScreen != SCREEN_GAMELIST) {
			startLoadThumb("", THUMB_COMPOSE_BG);
			list_art_cleared = true;
		}
		Home_render(screen, lastScreen);
		renderWakeFade(screen, lastScreen, blackBG);
		return;
	}

	bool grid = GridView_active(), minimal = MinView_active();
	if (grid || minimal || RowView_active()) {
		clearArtForGrid(screen, lastScreen);
		if (grid)
			GridView_render(screen, lastScreen);
		else if (minimal)
			MinView_render(screen, lastScreen);
		else
			RowView_render(screen, lastScreen);
		renderHints(screen, show_setting); // over the black body (or the picture), as on List
		renderWakeFade(screen, lastScreen, blackBG);
		return;
	}

	ListFrame f = {.list = shownList(), .home_list = Home_isList(), .sw_list = GameSwitcher_isList()};
	f.framed = !f.sw_list;
	f.total = f.list->entries->count;
	f.entry = f.total > 0 ? f.list->entries->items[f.list->selected] : NULL;
	// the root tab, or a hidden tab's list pushed over it (its own tab's backgrounds and art); the Game Switcher's List
	// is a game list's
	int look = f.sw_list ? -1 : GameList_lookTab();
	f.at_root = look >= 0;
	f.tab = f.at_root ? (MenuTabId)look : MenuTabs_current();
	// a Minimal page's marquee left over (its name's place and font): the List's own starts over
	if (list_scroll.clear_ground)
		ScrollText_clear(&list_scroll);

	renderListPicture(&f, lastScreen);
	layoutListRows(screen, &f);
	renderConsoleArt(screen, &f);
	// after the controller art: its bottom reaches into the hint bar, so the bar's 90% scrim dims it there
	renderListHints(screen, &f, show_setting);

	// The rows and the selection pill go to the GPU as sprites over the screen (their text from the text cache's
	// surfaces, the pill from a tinted atlas), so a glide that only moves the pill leaves the screen as it was and
	// little is uploaded. Not under a context menu (it draws over the screen, under the sprites); the selected row's
	// marquee stays in the screen (its own layer).
	f.row_sprites = !ContextMenu_isOpen();
	list_body_clear = f.row_sprites;

	// The info band (a GPU layer), drawn even for an empty list. Drawn before the rows: the marquee below
	// may present mid-render, and the band must already be back on its layer by then (no blink).
	renderInfoBand();
	if (f.total > 0) {
		renderListRows(screen, &f);
	} else {
		ScrollText_clear(&list_scroll);
		UI_renderCenteredMessage(screen, GameList_emptyText());
		list_body_clear = false;
	}
	renderWakeFade(screen, lastScreen, blackBG); // an empty list too, as Home, the Grid and the rows do
}

// Home's List is read once at the frame's start and walked in its row loop: Home is held as built in between (the
// shelves' worker may publish at any moment, and a rebuild would free the rows' entries under the loop).
void GameList_render(SDL_Surface* screen, int lastScreen, IndicatorType show_setting, SDL_Surface* blackBG) {
	Home_frameHold(true);
	renderFrame(screen, lastScreen, show_setting, blackBG);
	Home_frameHold(false);
}
