#include "layoutpanel.h"
#include "api.h"
#include "config.h"
#include "defines.h"
#include "gamelist.h"
#include "home.h"
#include "ui_accent.h"
#include "ui_draw.h"
#include "ui_font.h"
#include "ui_list.h"
#include "ui_toast.h"
#include "../common/nx_edge.h"
#include "../common/ui_layout_profile.h"
#include <math.h>
#include <stdio.h>

// Sizes in dp: the panel's padding and corners, the cells' gap and corners, the 6 dp from the cells to the value rows,
// the rows 28 dp tall and 2 dp apart, their text 14 dp in from the row's ends.
#define LP_PAD_X_DP 18
#define LP_PAD_TOP_DP 16
#define LP_PAD_BOTTOM_DP 14
#define LP_RADIUS_DP 16
#define LP_CELL_GAP_DP 8
#define LP_CELL_RADIUS_DP 12
// A cell: the glyph (37 x 24 dp at 0.8) over the layout's name (11 sp, 14 sp line), 6 dp over and 5 dp under them, 3 dp
// between, 3 dp at the sides
#define LP_GLYPH_W_DP 29.6f
#define LP_GLYPH_H_DP 19.2f
#define LP_CELL_PAD_TOP_DP 6
#define LP_CELL_PAD_BOTTOM_DP 5
#define LP_CELL_PAD_X_DP 3
#define LP_CELL_GLYPH_GAP_DP 3
#define LP_WORD_SP 11.0f
#define LP_WORD_LINE_SP 14
#define LP_CELLS_ROWS_GAP_DP 6
#define LP_ROW_H_DP 28
#define LP_ROW_GAP_DP 2
#define LP_ROW_PAD_DP 14
// A value row's value between its arrows: each a 12 dp chevron 4 dp inside its slot, 10 dp from the value, which is
// centred on at least 88 dp so the arrows stay put as the value steps
#define LP_ARROW_DP 12
#define LP_ARROW_PAD_DP 4
#define LP_ARROW_GAP_DP 10
#define LP_VALUE_MIN_DP 88
#define LP_ARROW_IDLE 0.42f // an arrow's ink off the pad's row: the text faint
#define LP_FADE_ALPHA 178	// 70% black behind the panel
#define LP_NOTICE_MS 1000	// SELECT + LEFT / RIGHT's notice: the new layout's name, 1 s

static struct {
	bool open;
	LPPage page;
	int sel; // the selected row: 0 the cells, else a value row
} lp;

// SELECT + LEFT / RIGHT's notice: the layout's name while it shows ("" when none), and when it was set.
static struct {
	char text[32];
	uint32_t at;
} notice;

///////////////////////////////////////
// The settings behind the panel

static int pageCategory(LPPage page) {
	return page == LP_PAGE_COLLECTIONS ? MENU_CAT_COLLECTIONS : page == LP_PAGE_TOOLS ? MENU_CAT_TOOLS
																					  : MENU_CAT_CONSOLES;
}

static int getValue(LPPage page, LPRow row) {
	bool games = page == LP_PAGE_GAMELISTS;
	switch (row) {
	case LP_ROW_LAYOUT:
		if (page == LP_PAGE_HOME)
			return CFG_getHomeStyle();
		return games ? CFG_getGameListStyle() : CFG_getMenuStyle(pageCategory(page));
	case LP_ROW_ORIENT:
		if (page == LP_PAGE_HOME)
			return CFG_getHomeOrient3();
		return games ? MenuStyle_orient3(CFG_getGameListOrient(), CFG_getGameListVAlign())
					 : CFG_getMenuOrient(pageCategory(page));
	case LP_ROW_LIST_ART:
		return CFG_getGameListArt();
	case LP_ROW_CAR_ART:
		return CFG_getCarouselArt();
	case LP_ROW_BACKDROP:
		return CFG_getGameListBackdrop() ? 1 : 0;
	case LP_ROW_HOME_ART:
		return CFG_getHomeGridArt();
	case LP_ROW_HOME_LIST_ART:
		return CFG_getHomeListArt();
	case LP_ROW_HOME_CAR_ART:
		return CFG_getHomeCarouselArt();
	case LP_ROW_HOME_BACKDROP:
		return CFG_getHomeCarouselBackdrop() ? 1 : 0;
	case LP_ROW_GRID_ART:
		return CFG_getGameListGridArt();
	}
	return 0;
}

