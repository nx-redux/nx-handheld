// The Carousel and Backdrop styles' view over the current Directory `top`: which row the list shows (a main-menu tab's
// frameless row, a game list's card row or cut-out row) and its geometry, the eased slide to the selection, LEFT/RIGHT
// input, the tile kinds per index, the screen's body fill, the Backdrop picture's owner (carousel_picture.c) and B's
// fade out of a Backdrop game list, the prefetch budget, and the render that hands each frame to the Vertical stack
// (stackview.c) or to the row's own draw. Everything else (A, B, X, Y, L1/R1, MENU, SELECT, START, the F keys) stays
// on GameList_handleInput's own paths, as on Grid.
//
// Items are painted once per size into cached surfaces (a main-menu slot at two fixed sizes, the centre's and a
// neighbour's at rest; a game card or cut-out at its selected size) and blitted: 1:1 at rest, scaled only while an item
// changes size. So no font, logo or shape mask is ever made at a tweened size (the font, MenuArt and mask caches key on
// the size).
//
// GPU sprites (RowView_beginSprites): the Consoles row and the game lists' Carousel and Backdrop rows (both
// orientations) hand those same cached surfaces to the GPU instead of blending them into the screen. Each surface gets
// its texture once (PLAT_textureForSurface, freed with it: freeSurf), the GPU scales it while it changes size (linear)
// and fades it (a card's last-step fade is the black ground over it, or its alpha over the picture), and the caption is
// a sprite too. The Backdrop picture's layers are textures under the screen (PLAT_spriteAddUnder), seen through its
// transparent body, and B's fade out is a black sprite over everything. So a frame in steady motion draws nothing into
// the screen's body, and the host uploads only the bars' rows (nextui.c). Under a context menu (it draws over the body
// on the screen) a frame is drawn the software way.
//
// Its parts, shared through rowview_internal.h: the blit and sprite primitives and this frame's sprite flags
// are rowview_draw.c's, the item cache and the placeholder case rowview_items.c's, the main-menu rows rowview_menu.c's,
// a game list's card row and caption rowview_cards.c's, its cut-out row rowview_cuts.c's.

#include "ui_contextmenu.h"
#include "rowview.h"
#include "rowview_internal.h"
#include "stackview.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_ease.h"
#include "ui_message.h"

#include "carousel_draw.h"
#include "carousel_picture.h"
#include "carousel_place.h"
#include "gamelist.h"
#include "home.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "controller_art_model.h"
#include "menu_transition.h"
#include "menutabs.h"
#include "row_model.h"
#include "shortcuts.h"
#include "tiles.h"
#include "types.h"
#include "ui_fade.h"
#include "ui_layout_profile.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// The row's position (items): eases from pos_from to pos_to.
static float pos_from = 0, pos_to = 0;
static Tween slide_tw;
static bool slide_retargeted = false; // the slide began while another ran (a held D-pad's repeats)
// What the position belongs to: a change of any snaps it (keyed on `top` and the tab generation, not on the list).
static unsigned seen_top = 0; // the Directory serial (0 = none)
static unsigned seen_gen = 0;
static int seen_n = -1, seen_screen_w = 0, seen_scale = 0, seen_kind = -1;

// Tile kinds per index of the current list, worked out on first sight (a folder game stats the disk).
static signed char* kinds = NULL;
static int kinds_cap = 0;
static unsigned kinds_top = 0;
static unsigned kinds_gen = 0;
static int kinds_n = -1;

// The Backdrop picture (carousel_picture.c), the game list's while it draws one: the list it was last on screen for
// (the Directory serial), whether it showed, and whether the last frame's still crossfades or settles.
static unsigned pic_top = 0;
static bool pic_mine = false; // this view set the picture's owner (another Carousel may own it otherwise)
static bool pic_on = false;
static bool pic_busy = false;
static bool game_frame_sprites = false; // this frame's game row draws as sprites (RowView_render, for RowView_renderExit)
// B out of a Backdrop game list: the outgoing screen fades to black before the list closes (menu_transition.h).
static MenuTransitionExit exit_fade;
static unsigned exit_top = 0; // the list it belongs to (the Directory serial)

