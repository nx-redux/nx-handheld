// Home's Minimal drawn (home.c builds its rows and moves its selection): the List's rows as big names on the body
// every Minimal page shares, each with its reason tag, the selected name's marquee, A's open band and the held glide.
// And the reason tags themselves, which gamelist.c's List draws on Home's rows too (Home_listTagWidth,
// Home_listDrawTag).

#include "home_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "config.h"
#include "gamelist.h"
#include "home_list_layout.h"
#include "home_name.h"
#include "minimal_body.h"
#include "minimal_draw.h"
#include "ui_accent.h"
#include "ui_contextmenu.h"
#include "ui_font.h"
#include "ui_list.h"
#include "ui_scale.h"
#include "ui_text_sizes.h"
#include "view_common.h"

///////////////////////////////////////
// The Minimal

static void listTagText(int row, char* out, size_t size);
static SDL_Surface* tagSurface(const char* text, bool lit, bool minimal);

int minCount(void) {
	return HomeList_count(ngames, nshelf);
}

// Row i's name: Continue's game (Pick a game with none), a pinned game or a shelf game.
static const char* minLabel(int i) {
	HomeListItem it = HomeList_item(i, ngames, nshelf);
	Entry* e = it.kind == HOMELIST_GAME ? games[it.ref] : it.kind == HOMELIST_SHELF ? shelf_games[it.ref]
																					: cont;
	if (e)
		return View_displayName(e);
	return it.kind == HOMELIST_CONTINUE ? "Pick a game" : "";
}

// Row i's tag at the Minimal's size (NULL: none) and its box.
static SDL_Surface* minTag(int i, MinBodyTag* t) {
	char text[32];
	listTagText(i, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, false, true) : NULL;
	*t = MinBody_tag(pxPerDp(), 0);
	t->w = s ? s->w : 0;
	return s;
}

// Row i's name, fitted to its row less its tag (the name ellipsizes first so the tag always shows after it), and the
// tag.
static MinName* minName(int i, SDL_Surface** tag, MinBodyTag* t) {
	*tag = minTag(i, t);
	int room = MinBody_nameRoom(&min_body, *tag ? t->gap + t->w : 0);
	return MinNames_get(&min_names, &min_m, i, min_sel, minLabel(i), room);
}

// The names hold still on the selection, lit, as sprites: the selected one's marquee may run.
static bool minStill(void) {
	return min_sprites && !bar_focus && !slide_tw.active && !min_glide.dir && !min_open.active;
}

// Row i's name went to the marquee: selected, still and cut (a name that fits never scrolls: the grown font measures
// a little wider than the grow, which would scroll it by a pixel or two; a room too small for any text has none).
static bool minOnMarquee(int i, const MinName* s) {
	return i == min_sel && minStill() && s->solid && s->text[0] && strcmp(s->text, minLabel(i)) != 0;
}