// As Settings > Layouts writes them (settings.c): the game lists' and Home's Orientation as their stored pair,
// Horizontal keeping the stored side for when it stands on end again.
static void setValue(LPPage page, LPRow row, int v) {
	bool games = page == LP_PAGE_GAMELISTS;
	switch (row) {
	case LP_ROW_LAYOUT:
		if (page == LP_PAGE_HOME)
			CFG_setHomeStyle(v);
		else if (games)
			CFG_setGameListStyle(v);
		else
			CFG_setMenuStyle(pageCategory(page), v);
		break;
	case LP_ROW_ORIENT:
		if (page == LP_PAGE_HOME)
			CFG_setHomeOrient3(v);
		else if (games)
			CFG_setGameListOrient3(v);
		else
			CFG_setMenuOrient(pageCategory(page), v);
		break;
	case LP_ROW_LIST_ART:
		CFG_setGameListArt(v);
		break;
	case LP_ROW_CAR_ART:
		CFG_setCarouselArt(v);
		break;
	case LP_ROW_BACKDROP:
		CFG_setGameListBackdrop(v != 0);
		break;
	case LP_ROW_HOME_ART:
		CFG_setHomeGridArt(v);
		break;
	case LP_ROW_HOME_LIST_ART:
		CFG_setHomeListArt(v);
		break;
	case LP_ROW_HOME_CAR_ART:
		CFG_setHomeCarouselArt(v);
		break;
	case LP_ROW_HOME_BACKDROP:
		CFG_setHomeCarouselBackdrop(v != 0);
		break;
	case LP_ROW_GRID_ART:
		CFG_setGameListGridArt(v);
		break;
	}
}

// The rows for the layout in use.
static int currentRows(LPRow* rows) {
	return LayoutPanel_rows(lp.page, getValue(lp.page, LP_ROW_LAYOUT), rows);
}

// `row`'s value on `page` stepped by dir (-1 / +1, wrapping), saved, and the page re-laid out at once as after a
// Settings change (GameList_layoutChanged; Home's focus held across it). Returns the new value's word.
static const char* stepValue(LPPage page, LPRow row, int dir) {
	int values[LP_MAX_VALUES];
	const char* labels[LP_MAX_VALUES];
	int count = LayoutPanel_values(page, row, values, labels);
	int to = LayoutPanel_step(LayoutPanel_indexOf(page, row, getValue(page, row)), count, dir);
	if (page == LP_PAGE_HOME && row == LP_ROW_LAYOUT)
		Home_holdFocus(); // read in the old layout: the new one lands on the same item
	setValue(page, row, values[to]);
	GameList_layoutChanged();
	return labels[to];
}

///////////////////////////////////////
// Input

void LayoutPanel_open(LPPage page) {
	lp.open = true;
	lp.page = page;
	lp.sel = 0;
}

bool LayoutPanel_isOpen(void) {
	return lp.open;
}

// The panel's full-screen overlay surface, kept only while the panel is open (about 3.7 MB at 1280x720).
static SDL_Surface* panel_surf = NULL;

static void closePanel(void) {
	lp.open = false;
	SDL_FreeSurface(panel_surf);
	panel_surf = NULL;
	GFX_clearLayers(LAYER_OVERLAY); // the page's own overlay (a List's info band) is drawn again on the next frame
}