// Prefetch (RowView_prefetchStep) works for the last frame's row: its geometry and selection, armed by each render and
// disarmed once everything ahead is built (or the row stops drawing). It runs between frames, never forcing one.
static struct {
	bool armed;
	RowGeo g;
	int n, sel;
} pf;

///////////////////////////////////////
// Timing

static float currentPos(void) {
	if (!slide_tw.active)
		return pos_to;
	return pos_from + (pos_to - pos_from) * UI_easeStandard(tweenProgress(&slide_tw, CAR_SLIDE_MS));
}

///////////////////////////////////////
// Units

int dpToPx(float dp) {
	return (int)floorf(dp * pxPerDp() + 0.5f);
}

int textW(TTF_Font* f, const char* t) {
	int w = 0;
	if (f && t && t[0])
		GFX_measureText(f, t, &w, NULL);
	return w;
}

///////////////////////////////////////
// What the row shows

// Whether the list on screen is the Tools listing, once per list (a string test on its path, asked several times a
// frame).
static bool toolsListing(void) {
	static unsigned tools_top = 0;
	static bool tools_list = false;
	if (top->serial != tools_top) {
		tools_top = top->serial;
		tools_list = Shortcuts_isInToolsFolder(top->path);
	}
	return tools_list;
}

static RowKind currentKind(void) {
	// A main-menu tab is only ever Carousel here (CFG_getMenuStyle reads a stored Backdrop as Carousel; Home draws
	// itself): the frameless row on black, never the card row.
	int tab = GameList_lookTab(); // the root tab, or a hidden tab's list pushed over it
	if (tab >= 0) {
		switch (tab) {
		case MENU_TAB_CONSOLES:
			return ROW_BACKDROP_LOGO;
		case MENU_TAB_COLLECTIONS:
			return ROW_BACKDROP_COLL;
		default:
			return ROW_BACKDROP_TOOL; // Tools
		}
	}
	if (GameList_currentStyle() == MENU_STYLE_CAROUSEL)
		return ROW_CAROUSEL; // a game list's card row
	if (toolsListing())
		return ROW_BACKDROP_TOOL; // the Tools listing
	return ROW_BACKDROP_BOX;	  // a game list
}

bool RowView_toolSlotList(void) {
	return top && GameList_lookTab() < 0 && GameList_currentStyle() == MENU_STYLE_BACKDROP && toolsListing();
}

// A main-menu row's slot: the Tools listing takes the Tools tab's.
CutMenuSlot menuSlot(RowKind kind) {
	if (kind == ROW_BACKDROP_LOGO)
		return CUT_MENU_LOGO;
	return kind == ROW_BACKDROP_COLL ? CUT_MENU_COLLECTION : CUT_MENU_TOOL;
}

// A main-menu row (Consoles, Collections, Tools) or the Tools listing: the frameless row, no caption (each item names
// itself). A game list's cards and cut-outs place themselves (computeCardGeo, computeCutGeo).
static void computeGeo(SDL_Surface* screen, RowKind kind, RowGeo* g) {
	float pd = pxPerDp();
	float sw = screen->w / pd, box = screen->h / pd - 2 * BAR_DP;
	bool small = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).small_screen;
	CutMenuRow r = Cut_menuRow(menuSlot(kind), box, sw, small);
	g->kind = kind;
	g->vertical = false;
	g->sz = r.g;
	g->cx = screen->w / 2;
	g->cy = dpToPx(BAR_DP + r.centre);
	g->full_w = dpToPx(r.g.w);
	g->full_h = dpToPx(r.g.h);
	g->k = r.k;
}

///////////////////////////////////////
// Entries

static void syncKinds(int n) {
	if (top->serial == kinds_top && MenuTabs_generation() == kinds_gen && n == kinds_n)
		return;
	kinds_top = top->serial;
	kinds_gen = MenuTabs_generation();
	kinds_n = n;
	if (n > kinds_cap) {
		signed char* k = realloc(kinds, (size_t)n);
		if (!k) {
			free(kinds);
			kinds = NULL;
			kinds_cap = 0;
			return;
		}
		kinds = k;
		kinds_cap = n;
	}
	if (kinds && n > 0)
		memset(kinds, -1, (size_t)n);
}

