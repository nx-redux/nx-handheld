// Home's bottom row, drawn on every layout: the pinned tools (placed by home_bar.c) with the focused one ringed,
// and the button hints, rendered whole into a surface of their own (hint_bar) when what they show changes.

#include "home_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <msettings.h>

#include "api.h"
#include "carousel_picture.h"
#include "config.h"
#include "gamelist.h"
#include "home_bar.h"
#include "home_layout.h"
#include "menutabs.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h" // UI_getScrimAlpha
#include "ui_fade.h"
#include "view_common.h"

// "+N" on the bar: A opens the Tools tab, or with it hidden the Tools list pushed over Home (as THIS PAGE's Tools).
static bool moreOpens(void) {
	return MenuTabs_isVisible(MENU_TAB_TOOLS) || MenuTabs_pushable(MENU_TAB_TOOLS);
}

// All games: A opens the Games tab, or with it hidden the Games list pushed over Home.
bool allOpens(void) {
	return MenuTabs_isVisible(MENU_TAB_GAMES) || MenuTabs_pushable(MENU_TAB_GAMES);
}

// What the bar draws (the cached row's key): its places, their tools' icons, "+N", the focused place and the accent.
static Uint32 barStamp(void) {
	Uint32 h = 2166136261u;
	int v[6] = {bar.n, bar.more, bar_focus, bar_place, bar.sq, (int)accentRgb()};
	h = View_fnv(h, v, sizeof(v));
	for (int i = 0; i < bar.n; i++) {
		int t = HomeBar_tool(&bar, i);
		h = fnvStr(h, t >= 0 && t < ntools ? toolIcon(tools[t]) : "+");
	}
	return h;
}

// The bar's places into s, the screen's y moved by dy: a tool's icon white at full strength, fitted into HOMEBAR_ICON
// of its square either way and centred; "+N" in font.tiny, white at 70%. The focused place ringed outside
// its square: black, then the accent.
static void drawBar(SDL_Surface* s, int dy) {
	int box = (int)(bar.sq * HOMEBAR_ICON + 0.5f);
	for (int i = 0; i < bar.n; i++) {
		int x = bar.x[i], y = bar.y + dy;
		int t = HomeBar_tool(&bar, i);
		if (t >= 0 && t < ntools) {
			const char* file = toolIcon(tools[t]);
			SDL_Rect ink;
			SDL_Surface* icon = toolIconIn(file, box, &ink);
			if (icon && ink.w > 0 && ink.h > 0)
				SDL_BlitSurface(icon, &ink, s, &(SDL_Rect){x + (bar.sq - ink.w) / 2, y + (bar.sq - ink.h) / 2, ink.w, ink.h});
		} else if (bar.more > 0) {
			char more[16];
			snprintf(more, sizeof(more), "+%d", bar.more);
			SDL_Surface* text = GFX_getCachedText(font.tiny, more, C_WHITE);
			if (text) { // the text cache's surface: its alpha put back after
				SDL_SetSurfaceAlphaMod(text, 179);
				SDL_BlitSurface(text, NULL, s, &(SDL_Rect){x + (bar.sq - text->w) / 2, y + (bar.sq - text->h) / 2});
				SDL_SetSurfaceAlphaMod(text, 255);
			}
		}
		if (bar_focus && i == bar_place) {
			int g = bar.ring_gap, w = bar.ring, o = g + w;
			strokeRounded(s, x - o, y - o, bar.sq + 2 * o, bar.sq + 2 * o, bar.radius + o, w, cardBg(true), 255);
			strokeRounded(s, x - g, y - g, bar.sq + 2 * g, bar.sq + 2 * g, bar.radius + g, g, C_BLACK, 255);
		}
	}
}

static SDL_Surface* tools_scrim = NULL;
static Uint8 tools_scrim_a = 0;