bool LayoutPanel_handleInput(bool* dirty) {
	if (!lp.open)
		return false;
	// MENU on its release, as the options menu: the release is what the list reads as a MENU tap, and this frame's
	// tap is spent here
	if (PAD_justPressed(BTN_B) || PAD_justPressed(BTN_A) || PAD_justReleased(BTN_MENU)) {
		closePanel();
		*dirty = true;
		return true;
	}
	LPRow rows[LP_MAX_ROWS];
	int n = currentRows(rows);
	if (lp.sel >= n)
		lp.sel = n - 1;
	if (PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN)) {
		// a fresh press wraps, a held key stops at the end
		int dir = PAD_justRepeated(BTN_UP) ? -1 : 1;
		bool fresh = PAD_justPressed(dir < 0 ? BTN_UP : BTN_DOWN);
		int to = lp.sel + dir;
		if (to < 0 || to >= n)
			to = fresh ? LayoutPanel_step(lp.sel, n, dir) : lp.sel;
		if (to != lp.sel) {
			lp.sel = to;
			*dirty = true;
		}
	} else if ((PAD_justPressed(BTN_LEFT) != 0) != (PAD_justPressed(BTN_RIGHT) != 0)) {
		// a fresh press only, on every row (a held key does not repeat): each step saves the file and re-lays the page
		// out (Home rebuilt), too much to run on the pad's repeat, and the rows hold two to seven values. The page as
		// after a Settings change, under the panel; a new layout's rows follow the cell row, still selected
		stepValue(lp.page, rows[lp.sel], PAD_justPressed(BTN_LEFT) ? -1 : 1);
		*dirty = true;
	}
	return true; // nothing reaches the page while the panel is open (no L1 / R1 tab switch, no SELECT)
}

///////////////////////////////////////
// SELECT + LEFT / RIGHT

void LayoutPanel_stepLayout(LPPage page, int dir) {
	snprintf(notice.text, sizeof(notice.text), "%s", stepValue(page, LP_ROW_LAYOUT, dir));
	notice.at = SDL_GetTicks();
}

void LayoutPanel_tickNotice(uint32_t now, bool* dirty) {
	// signed: the frame's `now` is read before its input, so the step that set the notice can come after it
	if (notice.text[0] == '\0' || (int32_t)(now - notice.at) < LP_NOTICE_MS)
		return;
	notice.text[0] = '\0';
	// off the overlay layer it shares: this frame draws what else is on it again (the List's info band sees the
	// layer's serial changed, the options menu and the panel draw on every frame drawn)
	GFX_clearLayers(LAYER_OVERLAY);
	*dirty = true;
}

///////////////////////////////////////
// Drawing

// The glyphs' drawing box: every bar is placed on it, the box fitted whole in the cell.
#define GLYPH_W 46.0f
#define GLYPH_H 30.0f

typedef struct {
	float x, y, w, h, r;
	float alpha; // of the ink, over the cell
} GlyphBar;

// List: three equal full-width lines (Minimal's glyph is the one with a bold bar and short thin ones)
static const GlyphBar G_LIST[] = {
	{4, 4, 38, 5, 2.5f, 1.0f},
	{4, 12.5f, 38, 5, 2.5f, 1.0f},
	{4, 21, 38, 5, 2.5f, 1.0f},
};
static const GlyphBar G_GRID[] = {
	{8, 1.5f, 14, 12, 2, 1.0f},
	{24, 1.5f, 14, 12, 2, 0.5f},
	{8, 16.5f, 14, 12, 2, 0.5f},
	{24, 16.5f, 14, 12, 2, 0.5f},
};
static const GlyphBar G_CAROUSEL[] = {
	{2, 9, 8, 12, 2, 0.45f},
	{15, 3, 16, 24, 2.5f, 1.0f},
	{36, 9, 8, 12, 2, 0.45f},
};
// stood on end: the cards stacked top to bottom (centred for a tab; against a side, its name's lines on the other, for
// the game lists' and Home's Vertical left / right)
static const GlyphBar G_STACK[] = {
	{6, 1, 12, 6, 1.5f, 0.45f},
	{3, 9, 18, 12, 2.5f, 1.0f},
	{6, 23, 12, 6, 1.5f, 0.45f},
};
static const GlyphBar G_STACK_TEXT[] = {
	{25, 11, 16, 3, 1.5f, 0.7f},
	{25, 17, 11, 2.5f, 1.25f, 0.45f},
};
// Minimal: one bold short bar (the name in focus, full ink) over two thinner, shorter, fainter ones, well apart
static const GlyphBar G_MINIMAL[] = {
	{8, 3, 24, 9, 4.5f, 1.0f},
	{8, 17, 17, 3, 1.5f, 0.45f},
	{8, 24, 12, 3, 1.5f, 0.45f},
};