TileKind kindFor(int index, Entry* e) {
	if (kinds && index < kinds_cap && kinds[index] >= 0)
		return (TileKind)kinds[index];
	int tab = GameList_lookTab(); // the root tab, or a hidden tab's list pushed over it (-1: a game list)
	bool at_root = tab >= 0;
	TileKind k;
	if ((at_root && tab == MENU_TAB_TOOLS) || e->type == ENTRY_PAK)
		k = TILE_TOOL;
	else if (at_root && tab == MENU_TAB_COLLECTIONS)
		k = TILE_COLLECTION;
	else if (at_root && tab == MENU_TAB_CONSOLES && e->type == ENTRY_DIR)
		k = TILE_LOGO;
	else if (e->type == ENTRY_ROM || (e->type == ENTRY_DIR && GameList_entryIsFolderGame(e)))
		k = TILE_GAME;
	else
		k = TILE_TITLE; // a subfolder: its name
	if (kinds && index < kinds_cap)
		kinds[index] = (signed char)k;
	return k;
}

const char* RowView_padId(Entry* e, TileKind kind) {
	if (kind != TILE_LOGO || !e || !CFG_getMenuControllerArt())
		return NULL;
	const char* slash = strrchr(e->path, '/');
	return Pad_idForFolder(slash ? slash + 1 : e->path);
}

///////////////////////////////////////
// The screen's body

// What the screen's body (between the bars) holds, as a sprite frame left it: transparent (a Backdrop game list: its
// picture under the screen shows through), or plain black (a game list's Carousel, and Consoles). A
// sprite frame draws nothing else there, and the host clears only the bars' rows after one, so the next sprite frame
// needs no fill when the body already holds what it wants. Unknown after any other frame (a software one, the Grid's,
// another screen's): the next sprite frame fills it, and says so (RowView_takeBodyChanged), as the screen texture's
// body must then be uploaded whole once.
typedef enum { BODY_UNKNOWN,
			   BODY_CLEAR,
			   BODY_BLACK } BodyFill;
static BodyFill body_left = BODY_UNKNOWN; // as the last frame left it
static BodyFill body_now = BODY_UNKNOWN;  // as this frame leaves it
static bool body_changed = false;

bool RowView_takeSpritesUsed(void) {
	bool used = sprites_used;
	sprites_used = false;
	body_left = used ? body_now : BODY_UNKNOWN;
	body_now = BODY_UNKNOWN;
	return used;
}

bool RowView_takeBodyChanged(void) {
	bool changed = body_changed;
	body_changed = false;
	return changed;
}

// The body rows (bar to the screen's height less a bar) as `want` for this sprite frame: filled only when they may
// hold something else (another kind of frame left them, or another screen came between).
static void bodyFill(SDL_Surface* screen, BodyFill want, int lastScreen) {
	int bar = barPx();
	if (want != body_left || lastScreen != SCREEN_GAMELIST) {
		Uint32 c = want == BODY_BLACK ? SDL_MapRGBA(screen->format, 0, 0, 0, 255) : 0;
		SDL_FillRect(screen, &(SDL_Rect){0, bar, screen->w, screen->h - 2 * bar}, c);
		body_changed = true;
	}
	body_now = want;
}

///////////////////////////////////////
// The style on screen and the Backdrop picture

bool RowView_active(void) {
	int style = GameList_currentStyle();
	return (style == MENU_STYLE_CAROUSEL || style == MENU_STYLE_BACKDROP) && !Home_active();
}

bool RowView_consoleBackground(void) {
	return RowView_active() && GameList_lookTab() == MENU_TAB_CONSOLES &&
		   CFG_getConsoleArt() == CONSOLE_ART_BACKGROUND;
}

