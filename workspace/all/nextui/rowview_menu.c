// The Carousel's main-menu rows (Consoles, Collections, Tools, and the Tools listing): each frameless slot composed
// once (a console's logo or name, a collection's name, a tool's icon and name) and its width in the row, the Consoles'
// logos as GPU sprites (their mips, and the selection's crisp one), every item's "N games" count, a console's
// controller under its logo, the console art warmed ahead, and the row's draw and prefetch. rowview.c places the row
// and dispatches to it; the Vertical stack shares the slots, logos and counts (rowview_shared.h).

#include "rowview_internal.h"

#include "api.h"
#include "artloader.h"
#include "carousel_place.h"
#include "carousel_prefetch.h"
#include "collcount.h"
#include "content.h"
#include "controller_art.h"
#include "controller_art_model.h"
#include "defines.h"
#include "gameinfo_text.h"
#include "gamelist.h"
#include "menuart.h"
#include "menulogo.h"
#include "menutabs.h"
#include "row_model.h"
#include "tiles.h"
#include "types.h"
#include "ui_contextmenu.h"
#include "ui_font.h"
#include "ui_list.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A console's controller box under its logo (px), from the slot in dp so it rounds once.
void rowPadBox(const RowGeo* g, int* w, int* h) {
	CutPadBox b = Cut_padBox(g->sz.h);
	*w = View_dpPx(b.w);
	*h = View_dpPx(b.h);
}

// A console row's logo file (its own .media/logo.png, else its folder's bundled one), or NULL.
static const char* entryLogoFile(Entry* e, char* out, size_t size) {
	return MenuLogo_fileFor(e->path, out, size);
}

const char* toolIconFile(Entry* e, const char* name) {
	const char* icon = Tiles_toolIcon(name);
	if (!icon) {
		const char* slash = strrchr(e->path, '/');
		icon = Tiles_toolIcon(slash ? slash + 1 : e->path);
	}
	return icon ? icon : TILE_UNKNOWN_TOOL_ICON;
}

// "N games" for a Consoles or Collections row ("" while unknown).
static void countLabel(Entry* e, TileKind kind, char* out, size_t size) {
	out[0] = '\0';
	if (GameList_lookTab() < 0)
		return;
	if (kind == TILE_LOGO)
		GameInfo_gamesLabel(Content_consoleGameCount(e), out, size);
	else if (kind == TILE_COLLECTION)
		GameInfo_gamesLabel(CollCount_get(e->path), out, size);
}

///////////////////////////////////////
// Backdrop slots

// Cut_balancedLines' measure: text's width in the font ctx
static int textMeasure(const char* text, void* ctx) {
	return textW((TTF_Font*)ctx, text);
}

// The "N games" line's height (px): CUT_COUNT_DP regular, the size every count is rendered at.
static int countLineH(void) {
	TTF_Font* f = UIFont_getPx(View_dpPx(CUT_COUNT_DP), false);
	return f ? TTF_FontHeight(f) : 0;
}

// A slot's name as its item draws it in the full-size slot (px), bold, on at most two balanced lines (the last
// ellipsized when they don't fit): a logo-less console's (CUT_LOGO_NAME_DP x k, CUT_SLOT_TEXT_PAD each side), a
// tool's (Cut_toolNameDp, its tiles' two lines when it has them) or a collection's (Cut_collNameDp, then the count
// line every item reserves under it, so a count arriving never moves the name). Its block is trimmed to the glyphs:
// (n - 1) steps plus the font's height, line i's glyph box at i steps under its top.
typedef struct {
	int px, step, fh, avail; // the font, its line step, its height and a line's room
	int n;					 // lines (0: no name)
	char l[2][256];
	int widest;		  // the widest line as drawn, a line that overflows avail ellipsized
	RowCollText coll; // a collection's name and count line, one group centred in the slot
} SlotName;

// Kept per name and slot, so the row's content widths and every item's count (each frame) never re-measure a name.
// Cleared with the item cache.
#define SLOT_NAME_SLOTS 32
static struct {
	char name[256];
	int w, h, kind;
	float k, pd;
	bool used;
	SlotName v;
} slot_names[SLOT_NAME_SLOTS];
static int slot_name_next = 0;

void slotNamesClear(void) {
	memset(slot_names, 0, sizeof(slot_names));
	slot_name_next = 0;
}