static Uint32 mixRGB(SDL_PixelFormat* fmt, SDL_Color ink, SDL_Color under, float a) {
	return SDL_MapRGBA(fmt, (Uint8)(under.r + (ink.r - under.r) * a + 0.5f), (Uint8)(under.g + (ink.g - under.g) * a + 0.5f),
					   (Uint8)(under.b + (ink.b - under.b) * a + 0.5f), 255);
}

static void drawBars(SDL_Surface* s, const GlyphBar* bars, int n, float ox, float oy, float u, bool mirror, float dx,
					 SDL_Color ink, SDL_Color under) {
	for (int i = 0; i < n; i++) {
		GlyphBar b = bars[i];
		b.x += dx;
		if (mirror)
			b.x = GLYPH_W - b.x - b.w;
		int x = (int)(ox + b.x * u + 0.5f), y = (int)(oy + b.y * u + 0.5f);
		int w = (int)(b.w * u + 0.5f), h = (int)(b.h * u + 0.5f), r = (int)(b.r * u + 0.5f);
		UI_fillRoundedRect(s, x, y, w, h, r, mixRGB(s->format, ink, under, b.alpha));
	}
}

// A layout's glyph (style: MENU_STYLE_*) fitted in the box; orient is the Carousel's: a MENU_ORIENT3_* when sided (the
// game lists and Home), else MENU_ORIENT_*.
static void drawGlyph(SDL_Surface* s, SDL_Rect box, int style, bool sided, int orient, SDL_Color ink, SDL_Color under) {
	float u = box.w / GLYPH_W < box.h / GLYPH_H ? box.w / GLYPH_W : box.h / GLYPH_H;
	float ox = box.x + (box.w - GLYPH_W * u) / 2, oy = box.y + (box.h - GLYPH_H * u) / 2;
#define BARS(a) a, (int)(sizeof(a) / sizeof((a)[0]))
	switch (style) {
	case MENU_STYLE_GRID:
		drawBars(s, BARS(G_GRID), ox, oy, u, false, 0, ink, under);
		break;
	case MENU_STYLE_CAROUSEL: {
		bool vertical = sided ? orient != MENU_ORIENT3_HORIZONTAL : orient == MENU_ORIENT_VERTICAL;
		if (!vertical)
			drawBars(s, BARS(G_CAROUSEL), ox, oy, u, false, 0, ink, under);
		else if (!sided) // a tab's: the stack on the box's centre line
			drawBars(s, BARS(G_STACK), ox, oy, u, false, 11, ink, under);
		else {
			bool right = orient == MENU_ORIENT3_VRIGHT;
			drawBars(s, BARS(G_STACK), ox, oy, u, right, 0, ink, under);
			drawBars(s, BARS(G_STACK_TEXT), ox, oy, u, right, 0, ink, under);
		}
		break;
	}
	case MENU_STYLE_MINIMAL:
		drawBars(s, BARS(G_MINIMAL), ox, oy, u, false, 0, ink, under);
		break;
	default:
		drawBars(s, BARS(G_LIST), ox, oy, u, false, 0, ink, under);
		break;
	}
#undef BARS
}