// A game list on screen: one pushed over a tab, or the Games tab's root (a main-menu tab's rows are the others' kinds).
static bool gameListShown(void) {
	return top && stack && (stack->count > 1 || GameList_gamesRoot());
}

// The Backdrop picture is a game list's Carousel's (cards or cut-outs) with Layouts > Backdrop on: a main-menu tab (but
// Games) never has one.
bool pictureRow(void) {
	if (!gameListShown() || !RowView_active() || !CFG_getGameListBackdrop())
		return false;
	RowKind k = currentKind();
	return k == ROW_CAROUSEL || k == ROW_BACKDROP_BOX;
}

bool RowView_gameSprites(void) {
	if (!gameListShown() || !RowView_active() || ContextMenu_isOpen() || top->entries->count <= 0)
		return false;
	RowKind k = currentKind(); // a game list's (a main-menu tab's kinds are the Consoles, Collections and Tools ones)
	return k == ROW_CAROUSEL || k == ROW_BACKDROP_BOX;
}

bool RowView_hasPicture(void) {
	return pictureRow();
}

bool RowView_paintsScreen(void) {
	return pictureRow() && !RowView_gameSprites();
}

bool RowView_renderPicture(SDL_Surface* screen) {
	pic_on = pic_busy = false;
	if (!screen || !pictureRow()) {
		if (pic_mine) // let go of it (another Carousel may set its own)
			CarPicture_set(NULL, 0);
		pic_mine = false;
		return false;
	}
	int n = top->entries->count;
	syncKinds(n);
	const char* want = NULL;
	if (n > 0) {
		int sel = View_selectedIndex(n);
		Entry* e = top->entries->items[sel];
		if (kindFor(sel, e) == TILE_GAME)
			want = e->path;
	}
	// a new list: the picture starts from black (no crossfade from another list's game). Keyed on the Directory alone:
	// only a game list has a picture, and the tab generation moves only at the root (a reload under an open game list
	// keeps the same list, and its picture).
	CarPicture_set(want, top->serial);
	pic_mine = true;
	pic_busy = CarPicture_render(screen, RowView_gameSprites());
	pic_on = CarPicture_shown();
	if (pic_on)
		pic_top = top->serial;
	return pic_on;
}

///////////////////////////////////////
// Leaving a Backdrop game list (B)

bool RowView_beginExit(void) {
	MenuTransition_exitCancel(&exit_fade);
	// a picture on screen now (the last frame's) that is this list's own: with none the screen is already black and
	// the list just closes. A second B mid-fade lands here on the parent before it ever drew: pic_on still tells of
	// the child's picture, so pic_top must match too, or the parent would fade from a black frame (a row flash).
	if (!pictureRow() || !pic_on || pic_top != top->serial)
		return false;
	exit_top = top->serial;
	return MenuTransition_exitBegin(&exit_fade, SDL_GetTicks(), true, animationsOn());
}

bool RowView_exiting(void) {
	// the list went away under the fade (nothing expected: input waits for it): drop it
	if (exit_fade.active && (!pictureRow() || top->serial != exit_top))
		MenuTransition_exitCancel(&exit_fade);
	return exit_fade.active;
}

// a first guess per kind, then what the jobs ahead took (only theirs: a caption made in a frame, under its input and
// render and the art threads' load, runs up to twice as long and would lock prefetch out)
static float job_cost_ms[PF_JOB_COUNT] = {5.0f, 3.0f};

bool RowView_jobFits(Uint32 deadline, PrefetchJob job) {
	return (Sint32)(deadline - SDL_GetTicks()) >= (Sint32)(job_cost_ms[job] + 0.5f);
}

void RowView_jobDone(PrefetchJob job, Uint32 t0) {
	Uint32 d = SDL_GetTicks() - t0;
	if (d >= 1) // built something (a hit costs nothing): a moving average of what they took
		job_cost_ms[job] = 0.75f * job_cost_ms[job] + 0.25f * d;
}

bool RowView_prefetchBlocked(void) {
	return exit_fade.active || (pic_busy && !RowView_gameSprites());
}