// The names near the selection on the body, each with its tag at its row's alpha (the tag keeps its size and its grey
// while the selected name grows in the accent); with the bottom row holding the focus none is lit, the name last
// selected keeping its place. The overlay fades show at an edge only while a name lies past it.
static void minDraw(SDL_Surface* dst) {
	int n = minCount();
	if (!min_have_m || n <= 0 || min_body.bottom <= min_body.top)
		return;
	bool lit = !bar_focus;
	float p = currentPos();
	SDL_Rect clip = {0, min_body.top, dst->w, min_body.bottom - min_body.top}, prev;
	SDL_GetClipRect(dst, &prev);
	SDL_SetClipRect(dst, &clip);
	int first, end;
	MinBody_window(&min_body, p, n, &first, &end);
	for (int i = first; i < end; i++) {
		SDL_Surface* tag;
		MinBodyTag t;
		MinName* s = minName(i, &tag, &t);
		float y = MinBody_nameY(&min_body, i, p, lit);
		float a = MinBody_alpha(&min_body, i, p, lit);
		if (i != min_sel) // A: the others fade out before the band
			a *= MinOpen_othersAlpha(&min_open);
		float scale = MinBody_scale(i, p, lit);
		MinDraw_nameAt(s, &min_m, min_body.x, (int)lroundf(y), a, MinBody_fill(i, p, lit), scale, &clip, min_sprites,
					   dst);
		if (tag) {
			// at the room's end once the name is on the marquee (as the List's tag): the whole name runs up to it
			int tx, ty, name_w = minOnMarquee(i, s) ? s->room : s->text_w;
			MinBody_tagAt(min_body.x, y, scale, name_w, min_m.ascent, min_body.name_px, &t, &tx, &ty);
			MinDraw_blit(tag, (SDL_Rect){tx, ty, 0, 0}, a, &clip, 255, min_sprites, dst);
		}
	}
	SDL_SetClipRect(dst, &prev);
	// unclipped: a dropped bottom row's dim lies below the band
	GameList_bodyFades(dst, min_body.top, min_body.bottom, min_body.fade, MinBody_moreAbove(&min_body, p, lit),
					   MinBody_moreBelow(&min_body, n, p, lit), min_sprites);
}

void minRender(SDL_Surface* dst) {
	min_sprites = !ContextMenu_isOpen(); // a context menu draws on the screen, which sprites would cover
	minFonts();
	minDraw(dst);
}

// The selected cut name's whole text on the List's marquee while the names hold still; else none. Last in the frame: a
// scrolling strip presents the frame itself.
void minMarquee(void) {
	MinName* s = NULL;
	if (minFonts() && min_sel >= 0 && min_sel < minCount() && minStill()) {
		SDL_Surface* tag;
		MinBodyTag t;
		s = minName(min_sel, &tag, &t);
	}
	if (!s || !minOnMarquee(min_sel, s)) {
		GameList_minimalMarquee(NULL, NULL, 0, 0, 0, (SDL_Color){0}, NULL);
		return;
	}
	SDL_Color acc = UI_accent();
	acc.a = 255;
	int y = (int)lroundf(MinBody_nameY(&min_body, min_sel, currentPos(), true));
	GameList_minimalMarquee(minLabel(min_sel), min_m.grown, min_body.x, y, (int)(s->room * MINBODY_GROW), acc,
							PLAT_textureForSurface(s->solid));
}

// A on a name: its band starts on its row, the name as it was drawn (at the grow); false with Menu animations off
// (the item opens straight away).
bool minOpenStart(void) {
	if (!minFonts() || min_sel < 0 || min_sel >= minCount())
		return false;
	SDL_Surface* tag;
	MinBodyTag t;
	MinName* s = minName(min_sel, &tag, &t);
	float p = currentPos();
	SDL_Rect from = {min_body.x, (int)lroundf(MinBody_nameY(&min_body, min_sel, p, true)), s->text_w,
					 min_body.pitch};
	return MinOpen_startName(&min_open, &min_m, s->text, from, MinBody_scale(min_sel, p, true));
}

// A new selection: the names slide there from wherever they are (a held D-pad retargets the slide).
void minSetSel(int sel) {
	pos_from = currentPos();
	pos_to = (float)sel;
	slide_ms = SLIDE_MS;
	slide_decel = false;
	tweenStart(&slide_tw);
	if (!slide_tw.active)
		pos_from = pos_to;
	min_sel = sel;
	readyFocus();
}

// The held glide begins (on UP/DOWN's first repeat), from wherever the names are.
void minGlideStart(int dir) {
	HomeMin_glideStart(&min_glide, dir, currentPos(), SDL_GetTicks());
	slide_tw.active = false;
}

// Let go: the names ease out into the next name the glide was heading for, from its speed.
static void minGlideRelease(void) {
	pos_from = min_glide.pos;
	pos_to = (float)HomeMin_glideSettle(&min_glide, minCount(), &slide_ms);
	slide_decel = true;
	tweenStart(&slide_tw);
	if (!slide_tw.active || pos_from == pos_to)
		slide_tw.active = false, pos_from = pos_to;
	if ((int)pos_to != min_sel) {
		min_sel = (int)pos_to;
		readyFocus();
	}
}