// The name as kind's slot draws it in g's full-size slot; good until the next call.
static const SlotName* slotName(const RowGeo* g, const char* name, TileKind kind) {
	float pd = pxPerDp();
	int w = g->full_w, h = g->full_h;
	for (int i = 0; i < SLOT_NAME_SLOTS; i++)
		if (slot_names[i].used && slot_names[i].w == w && slot_names[i].h == h && slot_names[i].kind == (int)kind &&
			slot_names[i].k == g->k && slot_names[i].pd == pd &&
			strncmp(slot_names[i].name, name, sizeof(slot_names[i].name) - 1) == 0)
			return &slot_names[i].v;
	SlotName v;
	memset(&v, 0, sizeof(v));
	float slot_w = w / pd, size;
	int pad = View_dpPx(CUT_NAME_PAD);
	const char* text = name;
	if (kind == TILE_TOOL) {
		size = Cut_toolNameDp(slot_w, g->k);
		const char* fixed = Cut_toolLines(name);
		if (fixed)
			text = fixed;
	} else if (kind == TILE_COLLECTION) {
		// the largest size (from 30 dp x k) its longest word fits at whole, so no word breaks inside
		char word[256];
		TTF_Font* f = UIFont_getPx(View_dpPx(CUT_COLL_NAME_DP * g->k), true);
		Tiles_longestWord(f, name, word, sizeof(word));
		size = Cut_collNameDp(textW(f, word) / pd, slot_w - 2 * CUT_NAME_PAD, g->k);
	} else {
		size = CUT_LOGO_NAME_DP * g->k;
		pad = View_dpPx(CUT_SLOT_TEXT_PAD);
	}
	v.px = View_dpPx(size);
	v.step = Row_lineStep(v.px, CUT_NAME_LINE);
	v.avail = w - 2 * pad;
	TTF_Font* f = UIFont_getPx(v.px, true);
	v.fh = f ? TTF_FontHeight(f) : 0;
	v.n = f ? Cut_balancedLines(text, v.avail, textMeasure, f, v.l) : 0;
	for (int i = 0; i < v.n; i++) {
		int lw = textW(f, v.l[i]);
		if (lw > v.avail) { // ellipsized here as drawn, so the row's content width is the line's as drawn
			char cut[sizeof(v.l[i])];
			lw = GFX_truncateText(f, v.l[i], cut, sizeof(cut), v.avail, 0);
			memcpy(v.l[i], cut, sizeof(cut));
		}
		v.widest = lw > v.widest ? lw : v.widest;
	}
	if (kind == TILE_COLLECTION) // fonts after the name's own: a font is only good until the next fetch
		v.coll = Row_collText(h, v.n, v.step, v.fh, View_dpPx(CUT_COUNT_UNDER_NAME), countLineH());
	int i = slot_name_next;
	slot_name_next = (slot_name_next + 1) % SLOT_NAME_SLOTS;
	snprintf(slot_names[i].name, sizeof(slot_names[i].name), "%s", name);
	slot_names[i].w = w, slot_names[i].h = h, slot_names[i].kind = (int)kind;
	slot_names[i].k = g->k, slot_names[i].pd = pd, slot_names[i].used = true;
	slot_names[i].v = v;
	return &slot_names[i].v;
}

// A slot name's block height (px): its trimmed lines, 0 without a name.
static int slotNameH(const SlotName* nm) {
	return nm->n ? (nm->n - 1) * nm->step + nm->fh : 0;
}

// A slot name's lines onto s, its block's top at top (line i's glyph box at top + i steps), each centred, in grey
// level `grey`.
static void drawSlotName(SDL_Surface* s, const SlotName* nm, int top, Uint8 grey) {
	TTF_Font* f = UIFont_getPx(nm->px, true);
	for (int i = 0; i < nm->n; i++)
		Tiles_textBlockStep(s, f, nm->l[i], s->w / 2, top + i * nm->step, nm->avail, 1, false, grey, 255, false, 0);
}

// A Horizontal Tools or Collections item's width at full size (dp), as it draws: the wider of a tool's icon and its
// name's widest line, or of a collection's name's widest line and a "999 games" count (reserved, so nothing moves when
// a count arrives), plus the name's padding each side; at most the slot. The row places its items by these (Cut_dx):
// one gap between neighbours whatever their names. Other kinds keep the full slot.
static float slotContentDp(const RowGeo* g, Entry* e, TileKind tk) {
	float pd = pxPerDp(), slot_w = g->full_w / pd;
	if (tk != TILE_TOOL && tk != TILE_COLLECTION)
		return slot_w;
	float name = slotName(g, View_displayName(e), tk)->widest / pd;
	if (tk == TILE_TOOL)
		return Cut_contentW(CUT_TOOL_ICON_DP * g->k, name, slot_w);
	char most[32];
	GameInfo_gamesLabel(999, most, sizeof(most));
	return Cut_contentW(name, textW(UIFont_getPx(View_dpPx(CUT_COUNT_DP), false), most) / pd, slot_w);
}