bool RowView_exitStep(bool key_pressed) {
	return RowView_exiting() && MenuTransition_exitStep(&exit_fade, SDL_GetTicks(), key_pressed);
}

void RowView_renderExit(SDL_Surface* screen) {
	if (!screen || !RowView_exiting())
		return;
	float d = MenuTransition_exitDarkness(&exit_fade, SDL_GetTicks());
	if (d <= 0.0f)
		return;
	Uint8 a = (Uint8)(d * 255.0f + 0.5f);
	SDL_Texture* black = game_frame_sprites ? blackTexture() : NULL;
	if (black) // sprite mode: black over everything as the last sprite (the screen, its bars included, is under it)
		PLAT_spriteAdd(black, NULL, &(SDL_Rect){0, 0, screen->w, screen->h}, a, NULL);
	else
		UI_dimRect(screen, NULL, a); // one pass, only while the fade runs
}

///////////////////////////////////////
// The frame: render, input, animation and prefetch

// A list, tab, screen size, scale or kind change: start over with the row snapped to the selection.
static bool syncList(SDL_Surface* screen, int n, int lastScreen, RowKind kind) {
	bool changed = top->serial != seen_top || MenuTabs_generation() != seen_gen || n != seen_n ||
				   screen->w != seen_screen_w || (int)FIXED_SCALE != seen_scale || (int)kind != seen_kind ||
				   lastScreen != SCREEN_GAMELIST;
	if (!changed)
		return false;
	seen_top = top->serial;
	seen_gen = MenuTabs_generation();
	seen_n = n;
	seen_screen_w = screen->w;
	seen_scale = (int)FIXED_SCALE;
	seen_kind = (int)kind;
	return true;
}