// A value row's "<" or ">": a chevron stroked on a 14-unit square (the stroke 2 units), its edges smoothed, in ink over
// what the box already holds.
static void drawChevron(SDL_Surface* s, int bx, int by, int size, bool left, SDL_Color ink) {
	float u = size / 14.0f, half = u;
	float ax = (left ? 9 : 5) * u, mx = (left ? 4 : 10) * u;
	const float pts[3][2] = {{ax, 2 * u}, {mx, 7 * u}, {ax, 12 * u}};
	for (int y = 0; y < size; y++) {
		int py = by + y;
		if (py < 0 || py >= s->h)
			continue;
		Uint32* row = (Uint32*)((Uint8*)s->pixels + py * s->pitch);
		for (int x = 0; x < size; x++) {
			int px = bx + x;
			if (px < 0 || px >= s->w)
				continue;
			float qx = x + 0.5f, qy = y + 0.5f, d = 1e9f;
			for (int k = 0; k < 2; k++) {
				float x0 = pts[k][0], y0 = pts[k][1], dx = pts[k + 1][0] - x0, dy = pts[k + 1][1] - y0;
				float t = ((qx - x0) * dx + (qy - y0) * dy) / (dx * dx + dy * dy);
				t = t < 0 ? 0 : t > 1 ? 1
									  : t;
				float ex = qx - (x0 + t * dx), ey = qy - (y0 + t * dy), e = sqrtf(ex * ex + ey * ey);
				if (e < d)
					d = e;
			}
			float a = half + 0.5f - d;
			if (a <= 0)
				continue;
			if (a > 1)
				a = 1;
			Uint8 r, g, b, al;
			SDL_GetRGBA(row[px], s->format, &r, &g, &b, &al);
			row[px] = SDL_MapRGBA(s->format, (Uint8)(r + (ink.r - r) * a + 0.5f), (Uint8)(g + (ink.g - g) * a + 0.5f),
								  (Uint8)(b + (ink.b - b) * a + 0.5f), al > a * 255 ? al : (Uint8)(a * 255 + 0.5f));
		}
	}
}

static void drawText(SDL_Surface* s, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int h) {
	SDL_Surface* t = GFX_renderText(f, text, c);
	if (!t)
		return;
	SDL_SetSurfaceBlendMode(t, SDL_BLENDMODE_BLEND);
	SDL_BlitSurface(t, NULL, s, &(SDL_Rect){x, y + (h - t->h) / 2, 0, 0});
	SDL_FreeSurface(t);
}