// The slots' widths (dp) per index of the current list, worked out on first sight: Cut_dx reads every slot up to an
// item's, for every item a frame, and slotContentDp's lookup is a scan of the names'. Keyed as the kinds (the
// Directory serial, the tab generation, the count) and on the slot's size and scale.
static float* slot_dp = NULL;
static int slot_dp_cap = 0, slot_dp_n = -1, slot_dp_w = 0, slot_dp_h = 0;
static unsigned slot_dp_top = 0, slot_dp_gen = 0;
static float slot_dp_k = 0, slot_dp_px = 0;

static void slotDpSync(const RowGeo* g, int n) {
	float px = pxPerDp();
	if (top->serial == slot_dp_top && MenuTabs_generation() == slot_dp_gen && n == slot_dp_n &&
		g->full_w == slot_dp_w && g->full_h == slot_dp_h && g->k == slot_dp_k && px == slot_dp_px)
		return;
	slot_dp_top = top->serial, slot_dp_gen = MenuTabs_generation(), slot_dp_n = n;
	slot_dp_w = g->full_w, slot_dp_h = g->full_h, slot_dp_k = g->k, slot_dp_px = px;
	if (n > slot_dp_cap) {
		float* d = realloc(slot_dp, sizeof(float) * (size_t)n);
		if (!d) {
			free(slot_dp);
			slot_dp = NULL;
			slot_dp_cap = 0;
			return;
		}
		slot_dp = d;
		slot_dp_cap = n;
	}
	for (int i = 0; slot_dp && i < n; i++)
		slot_dp[i] = -1.0f;
}

void slotDpFree(void) {
	free(slot_dp);
	slot_dp = NULL;
	slot_dp_cap = 0;
	slot_dp_n = -1;
	slot_dp_top = 0;
}

// The content widths (dp) of items lo .. hi filled in (clamped to the list), so Cut_dx can read every width between
// an item and the rests around pos; NULL when they can't be kept (out of memory).
static const float* slotWidths(const RowGeo* g, int n, int lo, int hi) {
	slotDpSync(g, n);
	if (!slot_dp || n > slot_dp_cap)
		return NULL;
	for (int i = lo < 0 ? 0 : lo; i <= hi && i < n; i++) {
		if (slot_dp[i] < 0) {
			Entry* e = top->entries->items[i];
			slot_dp[i] = slotContentDp(g, e, kindFor(i, e));
		}
	}
	return slot_dp;
}

// A frameless slot at g's full size on a transparent white ground, its marks made white (a tool's icon and name, a
// collection's name) or in the logos' off-white (TILE_MENU_GREY: a logo as baked, a logo-less console's name), so the
// mark's tint (RowView_setMarkLit) treats every Consoles item alike. A collection's count is drawn on it per frame
// (RowView_drawItemCount), on the line its name group reserves.
static SDL_Surface* buildSlot(const RowGeo* g, Entry* e, TileKind kind) {
	int w = g->full_w, h = g->full_h;
	float k = g->k;
	SDL_Surface* s = newSurface(w, h, true);
	if (!s)
		return NULL;
	const char* name = View_displayName(e);
	char logo[MAX_PATH];
	const Uint8 v = TILE_MENU_GREY;
	switch (kind) {
	case TILE_LOGO: {
		const char* file = entryLogoFile(e, logo, sizeof(logo));
		SDL_Surface* art = file ? MenuArt_get(file, w, h) : NULL;
		// the off-white ground: the anti-aliased edges keep that grey
		SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, v, v, v, 0));
		if (art) {
			SDL_BlitSurface(art, NULL, s, &(SDL_Rect){(w - art->w) / 2, (h - art->h) / 2, art->w, art->h});
			break;
		}
		if (file) // a logo that fails to decode draws nothing, its count kept (as the GPU sprite path)
			break;
		// no logo: its name, centred
		const SlotName* nm = slotName(g, name, kind);
		drawSlotName(s, nm, (h - slotNameH(nm)) / 2, v);
		break;
	}
	case TILE_TOOL: {
		// the icon, the gap and the name centred as one group: a one-line name's icon sits lower
		int icon_px = View_dpPx(CUT_TOOL_ICON_DP * k);
		const char* file = toolIconFile(e, name);
		SDL_Surface* icon = file ? MenuArt_get(file, icon_px, icon_px) : NULL;
		const SlotName* nm = slotName(g, name, kind);
		int th = slotNameH(nm);
		int gap = icon && th > 0 ? View_dpPx(CUT_TOOL_ICON_GAP * k) : 0;
		int y = (h - ((icon ? icon->h : 0) + gap + th)) / 2;
		if (icon) {
			SDL_BlitSurface(icon, NULL, s, &(SDL_Rect){(w - icon->w) / 2, y, icon->w, icon->h});
			y += icon->h + gap;
		}
		drawSlotName(s, nm, y, 255);
		break;
	}
	case TILE_COLLECTION: {
		const SlotName* nm = slotName(g, name, kind);
		drawSlotName(s, nm, nm->coll.name_y, 255);
		break;
	}
	default: { // a game or a folder in a slot row (unusual): its name, on up to three lines
		int px = View_dpPx(CUT_TOOL_NAME_DP * k), step = Row_lineStep(px, CUT_NAME_LINE);
		int max_w = w - 2 * View_dpPx(CUT_SLOT_TEXT_PAD);
		TTF_Font* f = UIFont_getPx(px, true);
		if (!f)
			break;
		char l[2][256];
		int n = Cut_balancedLines(name, max_w, textMeasure, f, l), fh = TTF_FontHeight(f);
		if (n < 2 || textW(f, l[1]) <= max_w) { // balanced, as every slot name; trimmed as slotNameH
			int th = n ? (n - 1) * step + fh : 0;
			for (int i = 0; i < n; i++)
				Tiles_textBlockStep(s, f, l[i], w / 2, (h - th) / 2 + i * step, max_w, 1, false, 255, 255, false, 0);
			break;
		}
		// longer than two lines: the breaker balances two at most, so the name wraps greedily over three, each line's
		// glyphs centred in a step (lead (step - fh) / 2): taken back off so the trimmed block is the one centred
		int th = Tiles_textBlockStep(NULL, f, name, w / 2, 0, max_w, 3, false, 255, 255, false, step);
		th += fh - step;
		Tiles_textBlockStep(s, f, name, w / 2, (h - th) / 2 - (step - fh) / 2, max_w, 3, false, 255, 255, false, step);
		break;
	}
	}
	return s;
}