// The bottom row with tools into s (its top at `top`, the screen's y moved by dy there): the hint bar's scrim at
// ground (0: none, the Grid lays its own ground under the row), the tools from the left margin and, with pairs (or an
// active hardware setting indicator), the hints ending at the right margin: at most two, in the room the bar leaves.
static void drawToolsRow(SDL_Surface* s, int top, int dy, char** pairs, Uint8 ground) {
	if (tools_scrim && tools_scrim_a != ground) { // the Carousel's eases with its Backdrop picture
		SDL_FreeSurface(tools_scrim);
		tools_scrim = NULL;
	}
	tools_scrim_a = ground;
	SDL_Surface* sc = ground ? UI_getScrimAlpha(&tools_scrim, s->w, barPx(), ground) : NULL;
	if (sc)
		SDL_BlitSurface(sc, NULL, s, &(SDL_Rect){0, top});
	drawBar(s, dy);
	if (pairs || PWR_getShowSetting())
		UI_renderButtonHintsEnd(s, pairs, s->w - Home_edgePx(), bar.room, 2);
}

void renderHints(SDL_Surface* dst) {
	// no bottom row (Layouts > Button hints hidden and no tools pinned): nothing, a volume or brightness change included
	if (!bottomRow())
		return;
	bool hints = CFG_getButtonHints(), tools_row = bar.n > 0;
	char* pairs[16] = {NULL};
	int p = 0;
	if (CFG_getShowRecentHint()) { // Layouts > Button hints > Recent hint (SELECT still opens the Game Switcher)
		pairs[p++] = "SELECT";
		pairs[p++] = "RECENT";
	}
	if (CFG_getShowSearchHint()) { // Search hint (START still searches when it is hidden)
		pairs[p++] = "START";
		pairs[p++] = "SEARCH";
	}
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	static char tool_name[64]; // the A label on a tool: its name in capitals
	// "+N": A opens the Tools tab; This month (and the Most played card with its game gone): Game Tracker; Pick a
	// game: the Consoles tab, else the Games tab; All games: the Games tab; each when there is one. The Most played
	// card while the stats are pending: nothing yet
	if (!e) {
		bool opens = bar_focus							  ? moreOpens()
					 : opensTracker(t)					  ? gameTracker() != NULL
					 : t && t->kind == HOME_TILE_CONTINUE ? pickGameTab() != MENU_TAB_COUNT
					 : t && t->kind == HOME_TILE_ALL	  ? allOpens()
														  : false;
		if (opens) {
			pairs[p++] = "A";
			pairs[p++] = "OPEN";
		}
	} else {
		pairs[p++] = "MENU";
		pairs[p++] = "OPTIONS";
		// Y still starts netplay when the hint is hidden (Appearance > Show netplay hint)
		if (t->kind != HOME_TILE_TOOL && CFG_getShowNetplayHint() && GameList_entryNetplayCapable(e)) {
			pairs[p++] = "Y";
			pairs[p++] = "NETPLAY";
		}
		if (xResumes(t)) { // A starts fresh: X keeps the save state's resume (as the Game Switcher)
			pairs[p++] = "X";
			pairs[p++] = "RESUME";
		}
		pairs[p++] = "A";
		if (t->kind == HOME_TILE_TOOL) {
			size_t i = 0;
			for (const char* c = View_displayName(e); *c && i + 1 < sizeof(tool_name); c++)
				tool_name[i++] = (char)toupper((unsigned char)*c);
			tool_name[i] = '\0';
			pairs[p++] = tool_name;
		} else {
			bool resumes = focus_can_resume && CFG_getAResumes(); // A resumes (Settings > System), as launchGame
			pairs[p++] = plainDir(t) ? "OPEN" : resumes ? "RESUME"
														: "PLAY";
		}
	}
	char** shown = hints ? pairs : NULL; // the tools alone with the hints hidden
	// The row changes only with the focus: render it once into its own surface and copy it (the scrim alone blends
	// ~100k pixels a frame). A hardware hint (volume, brightness) is drawn straight, uncached. The Grid's tiles run on
	// under the row: its ground is black at 90% over them (as the top row's), and the row's words and icons are laid over
	// that instead of copied.
	int bar_h = barPx();
	bool grid_row = gridMode();
	// the row's ground: none on the Grid (its own, laid under the row), the Carousel's the rows' ground over its
	// Backdrop picture as it eases (CarPicture_rowAlpha)
	Uint8 ground = grid_row ? 0 : carousel() ? CarPicture_rowAlpha()
											 : UI_MENU_BAR_ALPHA;
	// between its two alphas the ground changes every frame: the cached row is then kept without it, and laid over it
	bool easing = !grid_row && ground != UI_MENU_BAR_ALPHA && ground != CARPIC_ROW_ALPHA;
	Uint8 baked = easing ? 0 : ground; // the ground in the cached row
	if (grid_row && bar_h > 0 && bar_h <= dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, dst->h - bar_h, dst->w, bar_h}, UI_MENU_BAR_ALPHA);
	if (PWR_getShowSetting() || bar_h <= 0 || bar_h > dst->h) {
		if (tools_row)
			drawToolsRow(dst, dst->h - bar_h, 0, shown, ground);
		else
			UI_renderButtonHintBarEx(dst, pairs, ground);
		return;
	}
	char key[sizeof(hint_key)];
	int n = snprintf(key, sizeof(key), "%dx%d@%g%s|%d", dst->w, bar_h, FIXED_SCALE, grid_row ? "|g" : "", baked);
	if (tools_row)
		n += snprintf(key + n, sizeof(key) - n, "|bar %08x%s", (unsigned)barStamp(), hints ? "" : " alone");
	for (int i = 0; shown && shown[i] && n < (int)sizeof(key); i++)
		n += snprintf(key + n, sizeof(key) - n, "|%s", shown[i]);
	if (!hint_bar || hint_bar->w != dst->w || hint_bar->h != bar_h || strcmp(key, hint_key) != 0) {
		if (hint_bar && (hint_bar->w != dst->w || hint_bar->h != bar_h)) {
			SDL_FreeSurface(hint_bar);
			hint_bar = NULL;
		}
		if (!hint_bar)
			hint_bar = SDL_CreateRGBSurfaceWithFormat(0, dst->w, bar_h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!hint_bar) {
			if (tools_row)
				drawToolsRow(dst, dst->h - bar_h, 0, shown, ground);
			else
				UI_renderButtonHintBarEx(dst, pairs, ground);
			return;
		}
		SDL_FillRect(hint_bar, NULL, 0);
		if (tools_row) // the surface is the row: the screen's y moved up by the row's top
			drawToolsRow(hint_bar, 0, -(dst->h - bar_h), shown, baked);
		else // its bar is the whole surface (bottom-aligned, bar_h tall)
			UI_renderButtonHintBarEx(hint_bar, pairs, baked);
		snprintf(hint_key, sizeof(hint_key), "%s", key);
	}
	if (grid_row) {
		GridDraw_overPremul(hint_bar, dst, 0, dst->h - bar_h);
		return;
	}
	// copied (the screen is clear under it), but laid over a Backdrop picture drawn into the screen: premultiplied, as
	// SDL's blend leaves the row's translucent ground and hints on its clear surface
	bool over_pic = pic_shown && !carSprites();
	if (easing) {
		SDL_Rect row = {0, dst->h - bar_h, dst->w, bar_h};
		if (over_pic)
			UI_dimRect(dst, &row, ground);
		else
			SDL_FillRect(dst, &row, SDL_MapRGBA(dst->format, 0, 0, 0, ground));
		GridDraw_overPremul(hint_bar, dst, 0, dst->h - bar_h);
		return;
	}
	if (over_pic) {
		GridDraw_overPremul(hint_bar, dst, 0, dst->h - bar_h);
		return;
	}
	SDL_SetSurfaceBlendMode(hint_bar, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(hint_bar, NULL, dst, &(SDL_Rect){0, dst->h - bar_h});
}