void LayoutPanel_render(SDL_Surface* screen) {
	if (!lp.open || !screen)
		return;
	int sw = screen->w, sh = screen->h;
	if (!panel_surf || panel_surf->w != sw || panel_surf->h != sh) {
		SDL_FreeSurface(panel_surf);
		panel_surf = SDL_CreateRGBSurface(SDL_SWSURFACE, sw, sh, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
		if (!panel_surf)
			return;
	}
	SDL_Surface* surf = panel_surf;
	SDL_FillRect(surf, NULL, SDL_MapRGBA(surf->format, 0, 0, 0, LP_FADE_ALPHA));

	LPRow rows[LP_MAX_ROWS];
	int nrows = currentRows(rows);
	int cells[LP_MAX_CELLS];
	int ncells = LayoutPanel_layouts(lp.page, cells);
	int style = getValue(lp.page, LP_ROW_LAYOUT);
	bool sided = lp.page == LP_PAGE_GAMELISTS || lp.page == LP_PAGE_HOME; // their Orientation is a MENU_ORIENT3_*
	// a tab that never turns draws the horizontal glyph, whatever is stored
	int orient = LayoutPanel_hasOrient(lp.page) ? getValue(lp.page, LP_ROW_ORIENT) : MENU_ORIENT_HORIZONTAL;

	// 300 dp (the device profile's), within the screen less its side margins; the Brick's small screen takes the whole
	// screen width less the margins; under the top bar at the right
	int edge = NX_DP(NX_EDGE_DP);
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	int w = prof.small_screen ? sw - 2 * edge : NX_DP(prof.layout_panel_w_dp);
	int pad_x = NX_DP(LP_PAD_X_DP);
	int gap = NX_DP(LP_CELL_GAP_DP);
	// wide enough that every cell shows its layout's whole name
	TTF_Font* word_font = UIFont_get(LP_WORD_SP, false);
	if (!word_font)
		word_font = font.micro ? font.micro : font.tiny;
	const char* names[LP_MAX_VALUES];
	int nnames = LayoutPanel_values(lp.page, LP_ROW_LAYOUT, NULL, names);
	int word_max = 0;
	for (int i = 0; i < nnames; i++) {
		int tw = 0;
		TTF_SizeUTF8(word_font, names[i], &tw, NULL);
		if (tw > word_max)
			word_max = tw;
	}
	int need = 2 * pad_x + ncells * (word_max + 2 * NX_DP(LP_CELL_PAD_X_DP)) + (ncells > 0 ? (ncells - 1) * gap : 0);
	if (w < need)
		w = need;
	if (w > sw - 2 * edge)
		w = sw - 2 * edge;
	int inner_w = w - 2 * pad_x;
	int cell = ncells > 0 ? (inner_w - gap * (ncells - 1)) / ncells : 0; // a cell's width
	int glyph_w = (int)(NX_DP(100) * LP_GLYPH_W_DP / 100.0f + 0.5f), glyph_h = (int)(NX_DP(100) * LP_GLYPH_H_DP / 100.0f + 0.5f);
	int word_line = NX_DP(LP_WORD_LINE_SP);
	int cell_h = NX_DP(LP_CELL_PAD_TOP_DP) + glyph_h + NX_DP(LP_CELL_GLYPH_GAP_DP) + word_line + NX_DP(LP_CELL_PAD_BOTTOM_DP);
	int row_h = NX_DP(LP_ROW_H_DP), row_gap = NX_DP(LP_ROW_GAP_DP);
	int values_h = nrows > 1 ? NX_DP(LP_CELLS_ROWS_GAP_DP) + (nrows - 1) * row_h + (nrows - 2) * row_gap : 0;
	int h = NX_DP(LP_PAD_TOP_DP) + cell_h + values_h + NX_DP(LP_PAD_BOTTOM_DP);
	int x = sw - edge - w, y = BAR_HEIGHT;

	SDL_Color panel = {30, 30, 30, 255}; // the modal grey (the options menu's panel)
	UI_fillRoundedRect(surf, x, y, w, h, NX_DP(LP_RADIUS_DP), SDL_MapRGBA(surf->format, panel.r, panel.g, panel.b, 255));

	Uint8 ar, ag, ab, aa;
	SDL_GetRGBA(UI_accentMapped(screen->format), screen->format, &ar, &ag, &ab, &aa);
	SDL_Color accent = {ar, ag, ab, 255};
	SDL_Color text = UI_getListTextColor(false);
	SDL_Color on_accent = UI_onAccent();
	SDL_Color hint = COLOR_GRAY;

	// the cells: a glyph over the layout's name. The cell with the pad on it (the layout in use, while the pad is on
	// the cell row) filled with the accent, its glyph and name dark on it; else no ground, the layout in use in the
	// list text, the rest faint (the glyph at 40 %, the name grey)
	int cx = x + pad_x, cy = y + NX_DP(LP_PAD_TOP_DP), radius = NX_DP(LP_CELL_RADIUS_DP);
	for (int i = 0; i < ncells; i++) {
		int px = cx + i * (cell + gap);
		bool in_use = cells[i] == style;
		bool lit = in_use && lp.sel == 0;
		SDL_Color under = panel;
		if (lit) {
			UI_fillRoundedRect(surf, px, cy, cell, cell_h, radius, SDL_MapRGBA(surf->format, ar, ag, ab, 255));
			under = accent;
		}
		SDL_Color ink = lit ? on_accent : (SDL_Color){text.r, text.g, text.b, 255};
		float dim = lit || in_use ? 1.0f : 0.4f;
		SDL_Color glyph_ink = {(Uint8)(under.r + (ink.r - under.r) * dim), (Uint8)(under.g + (ink.g - under.g) * dim),
							   (Uint8)(under.b + (ink.b - under.b) * dim), 255};
		SDL_Rect box = {px + (cell - glyph_w) / 2, cy + NX_DP(LP_CELL_PAD_TOP_DP), glyph_w, glyph_h};
		drawGlyph(surf, box, LayoutPanel_glyphStyle(lp.page, cells[i]), sided, orient, glyph_ink, under);

		int k = LayoutPanel_indexOf(lp.page, LP_ROW_LAYOUT, cells[i]);
		const char* name = k >= 0 && k < nnames ? names[k] : "";
		char fitted[64];
		GFX_truncateText(word_font, name, fitted, sizeof(fitted), cell - 2 * NX_DP(LP_CELL_PAD_X_DP), 0);
		SDL_Color word = lit ? on_accent : in_use ? text
												  : hint;
		SDL_Surface* t = GFX_renderText(word_font, fitted, word);
		if (t) {
			SDL_SetSurfaceBlendMode(t, SDL_BLENDMODE_BLEND);
			int ty = box.y + glyph_h + NX_DP(LP_CELL_GLYPH_GAP_DP) + (word_line - t->h) / 2;
			SDL_BlitSurface(t, NULL, surf, &(SDL_Rect){px + (cell - t->w) / 2, ty, 0, 0});
			SDL_FreeSurface(t);
		}
	}

	// the value rows: "Label   < value >", the value centred between its arrows at the row's end, the selected row on
	// the list's pill
	TTF_Font* f = font.tiny;
	int ry = cy + cell_h + NX_DP(LP_CELLS_ROWS_GAP_DP), row_pad = NX_DP(LP_ROW_PAD_DP);
	SDL_Color dim_text = {(Uint8)(panel.r + (text.r - panel.r) * 0.6f), (Uint8)(panel.g + (text.g - panel.g) * 0.6f),
						  (Uint8)(panel.b + (text.b - panel.b) * 0.6f), 255};
	SDL_Color idle_arrow = {(Uint8)(panel.r + (text.r - panel.r) * LP_ARROW_IDLE),
							(Uint8)(panel.g + (text.g - panel.g) * LP_ARROW_IDLE),
							(Uint8)(panel.b + (text.b - panel.b) * LP_ARROW_IDLE), 255};
	int arrow = NX_DP(LP_ARROW_DP), arrow_pad = NX_DP(LP_ARROW_PAD_DP), arrow_slot = arrow + 2 * arrow_pad;
	int arrow_gap = NX_DP(LP_ARROW_GAP_DP);
	for (int i = 1; i < nrows; i++) {
		bool selected = i == lp.sel;
		if (selected)
			UI_fillRoundedRect(surf, cx, ry, inner_w, row_h, row_h / 3, SDL_MapRGBA(surf->format, ar, ag, ab, aa));
		const char* labels[LP_MAX_VALUES];
		LayoutPanel_values(lp.page, rows[i], NULL, labels);
		const char* value = labels[LayoutPanel_indexOf(lp.page, rows[i], getValue(lp.page, rows[i]))];
		SDL_Color c = UI_getListTextColor(selected);
		int vw = 0;
		TTF_SizeUTF8(f, value, &vw, NULL);
		int value_w = vw > NX_DP(LP_VALUE_MIN_DP) ? vw : NX_DP(LP_VALUE_MIN_DP);
		int right = cx + inner_w - row_pad;
		int value_x = right - arrow_slot - arrow_gap - value_w;
		int left = value_x - arrow_gap - arrow_slot;
		int ay = ry + (row_h - arrow) / 2;
		SDL_Color arrow_ink = selected ? c : idle_arrow;
		drawChevron(surf, left + arrow_pad, ay, arrow, true, arrow_ink);
		drawChevron(surf, right - arrow_pad - arrow, ay, arrow, false, arrow_ink);
		drawText(surf, f, value, selected ? c : dim_text, value_x + (value_w - vw) / 2, ry, row_h);
		// the label takes what the value leaves, cut short with "…" past it
		char label[64];
		GFX_truncateText(f, LayoutPanel_rowLabel(rows[i]), label, sizeof(label), left - row_pad - (cx + row_pad), 0);
		drawText(surf, f, label, c, cx + row_pad, ry, row_h);
		ry += row_h + row_gap;
	}

	GFX_drawOnLayer(surf, 0, 0, sw, sh, 1.0f, false, LAYER_OVERLAY);
}

void LayoutPanel_renderNotice(SDL_Surface* screen) {
	UI_drawToastOver(screen, notice.text); // nothing when none shows
}