// A frameless slot: composed once, at the selected size (its text fitted there); a neighbour is that surface scaled.
static SDL_Surface* slotItem(const RowGeo* g, Entry* e, TileKind kind, bool side) {
	char key[ITEM_KEY];
	// a Vertical stack's slots have their own sizes and content scale: their own keys, never a horizontal one's
	snprintf(key, sizeof(key), "%s|%d|%d|%d|%s|%s", g->vertical ? "V" : "S", g->full_w, g->full_h, (int)kind, e->path,
			 View_displayName(e));
	SDL_Surface* full;
	if (!itemFind(key, &full)) {
		// Consoles: a logo still on the art loader's thread is not waited for; the item shows once it lands
		if (g->kind == ROW_BACKDROP_LOGO && kind == TILE_LOGO) {
			char logo[MAX_PATH];
			bool pending = false;
			if (entryLogoFile(e, logo, sizeof(logo)))
				MenuArt_peek(logo, g->full_w, g->full_h, &pending);
			if (pending) {
				rv_frame.waiting = true;
				return NULL;
			}
		}
		full = itemStore(key, buildSlot(g, e, kind));
	}
	return side ? sideCopy(key, full, g->sz.scale) : full;
}

///////////////////////////////////////
// Consoles' logos

// Consoles' logos as GPU sprites (sprite mode): each logo decoded at its own size on the art loader's thread
// (MenuArt_loadLevel: the files ship pre-baked at the largest size any view draws them, so no resampling) and a
// half-size level halved from that here, the GPU scaling whichever is the smallest still as big as the drawn logo. Only
// the selected console's logo is the area-averaged one (MenuArt_peek at the slot's size, decoded when it is selected);
// the rest are in the background, where the softer edge doesn't show.
#define LOGO_MIPS 24
typedef struct {
	char file[MAX_PATH];
	SDL_Surface *level, *small; // the file at its own size, and half of that
	unsigned stamp;
	bool used, failed;
} LogoMip;
static LogoMip mips[LOGO_MIPS];
static unsigned mip_clock = 0;

// Whether the file's level is kept (or a remembered failure): no decode, no LRU touch.
static bool logoMipHas(const char* file) {
	for (int i = 0; i < LOGO_MIPS; i++)
		if (mips[i].used && strcmp(mips[i].file, file) == 0)
			return true;
	return false;
}

// file's levels, or NULL: none (a failed decode) or still decoding (*pending; queued first in line)
static LogoMip* logoMip(const char* file, bool* pending) {
	*pending = false;
	for (int i = 0; i < LOGO_MIPS; i++) {
		if (mips[i].used && strcmp(mips[i].file, file) == 0) {
			mips[i].stamp = ++mip_clock;
			return mips[i].failed ? NULL : &mips[i];
		}
	}
	bool failed = false;
	SDL_Surface* level = ArtLoader_take(file, 0, 0, &failed);
	if (!level && !failed) {
		ArtLoader_request(file, 0, 0, 0);
		*pending = true;
		rv_frame.waiting = true;
		return NULL;
	}
	LogoMip* m = &mips[0];
	for (int i = 0; i < LOGO_MIPS; i++) {
		if (!mips[i].used) {
			m = &mips[i];
			break;
		}
		if (mips[i].stamp < m->stamp)
			m = &mips[i];
	}
	GFX_freeSurfaceAndTexture(m->level);
	GFX_freeSurfaceAndTexture(m->small);
	memset(m, 0, sizeof(*m));
	snprintf(m->file, sizeof(m->file), "%s", file);
	m->level = level;
	m->small = level ? MenuArt_halve(level) : NULL;
	m->failed = !level;
	m->used = true;
	m->stamp = ++mip_clock;
	return m->failed ? NULL : m;
}