void RowView_render(SDL_Surface* screen, int lastScreen) {
	pf.armed = false;
	if (!screen || !top)
		return;
	int bar = barPx();
	int body_h = screen->h - 2 * bar;
	RowKind kind = currentKind();
	// A game list's Carousel or Backdrop as GPU sprites (both orientations): the body is only filled when it may hold
	// something else (bodyFill), plain black (and under the hint bar's scrim, every frame: the host clears the bars'
	// rows), or transparent over the Backdrop picture, under the screen. The frameless rows'
	// sprites (Consoles, Collections, Tools: their slots, logos and counts) keep their black fill every frame.
	bool game_sprites = RowView_gameSprites();
	bool slot_sprites =
		(kind == ROW_BACKDROP_LOGO || kind == ROW_BACKDROP_COLL || kind == ROW_BACKDROP_TOOL) && !ContextMenu_isOpen();
	game_frame_sprites = game_sprites;
	if (game_sprites) {
		bool pic = pictureRow();
		bodyFill(screen, pic ? BODY_CLEAR : BODY_BLACK, lastScreen);
		if (!pic)
			SDL_FillRect(screen, &(SDL_Rect){0, screen->h - bar, screen->w, bar},
						 SDL_MapRGBA(screen->format, 0, 0, 0, 255));
	} else if (!pictureRow()) {
		// plain black under the row (and under the hint bar's scrim), or with the Consoles' background the screen
		// left transparent over it (on the background layer); a Backdrop game list's picture is already drawn
		bool clear = kind == ROW_BACKDROP_LOGO && RowView_consoleBackground();
		SDL_FillRect(screen, &(SDL_Rect){0, bar, screen->w, screen->h - bar},
					 clear ? 0 : SDL_MapRGBA(screen->format, 0, 0, 0, 255));
		if (slot_sprites) {
			BodyFill want = clear ? BODY_CLEAR : BODY_BLACK;
			body_changed = body_changed || body_left != want || lastScreen != SCREEN_GAMELIST;
			body_now = want;
		}
	}

	// the Vertical orientation draws its own stack over the same black; the row snaps when it shows again
	if (StackView_active()) {
		seen_top = 0;
		pf.armed = false;
		slide_tw.active = false;
		pos_from = pos_to;
		StackView_render(screen, lastScreen);
		return;
	}
	StackView_forget();

	int n = top->entries->count;
	syncKinds(n);
	bool snap = syncList(screen, n, lastScreen, kind);
	if (n <= 0 || body_h <= 0) {
		slide_tw.active = false;
		pos_from = pos_to = 0;
		UI_renderCenteredMessage(screen, GameList_emptyText());
		return;
	}

	int sel = View_selectedIndex(n);
	// the slide toward the selection, retargeted from where the row is now
	if (snap || !animationsOn()) {
		pos_from = pos_to = (float)sel;
		slide_tw.active = false;
	} else if ((float)sel != pos_to) {
		slide_retargeted = slide_tw.active && tweenProgress(&slide_tw, CAR_SLIDE_MS) < 1.0f;
		pos_from = currentPos();
		pos_to = (float)sel;
		tweenStart(&slide_tw);
	}
	float pos = currentPos();

	RowGeo g;
	if (kind == ROW_CAROUSEL)
		computeCardGeo(screen, &g);
	else if (kind == ROW_BACKDROP_BOX)
		computeCutGeo(screen, &g);
	else
		computeGeo(screen, kind, &g);

	SDL_Rect prev_clip;
	SDL_GetClipRect(screen, &prev_clip);
	// an empty top row (no title, no tabs) and a hidden hint bar stay open: what reaches into them still shows
	int vis_top = MenuTabs_topRowKept() ? bar : 0, vis_bottom = MenuTabs_bottomBar() ? screen->h - bar : screen->h;
	SDL_SetClipRect(screen, &(SDL_Rect){0, vis_top, screen->w, vis_bottom - vis_top});
	int pad_w = 0, pad_h = 0;
	if (kind == ROW_BACKDROP_LOGO) {
		rowPadBox(&g, &pad_w, &pad_h);
		RowView_warmConsoleArt(g.full_w, g.full_h, pad_w, pad_h, sel);
	}

	// Consoles, Collections, Tools and a game list's Carousel and Backdrop: the pictures, captions and counts go to the
	// GPU (RowView_beginSprites), the screen's body stays as bodyFill left it (not under a context menu: it draws over
	// the body on the screen, under the sprites)
	RowView_beginSprites(slot_sprites || game_sprites);
	if (kind == ROW_CAROUSEL)
		drawCards(screen, &g, n, sel, pos, snap);
	else if (kind == ROW_BACKDROP_BOX)
		drawCuts(screen, &g, n, sel, pos, snap);
	else
		drawRow(screen, &g, n, sel, pos, pad_w, pad_h);
	sprite_mode = false;

	SDL_SetClipRect(screen, &prev_clip);

	// what's ahead of this row is built between frames (RowView_prefetchStep), for this geometry and selection
	pf.armed = true;
	pf.g = g;
	pf.n = n;
	pf.sel = sel;
}

bool RowView_handleInput(unsigned long now, bool* dirty) {
	if (StackView_active())
		return StackView_handleInput(dirty); // the Vertical orientation: UP/DOWN step (LEFT/RIGHT: tab on the main menu)
	// UP/DOWN don't move the selection (handled, so the List code below doesn't either): the row is one row
	if (PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN))
		return true;
	int btn, dir;
	if (PAD_justRepeated(BTN_LEFT)) {
		btn = BTN_LEFT;
		dir = -1;
	} else if (PAD_justRepeated(BTN_RIGHT)) {
		btn = BTN_RIGHT;
		dir = 1;
	} else {
		return false;
	}

	int n = top->entries->count;
	int sel = n > 0 ? View_selectedIndex(n) : 0;
	int next = sel + dir;
	if (n > 0 && next >= 0 && next < n) {
		top->selected = next;
		// keep the List window consistent for a later switch back to List: the selection at the top, clamped
		ListWindow_selectAtTop(n, GameList_rowCount(), next, &top->start, &top->end);
		*dirty = true;
	} else if (stack->count == 1 && PAD_justPressed(btn)) {
		// the main menu: past an end, a fresh press switches tab; a held key stops (game lists always stop)
		GameList_switchTab(dir, dirty);
	}
	return true;
}