// A frame of the held glide; the selection the name nearest. Let go (or the other way pressed), minGlideRelease.
void minGlideStep(bool* dirty) {
	if (!min_glide.dir)
		return;
	if (min_open.active || PAD_justPressed(BTN_A) || !PAD_isPressed(min_glide.dir > 0 ? BTN_DOWN : BTN_UP) || PAD_isPressed(min_glide.dir > 0 ? BTN_UP : BTN_DOWN)) {
		minGlideRelease();
		*dirty = true;
		return;
	}
	HomeMin_glideStep(&min_glide, SDL_GetTicks(), minCount());
	int sel = (int)roundf(min_glide.pos);
	if (sel != min_sel) {
		min_sel = sel;
		readyFocus();
	}
	*dirty = true;
}

///////////////////////////////////////
// The reason tags (the List's and the Minimal's)

// Row's reason tag on the List and the Minimal ("" none): Continue's (none for Pick a game), none for a pin, a shelf
// game's why (its play time or when last played while Layouts > Home > Info > Play time shows them).
static void listTagText(int row, char* out, size_t size) {
	HomeListItem it = HomeList_item(row, ngames, nshelf);
	HomeNameIn in = {0};
	in.kind = it.kind != HOMELIST_CONTINUE ? HOMENAME_PIN : cont ? HOMENAME_CONTINUE
																 : HOMENAME_PICK;
	if (it.kind == HOMELIST_SHELF && it.ref < nshelf)
		shelfNameIn(it.ref, &in);
	in.time_shown = CFG_getInfoTime(INFO_PAGE_HOME);
	HomeName_tag(&in, time(NULL), out, size);
}

// The tag's font (TEXT_LIST_TAG, the List's own face: the handheld has no medium one) and its px; NULL with none.
static TTF_Font* listTagFont(int* px_out) {
	int tag_px = (int)TextPx_for(TEXT_LIST_TAG, UIScale_deviceIndex(UI_DEVICE_NAME));
	*px_out = tag_px;
	return tag_px > 0 ? UIFont_getPx(tag_px, false) : NULL;
}