void mipsClear(void) {
	for (int i = 0; i < LOGO_MIPS; i++) {
		GFX_freeSurfaceAndTexture(mips[i].level);
		GFX_freeSurfaceAndTexture(mips[i].small);
	}
	memset(mips, 0, sizeof(mips));
}

// The logo's size in a slot_w x slot_h slot as MenuArt fits it (its own size: the level's)
static void logoFit(const LogoMip* m, int slot_w, int slot_h, int* w, int* h) {
	double sw = m->level->w, sh = m->level->h;
	double s = slot_w / sw < slot_h / sh ? slot_w / sw : slot_h / sh;
	*w = (int)(sw * s);
	*h = (int)(sh * s);
}

// Consoles: the height (px) its logo draws at in the slot, -1 for no logo (a logo-less console: its name). A logo that
// fails to decode has its shape unknown: half the slot (Cut_logoDrawnH), its count kept under that. Never decoded here:
// while it is on the art loader's thread, *pending, and the caller leaves that console's count out.
static int logoHeight(const RowGeo* g, Entry* e, TileKind kind, bool* pending) {
	char logo[MAX_PATH];
	const char* file = kind == TILE_LOGO ? entryLogoFile(e, logo, sizeof(logo)) : NULL;
	*pending = false;
	LogoMip* m = file ? logoMip(file, pending) : NULL;
	if (!m)
		return file && !*pending ? (int)Cut_logoDrawnH(g->full_w, g->full_h, 0) : -1;
	int w, h;
	logoFit(m, g->full_w, g->full_h, &w, &h);
	return h;
}

float RowView_logoAspect(Entry* e, TileKind kind) {
	char logo[MAX_PATH];
	const char* file = kind == TILE_LOGO ? entryLogoFile(e, logo, sizeof(logo)) : NULL;
	if (!file)
		return -1.0f;
	bool pending;
	LogoMip* m = logoMip(file, &pending);
	if (!m) // decoding, or a failed decode: a shape unknown
		return 0.0f;
	return m->level->h > 0 ? (float)m->level->w / m->level->h : 0.0f;
}

// Consoles as sprites: its logo as a GPU sprite (the selection's crisp one once decoded, else the half/quarter level
// scaled by the GPU). False when it is not that case: the caller draws the slot item. The selection's (selected, with
// rv_frame.selected set) is given its texture whatever the frame's upload cap.
static bool drawConsoleLogo(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
							Uint8 a, bool selected) {
	if (!rv_frame.sprites || g->kind != ROW_BACKDROP_LOGO || kind != TILE_LOGO)
		return false;
	char logo[MAX_PATH];
	const char* file = entryLogoFile(e, logo, sizeof(logo));
	if (!file)
		return false; // a logo-less console: the caller draws its name slot
	if (selected) {	  // the crisp one once it lands (asked for here, first in line); the level until then
		bool pending;
		if (MenuArt_peek(file, g->full_w, g->full_h, &pending)) {
			blitCentred(screen, slotItem(g, e, kind, false), cx, cy, scale, a, 255);
			return true;
		}
		if (pending)
			rv_frame.waiting = true;
	}
	bool pending;
	LogoMip* m = logoMip(file, &pending);
	if (!m)
		return true; // decoding (it shows once it lands) or nothing to show
	int lw, lh;
	logoFit(m, g->full_w, g->full_h, &lw, &lh);
	int dw = (int)(lw * scale + 0.5f), dh = (int)(lh * scale + 0.5f);
	if (dw <= 0 || dh <= 0 || a == 0)
		return true;
	SDL_Surface* src = m->small && m->small->w >= dw && m->small->h >= dh ? m->small : m->level;
	SDL_Texture* t = PLAT_textureForSurface(src);
	if (t) // the off-white is in the PNG; clipped as the screen is
		PLAT_spriteAddTinted(t, NULL, &(SDL_Rect){cx - dw / 2, cy - dh / 2, dw, dh}, a, mark_tint, &screen->clip_rect);
	return true;
}

///////////////////////////////////////
// Every item's count