bool RowView_animating(void) {
	if (!RowView_active()) {
		pf.armed = false;
		slide_tw.active = false;
		pos_from = pos_to;
		StackView_forget();
		return false;
	}
	if (StackView_active()) {
		// the stack's own slide, lit card and prefetch, and a game list's picture: its crossfade and B's fade out (the
		// picture is the row's, whichever orientation draws over it)
		slide_tw.active = false;
		pos_from = pos_to;
		bool b = CarPicture_animating();
		bool s = StackView_animating();
		bool cap = CarDraw_captionOwed(&cap_wait); // the selection's caption being made between frames
		return b || s || cap || art_waiting || RowView_exiting();
	}
	bool a = tweenTick(&slide_tw, CAR_SLIDE_MS);
	bool b = CarPicture_animating();					 // the picture's crossfade or settle, the rows' ground easing
	bool lit = tweenTick(&car_lit.tw, CAR_LIT_MS);		 // a card lighting up and the one it left going out
	bool glide = tweenTick(&car_glide.tw, CAR_GLIDE_MS); // the card row following its caption's new height
	if (a && !slide_tw.active)
		pos_from = pos_to;
	bool cap = CarDraw_captionOwed(&cap_wait); // the selection's caption being made between frames
	return a || b || lit || glide || cap || art_waiting || RowView_exiting();
}

bool RowView_prefetchStep(Uint32 deadline) {
	if (StackView_active())
		return StackView_prefetchStep(deadline); // the Vertical orientation builds its own stack's
	if (!pf.armed)
		return false;
	// the row the geometry was worked out for is gone (a new list, tab, size, scale or kind not drawn yet, or a moved
	// selection): nothing until the next render re-arms it
	if (!RowView_active() || !top || !screen || top->serial != seen_top || MenuTabs_generation() != seen_gen ||
		top->entries->count != pf.n || screen->w != seen_screen_w || (int)FIXED_SCALE != seen_scale ||
		(int)currentKind() != seen_kind || View_selectedIndex(pf.n) != pf.sel) {
		pf.armed = false;
		return false;
	}
	// not while the picture crossfades or fades out (a build would stall its frames), nor through the first part of a
	// single step's slide; past PREFETCH_SLIDE_SHARE, or on a held D-pad (its repeats retarget the slide before it
	// ever gets that far), the target's neighbours are built so the next steps land on cached items
	if (RowView_prefetchBlocked() ||
		(slide_tw.active && !slide_retargeted && tweenProgress(&slide_tw, CAR_SLIDE_MS) < PREFETCH_SLIDE_SHARE))
		return true;
	bool car_row = pf.g.kind == ROW_CAROUSEL || pf.g.kind == ROW_BACKDROP_BOX;
	if (car_row ? prefetchCards(&pf.g, pf.n, pf.sel, deadline) : prefetchItems(&pf.g, pf.n, pf.sel, deadline))
		return true;
	pf.armed = false;
	return false;
}

///////////////////////////////////////
// Shared with the Vertical orientation (rowview_shared.h)

void RowView_syncKinds(int n) {
	syncKinds(n);
}

TileKind RowView_kindFor(int index, Entry* e) {
	return kindFor(index, e);
}

void RowView_quit(void) {
	pf.armed = false;
	free(kinds);
	kinds = NULL;
	kinds_cap = 0;
	kinds_top = 0;
	kinds_n = -1;
	slotDpFree();
	itemsClear();
	mipsClear();
	captionsClear();
	CarPicture_quit();
	pic_mine = pic_on = pic_busy = false;
	pic_top = 0;
	MenuTransition_exitCancel(&exit_fade);
	if (stretch_scratch)
		GFX_freeSurfaceAndTexture(stretch_scratch);
	stretch_scratch = NULL;
	GFX_freeSurfaceAndTexture(black_px);
	black_px = NULL;
	cardOverlaysClear();
	cutFree();
	CarDraw_quit();
	GFX_freeSurfaceAndTexture(ph_shadow);
	ph_shadow = NULL;
	StackView_quit();
	itemCountsClear();
}