// A reason tag: the word inside a fully round outline, no fill, both in one ink (unlit the list's text colour at 38%,
// lit the on-accent ink at 70%, so it sits under the name's weight). One surface in straight alpha (a sprite's): every
// pixel the ink's colour, its alpha the larger of the ring's and the glyphs' coverage times the ink's, so the word and
// the ring blend over the row as one layer. The List's at its tag size (HomeList_outlineTag); the Minimal's (minimal)
// at the Minimal body's, the word centred in the box, never lit. Cached by word, look and key (list_tags), remade when
// the size or ink moves.
static SDL_Surface* tagSurface(const char* text, bool lit, bool minimal) {
	int tag_px;
	TTF_Font* f;
	if (minimal) {
		tag_px = MinBody_tag(pxPerDp(), 0).text_px;
		f = tag_px > 0 ? UIFont_getPx(tag_px, false) : NULL;
		lit = false;
	} else {
		f = listTagFont(&tag_px);
	}
	if (!f || !text || !text[0])
		return NULL;
	SDL_Color ink = lit ? UI_onAccent() : UI_getListTextColor(false);
	int ink_a = lit ? 179 : 97;
	Uint32 key = 2166136261u;
	key = View_fnv(key, &tag_px, sizeof(tag_px));
	key = View_fnv(key, &ink.r, 3);
	int slot = 0;
	for (int i = 0; i < LIST_TAGS; i++) {
		if (list_tags[i].s && list_tags[i].lit == lit && list_tags[i].minimal == minimal && list_tags[i].key == key &&
			!strcmp(list_tags[i].text, text)) {
			list_tags[i].lru = ++list_tags_tick;
			return list_tags[i].s;
		}
		if (!list_tags[i].s || (list_tags[slot].s && list_tags[i].lru < list_tags[slot].lru))
			slot = i;
	}

	int w, h, pad_x, glyph_y, line;
	if (minimal) {
		MinBodyTag t = MinBody_tag(pxPerDp(), textW(f, text));
		w = t.w, h = t.h, pad_x = t.pad_x, line = t.ring;
		glyph_y = (h - TTF_FontHeight(f)) / 2;
	} else {
		HomeListOutlineTag t = HomeList_outlineTag(pxPerDp(), TTF_FontHeight(f), textW(f, text));
		w = t.w, h = t.h, pad_x = t.pad_x, line = t.line;
		glyph_y = t.pad_y;
	}
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_Color solid = {ink.r, ink.g, ink.b, 255};
	SDL_Surface* glyphs = GFX_renderText(f, text, solid);
	SDL_Surface* g = glyphs ? SDL_ConvertSurfaceFormat(glyphs, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
	if (glyphs)
		SDL_FreeSurface(glyphs);
	// the ring: the stadium's coverage less the one inset by the line, each anti-aliased as a half-px edge
	float r = h / 2.0f, r_in = r - line;
	Uint32 rgb = (Uint32)ink.r << 16 | (Uint32)ink.g << 8 | ink.b;
	for (int y = 0; y < h; y++) {
		Uint32* row = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		int gy = y - glyph_y;
		const Uint32* grow = g && gy >= 0 && gy < g->h ? (const Uint32*)((const Uint8*)g->pixels + gy * g->pitch) : NULL;
		for (int x = 0; x < w; x++) {
			float cx = x + 0.5f < r ? r : x + 0.5f > w - r ? w - r
														   : x + 0.5f;
			float dx = x + 0.5f - cx, dy = y + 0.5f - r;
			float d = sqrtf(dx * dx + dy * dy);
			float cov = clamp01(r - d + 0.5f) - clamp01(r_in - d + 0.5f);
			int gx = x - pad_x;
			if (grow && gx >= 0 && gx < g->w) {
				float ga = (grow[gx] >> 24) / 255.0f;
				if (ga > cov)
					cov = ga;
			}
			row[x] = (Uint32)(cov * ink_a + 0.5f) << 24 | rgb;
		}
	}
	if (g)
		SDL_FreeSurface(g);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);

	GFX_freeSurfaceAndTexture(list_tags[slot].s);
	snprintf(list_tags[slot].text, sizeof(list_tags[slot].text), "%s", text);
	list_tags[slot].lit = lit;
	list_tags[slot].minimal = minimal;
	list_tags[slot].key = key;
	list_tags[slot].s = s;
	list_tags[slot].lru = ++list_tags_tick;
	return s;
}

// The gap between the name and the tag (px), 0 with no tag font.
static int listTagGap(void) {
	int tag_px;
	TTF_Font* f = listTagFont(&tag_px);
	return f ? HomeList_outlineTag(pxPerDp(), TTF_FontHeight(f), 0).gap : 0;
}

int Home_listTagWidth(int row) {
	char text[32];
	listTagText(row, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, false, false) : NULL;
	return s ? listTagGap() + s->w : 0;
}

void Home_listDrawTag(SDL_Surface* dst, int row, int x, int text_y, int text_h, bool lit, bool sprite,
					  const SDL_Rect* clip) {
	char text[32];
	listTagText(row, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, lit, false) : NULL;
	if (!s)
		return;
	SDL_Rect r = {x + listTagGap(), text_y + (text_h - s->h) / 2, s->w, s->h};
	SDL_Texture* tex = sprite ? PLAT_textureForSurface(s) : NULL;
	if (tex)
		PLAT_spriteAdd(tex, NULL, &r, 255, clip);
	else // dst's clip rect is the caller's (the rows' body)
		SDL_BlitSurface(s, NULL, dst, &r);
}