// "N games" texts, each rendered once at CUT_COUNT_DP in the ink and scaled with its item (a side item's by the GPU in
// sprite mode), a few kept apart: every visible Consoles or Collections item shows its own.
#define ITEM_COUNT_SLOTS 16 // a row's or a stack's visible items, and the ones made ahead
static struct {
	char key[96];
	SDL_Surface* s;
	unsigned stamp;
} item_counts[ITEM_COUNT_SLOTS];
static unsigned item_count_clock = 0;

static SDL_Surface* itemCountSurface(const char* text) {
	if (!text || !text[0])
		return NULL;
	SDL_Color ink = UI_getListTextColor(false);
	int px = View_dpPx(CUT_COUNT_DP);
	char key[sizeof(item_counts[0].key)];
	snprintf(key, sizeof(key), "%d|%02x%02x%02x|%s", px, ink.r, ink.g, ink.b, text);
	int victim = 0;
	for (int i = 0; i < ITEM_COUNT_SLOTS; i++) {
		if (item_counts[i].s && strcmp(item_counts[i].key, key) == 0) {
			item_counts[i].stamp = ++item_count_clock;
			return item_counts[i].s;
		}
		if (item_counts[i].stamp < item_counts[victim].stamp)
			victim = i;
	}
	if (item_counts[victim].s)
		GFX_freeSurfaceAndTexture(item_counts[victim].s);
	snprintf(item_counts[victim].key, sizeof(item_counts[victim].key), "%s", key);
	TTF_Font* f = UIFont_getPx(px, false);
	SDL_Surface* t = f ? GFX_renderText(f, text, (SDL_Color){ink.r, ink.g, ink.b, 255}) : NULL;
	if (t)
		SDL_SetSurfaceBlendMode(t, SDL_BLENDMODE_BLEND);
	item_counts[victim].s = t;
	item_counts[victim].stamp = ++item_count_clock;
	return t;
}

void itemCountsClear(void) {
	for (int i = 0; i < ITEM_COUNT_SLOTS; i++) {
		if (item_counts[i].s)
			GFX_freeSurfaceAndTexture(item_counts[i].s);
	}
	memset(item_counts, 0, sizeof(item_counts));
	item_count_clock = 0;
}

// Item e's count and its top's offset from the item's centre at full size (px); NULL when it shows none: an unknown
// count, a logo still decoding, a logo-less console (its name, no count), another kind.
static SDL_Surface* itemCount(const RowGeo* g, Entry* e, TileKind kind, float* top) {
	if (kind != TILE_LOGO && kind != TILE_COLLECTION)
		return NULL;
	char text[32];
	countLabel(e, kind, text, sizeof(text));
	if (!text[0])
		return NULL;
	if (kind == TILE_LOGO) {
		bool pending;
		int lh = logoHeight(g, e, kind, &pending);
		if (lh < 0)
			return NULL;
		*top = Cut_logoCountTop(lh / pxPerDp(), 1.0f) * pxPerDp();
	} else {
		*top = (float)(slotName(g, View_displayName(e), kind)->coll.count_y - g->full_h / 2);
	}
	return itemCountSurface(text);
}

// Drawn with its item: its place scaled about the item's centre, the text grown back to CUT_COUNT_MIN_DP as drawn
// (Cut_countScale) from its top centre, at the item's alpha.
static void drawItemCount(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
						  float alpha) {
	Uint8 a = (Uint8)(255.0f * alpha + 0.5f);
	float top;
	SDL_Surface* s = a && scale > 0 ? itemCount(g, e, kind, &top) : NULL;
	if (!s)
		return;
	float cs = Cut_countScale(scale);
	int h = fabsf(cs - 1.0f) < SCALE_EPS ? s->h : (int)(s->h * cs + 0.5f);
	// blitCentred puts the top at centre - h/2: the line's top lands exactly on its place
	blitCentred(screen, s, cx, cy + (int)floorf(top * scale + 0.5f) + h / 2, cs, a, 255);
}

///////////////////////////////////////
// Items made ahead, and the Consoles' art warmed

// One main-menu item ahead: a console's logo textures, or a slot.
static void prefetchOne(const RowGeo* g, Entry* e, TileKind k, bool side) {
	if (g->kind == ROW_BACKDROP_LOGO) {
		// Consoles draws as GPU sprites (RowView_beginSprites): its logos are the level and its half scaled by the
		// GPU (drawConsoleLogo), so no slot or side copy; their textures are made here, between frames, not in
		// the frame that first shows them
		char logo[MAX_PATH];
		bool pending = false;
		const char* file = k == TILE_LOGO ? entryLogoFile(e, logo, sizeof(logo)) : NULL;
		LogoMip* m = file ? logoMip(file, &pending) : NULL;
		if (m) {
			PLAT_textureForSurface(m->level);
			if (m->small)
				PLAT_textureForSurface(m->small);
		} else if (!file && !side) { // a logo-less console's name slot (a logo still decoding, or failed, has none)
			SDL_Surface* slot = slotItem(g, e, k, false);
			if (!ContextMenu_isOpen())
				CarWarm_texture(NULL, slot, 0);
		}
	} else {
		// Collections and Tools draw as GPU sprites outside a context menu (their full slot, scaled by the GPU at rest
		// too: drawRested): that slot and its texture, not a side copy
		bool sprites = (g->kind == ROW_BACKDROP_COLL || g->kind == ROW_BACKDROP_TOOL) && !ContextMenu_isOpen();
		SDL_Surface* slot = slotItem(g, e, k, side && !sprites);
		if (sprites)
			CarWarm_texture(NULL, slot, 0);
	}
	float top; // its count too, so a step never renders one
	SDL_Surface* count = itemCount(g, e, k, &top);
	if (!ContextMenu_isOpen())
		CarWarm_texture(NULL, count, 0);
}

// Consoles: the logos and controllers within ART_WARM_RADIUS of the selection, queued on the art loader's thread
// (nearest first, the controllers a step ahead of the logos), once per selection, list or size. The draw and the
// item builds then find them decoded, so a slide never stops for a PNG.
#define ART_WARM_RADIUS 6
void RowView_warmConsoleArt(int slot_w, int slot_h, int pad_w, int pad_h, int sel) {
	static unsigned seen_serial;
	static unsigned seen_gen;
	static int seen_sel = -1, seen_n, seen_sw, seen_sh, seen_pw, seen_ph;
	int n = top->entries->count;
	if (top->serial == seen_serial && MenuTabs_generation() == seen_gen && sel == seen_sel && n == seen_n &&
		slot_w == seen_sw && slot_h == seen_sh && pad_w == seen_pw && pad_h == seen_ph)
		return;
	seen_serial = top->serial, seen_gen = MenuTabs_generation(), seen_sel = sel, seen_n = n;
	seen_sw = slot_w, seen_sh = slot_h, seen_pw = pad_w, seen_ph = pad_h;
	for (int d = 0; d <= ART_WARM_RADIUS; d++) {
		for (int side = -1; side <= 1; side += 2) {
			int i = sel + side * d;
			if (i < 0 || i >= n || (d == 0 && side > 0))
				continue;
			Entry* e = top->entries->items[i];
			TileKind k = kindFor(i, e);
			if (k != TILE_LOGO)
				continue;
			// nothing asked of what the caches hold already: a finished decode nobody takes would sit in the art
			// loader's queue
			const char* pad = RowView_padId(e, k);
			if (pad && pad_w > 0 && pad_h > 0 && !ControllerArt_hasCarousel(pad, pad_w, pad_h)) {
				char file[64];
				snprintf(file, sizeof(file), "menu_pad_%s.png", pad);
				ArtLoader_request(file, pad_w, pad_h, 2 * d);
			}
			char logo[MAX_PATH];
			if (entryLogoFile(e, logo, sizeof(logo))) {
				if (!logoMipHas(logo))
					ArtLoader_request(logo, 0, 0, 2 * d + 1);	  // the level (drawConsoleLogo)
				if (d == 0 && !MenuArt_has(logo, slot_w, slot_h)) // and the selection's crisp one
					ArtLoader_request(logo, slot_w, slot_h, 0);
			}
		}
	}
}

///////////////////////////////////////
// A console's controller under its logo

void RowView_prefetchPad(Entry* e, TileKind kind, int box_w, int box_h) {
	const char* id = RowView_padId(e, kind);
	SDL_Surface* s = id ? ControllerArt_carousel(id, box_w, box_h) : NULL;
	if (s) // its texture between frames too (the pad draws as a GPU sprite)
		PLAT_textureForSurface(s);
}

void RowView_drawPad(SDL_Surface* screen, Entry* e, TileKind kind, int box_w, int box_h, int cx, int cy, float scale,
					 float d, float item_a) {
	float a = Pad_alpha(d) * item_a;
	const char* id = a > 0 ? RowView_padId(e, kind) : NULL;
	if (!id)
		return;
	SDL_Surface* s = ControllerArt_carousel(id, box_w, box_h);
	if (s)
		blitCentred(screen, s, cx, cy, scale, (Uint8)(a * 255.0f + 0.5f), 255);
	else if (ControllerArt_pending())
		rv_frame.waiting = true;
}

///////////////////////////////////////
// The row's place, draw and prefetch

// An item of a main-menu row d (i - pos) steps out, placed on its slot: a logo at the slot's step, a tool or a
// collection by the content widths (widths NULL: the slot's step too); its opacity the tab's side fade.
static CarItem menuItem(const RowGeo* g, int i, float pos, int n, const float* widths) {
	float d = (float)i - pos;
	CarItem it = Car_item(&g->sz, d, CUT_MENU_REACH);
	if (g->kind != ROW_BACKDROP_LOGO && widths)
		it.dx = Cut_dx(&g->sz, i, pos, widths, n);
	it.alpha = Cut_menuItemAlpha(menuSlot(g->kind), d);
	return it;
}

// A main-menu tab's row (or the Tools listing's): the items far to near, each with its count.
void drawRow(SDL_Surface* screen, const RowGeo* gp, int n, int sel, float pos, int pad_w, int pad_h) {
	RowGeo g = *gp;
	RowKind kind = g.kind;

	// far to near (the largest d first), so the centre lands on top
	int first, last;
	Car_window(pos, n, CUT_MENU_REACH, &first, &last);
	const float* widths = NULL;
	if (kind != ROW_BACKDROP_LOGO) {
		// Cut_dx reads the widths from each item to the two rests around pos (the end pair's past either end)
		int k0 = (int)floorf(pos);
		k0 = k0 > n - 2 ? n - 2 : k0;
		k0 = k0 < 0 ? 0 : k0;
		widths = slotWidths(&g, n, first < k0 ? first : k0, last > k0 + 1 ? last : k0 + 1);
	}
	int order[16];
	int count = Car_farToNear(pos, first, last, order, 16);
	for (int j = 0; j < count; j++) {
		int i = order[j];
		CarItem it = menuItem(&g, i, pos, n, widths);
		if (!it.visible)
			continue;
		Entry* e = top->entries->items[i];
		TileKind k = kindFor(i, e);
		float d = fabsf((float)i - pos);
		int cx = g.cx + View_dpPx(it.dx);
		if (kind == ROW_BACKDROP_LOGO) // the focused console's controller, under its logo
			RowView_drawPad(screen, e, k, pad_w, pad_h, cx, g.cy, it.scale, d, it.alpha);
		rv_frame.selected = i == sel;
		RowView_drawSlot(screen, &g, e, k, cx, g.cy, it.scale, it.alpha, d, i == sel);
		drawItemCount(screen, &g, e, k, cx, g.cy, it.scale, it.alpha);
		rv_frame.selected = false;
	}
}

// The items a main-menu row's next step in either direction draws first: the neighbours at the centre size (they grow
// into the centre) and the items that come into view at d = 4 (a neighbour's size). Builds until done or the
// deadline; true when it stopped with more to build.
bool prefetchItems(const RowGeo* g, int n, int sel, Uint32 deadline) {
	const struct {
		int di;
		bool side;
	} jobs[] = {{1, false}, {-1, false}, {4, true}, {-4, true}};
	for (size_t j = 0; j < sizeof(jobs) / sizeof(jobs[0]); j++) {
		int i = sel + jobs[j].di;
		if (i < 0 || i >= n)
			continue;
		if (!CarJob_fits(deadline, CAR_JOB_ITEM))
			return true;
		Uint32 t0 = SDL_GetTicks();
		Entry* e = top->entries->items[i];
		prefetchOne(g, e, kindFor(i, e), jobs[j].side);
		CarJob_done(CAR_JOB_ITEM, t0);
	}
	if (g->kind == ROW_BACKDROP_LOGO) { // the neighbours' controllers, which show as soon as a step starts
		int pad_w, pad_h;
		rowPadBox(g, &pad_w, &pad_h);
		for (int di = -1; di <= 1; di += 2) {
			int i = sel + di;
			if (i < 0 || i >= n)
				continue;
			if (CarJob_pastDeadline(deadline))
				return true;
			Entry* e = top->entries->items[i];
			RowView_prefetchPad(e, kindFor(i, e), pad_w, pad_h);
		}
	}
	return false;
}

///////////////////////////////////////
// Shared with the Vertical orientation (rowview_shared.h)

void RowView_drawSlot(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
					  float alpha, float d, bool selected) {
	Uint8 a8 = (Uint8)(alpha * 255.0f + 0.5f);
	bool was = rv_frame.selected; // the row keeps it set for the item's count drawn next
	rv_frame.selected = selected;
	RowView_setMarkLit(kind, d);
	if (!drawConsoleLogo(screen, g, e, kind, cx, cy, scale, a8, selected)) // else a GPU sprite
		drawRested(screen, slotItem, g, e, kind, scale, cx, cy, a8);
	RowView_setMarkLit(kind, -1.0f);
	rv_frame.selected = was;
}

void RowView_prefetchItem(const RowGeo* g, Entry* e, TileKind kind, bool side) {
	prefetchOne(g, e, kind, side);
}

void RowView_drawItemCount(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
						   float alpha, bool selected) {
	rv_frame.selected = selected;
	drawItemCount(screen, g, e, kind, cx, cy, scale, alpha);
	rv_frame.selected = false;
}
