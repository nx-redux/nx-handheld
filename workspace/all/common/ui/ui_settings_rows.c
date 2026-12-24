#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_settings_rows.h"
#include "ui_settings_rows_internal.h"
#include "defines.h"
#include "api.h"
#include "ui_accent.h"
#include "ui_font.h"
#include "ui_list.h"
#include "ui_list_layout.h"
#include "ui_title_fit.h" // UI_TITLE_ELLIPSIS

// ============================================
// Sizes (dp, through NX_DP)
// ============================================

#define SR_GAP_DP 12				// between the label column and the control
#define SR_INDENT_DP 16				// an indented row starts this far right
#define SR_PLATE_ALPHA 41			// the plate: the accent at 16 %
#define SR_EDIT_RING_DP 1.5f		// the ring round an edited row's plate
#define SR_ARROW_GAP_DP 6			// between an edited control and its "<" ">"
#define SR_SECTION_GAP_DP 8			// a group label's foot over the row under it (and its row's extra height)
#define SR_SECTION_MIN_CONTRAST 1.5 // a group label in the accent only from this contrast with the list text
#define SR_FADE_DP 20				// the scroll fades (UI_renderScrollFades)
#define SR_SWITCH_W_DP 44
#define SR_SWITCH_H_DP 24
#define SR_SWITCH_INSET_DP 3
#define SR_SWITCH_ON_ALPHA 128 // the on track: the accent at 50 %
#define SR_SWITCH_OFF_ALPHA 56 // the off track: white at 22 %
#define SR_SEG_PAD_X_DP 10
#define SR_SEG_PAD_Y_DP 4
#define SR_SEG_INSET_DP 2
#define SR_SEG_RING_ALPHA 77 // the segments' outline: white at 30 %
#define SR_SEG_AIR_DP 8		 // the least room above and below segments in a row
#define SR_VALUE_GAP_DP 6	 // a swatch / a value and its "›"
#define SR_INFO_GAP_DP 6	 // the label and its "?"
#define SR_INFO_RING_DP 1.5f
#define SR_DESC_LINES 2
#define SR_PAGE_DESC_LINES 4	   // a page's description, over its rows
#define SR_PARA_LINES 8			   // a paragraph row (ITEM_PARAGRAPH)
#define SR_ROW_LINES SR_PARA_LINES // the most lines a row keeps (>= SR_DESC_LINES)
#define SR_PAGE_DESC_GAP_DP 12	   // between a page's description and its first row

#define SR_CHEVRON "\xE2\x80\xBA" // U+203A ›

// ============================================
// Blended shapes
// ============================================

// A rounded rectangle (a capsule at radius h/2, a circle at w == h) filled, or a ring of width `ring` along its edge,
// in c at c.a, anti-aliased (coverage from the rounded box's signed distance), blended over dst. The screen is a
// software surface without alpha (RGB565 on the devices), so the shape is built in an ARGB surface and blitted with
// SDL's blend. The shapes drawn lately are kept (a page draws the same plate and controls frame after frame), the
// least recently used going first once SR_SHAPE_CACHE slots or SR_SHAPE_CACHE_BYTES are taken: a plate is ~0.6 MB
// on the Brick, and stepping the accent (editing Main color) makes a new plate and ring every step.
typedef struct {
	int w, h, r100, ring100;
	Uint32 rgba;
	unsigned used; // the last use (sr_shape_tick)
	SDL_Surface* s;
} SRShape;

#define SR_SHAPE_CACHE 32
#define SR_SHAPE_CACHE_BYTES (2 * 1024 * 1024)
static SRShape sr_shapes[SR_SHAPE_CACHE];
static unsigned sr_shape_tick = 0;

static size_t sr_shape_bytes(const SRShape* e) {
	return e->s ? (size_t)e->s->pitch * (size_t)e->s->h : 0;
}

// Frees least recently used shapes until a new one of `need` bytes fits (in slots and bytes); returns a free slot
static SRShape* sr_shape_slot(size_t need) {
	while (1) {
		size_t total = 0;
		SRShape *free_slot = NULL, *oldest = NULL;
		for (int i = 0; i < SR_SHAPE_CACHE; i++) {
			SRShape* e = &sr_shapes[i];
			if (!e->s) {
				if (!free_slot)
					free_slot = e;
				continue;
			}
			total += sr_shape_bytes(e);
			if (!oldest || e->used < oldest->used)
				oldest = e;
		}
		if (free_slot && (total + need <= SR_SHAPE_CACHE_BYTES || !oldest))
			return free_slot;
		// oldest is set here: no free slot means every slot holds a shape
		SDL_FreeSurface(oldest->s);
		oldest->s = NULL;
	}
}

// The signed distance from pixel (x, y)'s centre to the edge of a w x h box with corners of radius r (< 0 inside)
float sr_box_d(int x, int y, int w, int h, float r) {
	float hw = w / 2.0f, hh = h / 2.0f;
	if (r > hw)
		r = hw;
	if (r > hh)
		r = hh;
	if (r < 0)
		r = 0;
	float qx = fabsf(x + 0.5f - hw) - (hw - r), qy = fabsf(y + 0.5f - hh) - (hh - r);
	if (qx <= 0 && qy <= 0)
		return (qx > qy ? qx : qy) - r;
	float mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;
	return sqrtf(mx * mx + my * my) - r;
}

float sr_clamp01(float v) {
	return v < 0 ? 0 : v > 1 ? 1
							 : v;
}

static SDL_Surface* sr_shape_surface(int w, int h, float radius, float ring, SDL_Color c) {
	int r100 = (int)lroundf(radius * 100.0f), ring100 = (int)lroundf(ring * 100.0f);
	Uint32 rgba = (Uint32)c.r << 24 | (Uint32)c.g << 16 | (Uint32)c.b << 8 | c.a;
	for (int i = 0; i < SR_SHAPE_CACHE; i++) {
		SRShape* e = &sr_shapes[i];
		if (e->s && e->w == w && e->h == h && e->r100 == r100 && e->ring100 == ring100 && e->rgba == rgba) {
			e->used = ++sr_shape_tick;
			return e->s;
		}
	}
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	Uint32 rgb = (Uint32)c.r << 16 | (Uint32)c.g << 8 | c.b;
	if (SDL_MUSTLOCK(s))
		SDL_LockSurface(s);
	// Only the corners need a distance per pixel: between them a row's pixels are all alike, and so are the rows
	// themselves. Holds while the corners reach past the ring and its anti-aliased edge.
	float hw = w / 2.0f, hh = h / 2.0f;
	float r = radius < hw ? radius : hw;
	if (r > hh)
		r = hh;
	bool wide = r >= ring + 1.0f;
	const Uint32* mid_row = NULL;
	for (int y = 0; y < h; y++) {
		Uint32* px = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		bool mid_y = wide && fabsf(y + 0.5f - hh) <= hh - r;
		if (mid_y && mid_row) {
			memcpy(px, mid_row, (size_t)w * sizeof(*px));
			continue;
		}
		const Uint32* mid_px = NULL;
		for (int x = 0; x < w; x++) {
			bool mid_x = wide && fabsf(x + 0.5f - hw) <= hw - r;
			if (mid_x && mid_px) {
				px[x] = *mid_px;
				continue;
			}
			float d = sr_box_d(x, y, w, h, radius);
			float cov = sr_clamp01(0.5f - d);
			if (ring > 0)
				cov -= sr_clamp01(0.5f - (d + ring));
			px[x] = (Uint32)lroundf(cov * c.a) << 24 | rgb;
			if (mid_x)
				mid_px = &px[x];
		}
		if (mid_y)
			mid_row = px;
	}
	if (SDL_MUSTLOCK(s))
		SDL_UnlockSurface(s);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);

	SRShape* e = sr_shape_slot((size_t)s->pitch * (size_t)s->h);
	*e = (SRShape){w, h, r100, ring100, rgba, ++sr_shape_tick, s};
	return s;
}

void sr_shape(SDL_Surface* dst, int x, int y, int w, int h, float radius, float ring, SDL_Color c) {
	if (!dst || w <= 0 || h <= 0 || c.a == 0)
		return;
	SDL_Surface* s = sr_shape_surface(w, h, radius, ring, c);
	if (s)
		SDL_BlitSurface(s, NULL, dst, &(SDL_Rect){x, y, 0, 0});
}

static SDL_Color sr_rgba(SDL_Color c, Uint8 a) {
	c.a = a;
	return c;
}

static Uint32 sr_rgb(SDL_Color c) {
	return (Uint32)c.r << 16 | (Uint32)c.g << 8 | c.b;
}

// A group label's colour: the accent when it stands out from the list text (contrast >= SR_SECTION_MIN_CONTRAST),
// else grey (the default accent is near-white, the same as the list text, and its labels read as rows)
static SDL_Color sr_section_color(void) {
	SDL_Color accent = UI_accent();
	if (UI_contrastRatio(sr_rgb(accent), sr_rgb(UI_getListTextColor(0))) < SR_SECTION_MIN_CONTRAST)
		return COLOR_GRAY;
	accent.a = 255;
	return accent;
}
// ============================================
// Text
// ============================================

static int sr_text_w(TTF_Font* f, const char* text) {
	int w = 0;
	if (f && text && text[0])
		GFX_measureText(f, text, &w, NULL);
	return w;
}

// text at (x, y) (its box's top); returns its width
int sr_text(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int y) {
	if (!f || !text || !text[0])
		return 0;
	// from the text cache (the cache's own surface): a page redrawn every frame of a glide or an edit rasterizes
	// nothing; a text the cache won't hold is rendered and freed
	SDL_Surface* s = GFX_getCachedText(f, text, c);
	bool owned = false;
	if (!s) {
		s = GFX_renderText(f, text, c);
		owned = true;
	}
	if (!s)
		return 0;
	int w = s->w;
	SDL_BlitSurface(s, NULL, dst, &(SDL_Rect){x, y, 0, 0});
	if (owned)
		SDL_FreeSurface(s);
	return w;
}

// text centred on cy, ending at x_end; returns its left
static int sr_text_end(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x_end, int cy) {
	int w = sr_text_w(f, text);
	sr_text(dst, f, text, c, x_end - w, cy - TTF_FontHeight(f) / 2);
	return x_end - w;
}

// Cut s (in place, size bytes) so that s + "…" fits w: whole UTF-8 characters off its end, trailing spaces and . , ; :
// too (a cut right after a sentence end reads "list…", not "list.…").
static void sr_ellipsize(TTF_Font* f, char* s, size_t size, int w) {
	size_t len = strlen(s);
	char buf[512];
	while (1) {
		// spaces and a stop or comma before the ellipsis go ("list.…" reads as "list…")
		while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '.' || s[len - 1] == ',' || s[len - 1] == ';' ||
						   s[len - 1] == ':'))
			len--;
		s[len] = '\0';
		snprintf(buf, sizeof(buf), "%s" UI_TITLE_ELLIPSIS, s);
		if (len == 0 || sr_text_w(f, buf) <= w)
			break;
		do
			len--;
		while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80);
	}
	snprintf(s, size, "%s", buf);
}

// The descriptions' font: MiSans Regular at font.tiny's size; font.tiny (the UI font) when it can't be opened
static TTF_Font* sr_desc_font(void) {
	return UIFont_regular(SCALE1(FONT_TINY), font.tiny);
}

// The description's lines at width w (sr_desc_font): its own line breaks kept (blank lines dropped), each paragraph
// word-wrapped; at most SR_DESC_LINES, the last ending in "…" when more follows. *cut: more than SR_DESC_LINES lines,
// or a word wider than the line (cut with "…" on its own line). Returns the line count.
static int sr_desc_lines(const char* desc, int w, char lines[SR_DESC_LINES][SR_LINE_MAX], bool* cut) {
	*cut = false;
	if (!desc || !desc[0] || w <= 0)
		return 0;
	TTF_Font* f = sr_desc_font();
	char text[1024];
	if (strlen(desc) >= sizeof(text))
		*cut = true; // the copy is cut there
	snprintf(text, sizeof(text), "%s", desc);

	char all[SR_DESC_LINES + 1][SR_LINE_MAX];
	int n = 0;
#define SR_PUSH(l)                                \
	do {                                          \
		snprintf(all[n], SR_LINE_MAX, "%s", (l)); \
		if (++n > SR_DESC_LINES)                  \
			goto done;                            \
	} while (0)
	char* psave = NULL;
	for (char* para = strtok_r(text, "\n", &psave); para; para = strtok_r(NULL, "\n", &psave)) {
		char line[SR_LINE_MAX] = "";
		char* wsave = NULL;
		for (char* word = strtok_r(para, " ", &wsave); word; word = strtok_r(NULL, " ", &wsave)) {
			char cand[SR_LINE_MAX];
			snprintf(cand, sizeof(cand), "%s%s%s", line, line[0] ? " " : "", word);
			if (sr_text_w(f, cand) <= w) {
				snprintf(line, sizeof(line), "%s", cand);
				continue;
			}
			if (line[0])
				SR_PUSH(line); // the word starts the next line
			snprintf(line, sizeof(line), "%s", word);
			if (sr_text_w(f, line) > w) { // a word wider than the line: cut on its own line
				*cut = true;
				sr_ellipsize(f, line, sizeof(line), w);
			}
		}
		if (line[0])
			SR_PUSH(line);
	}
#undef SR_PUSH
done:
	if (n > SR_DESC_LINES) {
		*cut = true;
		n = SR_DESC_LINES;
		sr_ellipsize(f, all[n - 1], SR_LINE_MAX, w);
	}
	for (int i = 0; i < n; i++)
		memcpy(lines[i], all[i], SR_LINE_MAX);
	return n;
}

// The bytes of s's longest start (whole UTF-8 characters, at most SR_LINE_MAX - 1 bytes) that fits w in f; at least one
// character, so a break always moves on.
static size_t sr_fit_prefix(TTF_Font* f, const char* s, int w) {
	char buf[SR_LINE_MAX];
	size_t best = 0, i = 0;
	while (s[i]) {
		size_t next = i + 1;
		while (s[next] && ((unsigned char)s[next] & 0xC0) == 0x80)
			next++;
		if (next >= sizeof(buf))
			break;
		memcpy(buf, s, next);
		buf[next] = '\0';
		if (best > 0 && sr_text_w(f, buf) > w)
			break;
		best = next;
		i = next;
	}
	return best > 0 ? best : 1;
}

// text wrapped to w in f into lines (at most max): its own line breaks kept, a blank line kept blank, a word wider than
// the line broken across lines (sr_fit_prefix). Returns the count; *more: text was left over (the last line is then cut
// with "…").
int sr_wrap(TTF_Font* f, const char* text, int w, char (*lines)[SR_LINE_MAX], int max, bool* more) {
	*more = false;
	int n = 0;
	if (!text || max <= 0 || w <= 0)
		return 0;
	const char* p = text;
	while (*p) {
		const char* nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char para[1024];
		if (len >= sizeof(para))
			len = sizeof(para) - 1;
		memcpy(para, p, len);
		para[len] = '\0';
		char line[SR_LINE_MAX] = "";
		bool words = false;
		char* save = NULL;
		for (char* word = strtok_r(para, " \t", &save); word; word = strtok_r(NULL, " \t", &save)) {
			words = true;
			char cand[SR_LINE_MAX];
			snprintf(cand, sizeof(cand), "%s%s%s", line, line[0] ? " " : "", word);
			if (sr_text_w(f, cand) <= w) {
				snprintf(line, sizeof(line), "%s", cand);
				continue;
			}
			if (line[0]) {
				if (n == max) {
					*more = true;
					goto done;
				}
				snprintf(lines[n++], SR_LINE_MAX, "%s", line);
			}
			// a word wider than the card (a path, a URL): broken at the card's width, the rest kept
			const char* rest = word;
			while (sr_text_w(f, rest) > w) {
				size_t cut = sr_fit_prefix(f, rest, w);
				if (n == max) {
					*more = true;
					goto done;
				}
				memcpy(lines[n], rest, cut);
				lines[n++][cut] = '\0';
				rest += cut;
			}
			snprintf(line, sizeof(line), "%s", rest);
		}
		if (n == max) {
			*more = true;
			goto done;
		}
		snprintf(lines[n++], SR_LINE_MAX, "%s", words ? line : ""); // a blank line stays one
		if (!nl)
			break;
		p = nl + 1;
	}
done:
	if (*more && n > 0)
		sr_ellipsize(f, lines[n - 1], SR_LINE_MAX, w);
	return n;
}

// ============================================
// Rows
// ============================================

static int sr_base_h(void) {
	return UI_optionsRowHeight(SCALE1(PILL_SIZE));
}

static int sr_section_h(void) {
	return sr_base_h() / 2 + NX_DP(SR_SECTION_GAP_DP);
}

// the room over a group label that follows other rows: half a bare row, a spacer between groups
static int sr_section_lead(int vis_idx) {
	return vis_idx > 0 ? sr_base_h() / 2 : 0;
}

// A row's plate: a list pill's span, as far in from each side of the screen (an indented row starts further right)
static void sr_span(int screen_w, const SettingItem* it, int* x, int* w) {
	int x0 = UI_listPillX() + (it && it->indent ? NX_DP(SR_INDENT_DP) : 0);
	*x = x0;
	*w = screen_w - UI_listEdgeInset() - x0;
}

static bool sr_value_item(const SettingItem* it) {
	return it && (it->type == ITEM_CYCLE || it->type == ITEM_COLOR);
}

// A capture row (a binding): A captures (on_press), X clears (on_clear)
static bool sr_capture(const SettingItem* it) {
	return sr_value_item(it) && it->on_press;
}

static const char* sr_value_text(const SettingItem* it) {
	switch (it->type) {
	case ITEM_CYCLE:
	case ITEM_COLOR:
		if (it->labels && it->current_idx >= 0 && it->current_idx < it->label_count)
			return it->labels[it->current_idx];
		return NULL;
	case ITEM_SUBMENU:
		return it->get_display ? it->get_display() : NULL; // the page's summary
	case ITEM_STATIC:
		if (it->get_display)
			return it->get_display();
		return it->display_text[0] ? it->display_text : NULL;
	case ITEM_TEXT_INPUT:
		return it->get_text ? it->get_text() : NULL;
	default:
		return NULL;
	}
}

// The "›" font: 1.2 x the value's (font.tiny). Use it before the next UIFont_get.
static TTF_Font* sr_chevron_font(void) {
	TTF_Font* f = UIFont_getPx((int)lroundf(SCALE1(FONT_TINY) * 1.2f), false);
	return f ? f : font.tiny;
}

// The segments' height: the value's size (its px, not the font's taller line box) and the padding
static int sr_seg_h(void) {
	return SCALE1(FONT_TINY) + 2 * NX_DP(SR_SEG_PAD_Y_DP) + 2 * NX_DP(SR_SEG_INSET_DP);
}

static int sr_segments_w(const SettingItem* it) {
	int w = 2 * NX_DP(SR_SEG_INSET_DP);
	for (int i = 0; i < it->label_count; i++)
		w += sr_text_w(font.tiny, it->labels[i]) + 2 * NX_DP(SR_SEG_PAD_X_DP);
	return w;
}

static int sr_swatch_d(void) {
	return SCALE1(FONT_TINY);
}

// The row's control; *seg_w is the segments' width when it is SR_SEGMENTS
static SRControl sr_control(SDL_Surface* screen, const SettingItem* item, int* seg_w) {
	if (!item)
		return SR_NONE;
	bool fit = false;
	if (item->type == ITEM_CYCLE && SR_segmentsAllowed(item)) {
		int x, w;
		sr_span(screen ? screen->w : FIXED_WIDTH, item, &x, &w);
		int inner = w - 2 * NX_DP(SETTINGS_ROW_INSET_DP);
		// the name, its "?" when the description is the help card's alone, the gap, the segments (no edit arrows)
		int info = item->desc_in_help && item->desc && item->desc[0] ? NX_DP(SR_INFO_GAP_DP) + SCALE1(FONT_TINY) : 0;
		*seg_w = sr_segments_w(item);
		fit = sr_text_w(font.small, item->name) + info + NX_DP(SR_GAP_DP) + *seg_w <= inner;
	}
	return SR_controlFor(item, fit);
}

SRControl SettingsRows_control(SDL_Surface* screen, const SettingItem* item) {
	int seg_w = 0;
	return sr_control(screen, item, &seg_w);
}

// The widths every row of a page shares, measured once per draw
typedef struct {
	int chevron, arrow; // "›"; "<" (">" is given the same room)
} SRGlyphW;

// One row's layout: its span, its control and how wide it draws, the label column, its height and its description.
typedef struct {
	int x, w;		 // the row (the plate)
	int h;			 // its height
	SRControl ctrl;	 // its control
	int ctrl_w;		 // the control's width (the edit arrows included)
	const char* val; // the value text (stepped, picker, opens, value): val_fit, a copy (get_display may reuse a buffer)
	char val_fit[256];
	int label_x, col_w; // the label column
	bool info;			// the "?" (its description cut)
	int nlines;
	char lines[SR_ROW_LINES][SR_LINE_MAX]; // its description's (SR_DESC_LINES at most), or a paragraph's
} SRRow;

// A row's description as last laid out: measuring it word by word is a page's main drawing cost (an in-game Core
// Options page has 100+ long ones), so a row whose text, width, rule and font are unchanged reuses its lines.
typedef struct {
	Uint32 key; // sr_desc_key of what the lines hold (0: none yet)
	int nlines;
	bool info;
	char lines[SR_DESC_LINES][SR_LINE_MAX];
} SRDescCache;

static Uint32 sr_hash(Uint32 h, const char* s) {
	for (; s && *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	return (h ^ 0xFF) * 16777619u; // a separator: "ab" + "" differs from "a" + "b"
}

static Uint32 sr_desc_key(const SettingItem* it, bool has_card, int col_w) {
	Uint32 h = sr_hash(2166136261u, it->desc);
	h = sr_hash(h, it->desc_short);
	h = (h ^ (Uint32)col_w) * 16777619u;
	h = (h ^ (Uint32)((it->desc_in_help ? 1 : 0) | (has_card ? 2 : 0))) * 16777619u;
	h = (h ^ (Uint32)(uintptr_t)sr_desc_font()) * 16777619u; // the UI font stands in when MiSans is missing
	return h ? h : 1;
}

// The description under the row when it fits there whole. Else the full one is the X card's ("?" by the name) and the
// row shows its short description when that fits, or none. A row whose X does something else (a capture row, a
// binding X clears) has no card: no "?", only the short description or none.
static void sr_layout_desc(const SettingItem* it, SRRow* r) {
	bool has_card = !sr_capture(it) && !it->on_clear;
	bool cut = false;
	if (it->desc && it->desc[0]) {
		if (it->desc_in_help)
			cut = true;
		else {
			r->nlines = sr_desc_lines(it->desc, r->col_w, r->lines, &cut);
			if (cut)
				r->nlines = 0;
		}
	}
	if (!cut)
		return;
	r->info = has_card;
	if (it->desc_short && it->desc_short[0]) {
		bool short_cut = false;
		r->nlines = sr_desc_lines(it->desc_short, r->col_w, r->lines, &short_cut);
		if (short_cut)
			r->nlines = 0; // a short description that doesn't fit either: none
	}
}

// Every row shows its description (at most SR_DESC_LINES lines) under its label, selected or not. dc (may be NULL):
// the row's description as last laid out, reused when unchanged and updated when not.
static void sr_layout(SDL_Surface* screen, const SettingItem* it, SRRow* r, SRDescCache* dc, const SRGlyphW* gw) {
	memset(r, 0, sizeof(*r));
	sr_span(screen->w, it, &r->x, &r->w);
	int inset = NX_DP(SETTINGS_ROW_INSET_DP);
	int inner = r->w - 2 * inset;
	r->label_x = r->x + inset;
	r->h = sr_base_h();
	if (it->type == ITEM_SECTION) {
		r->h = sr_section_h();
		return;
	}
	if (it->type == ITEM_PARAGRAPH) {
		// the text in the description font, the row's full inner width, a bare row's air over and under it
		TTF_Font* df = sr_desc_font();
		bool more = false;
		r->nlines = sr_wrap(df, it->name, inner, r->lines, SR_PARA_LINES, &more);
		r->h = r->nlines * TTF_FontHeight(df) + (sr_base_h() - TTF_FontHeight(font.small));
		return;
	}
	if (it->custom_draw) {
		r->col_w = inner; // the item draws its own line; the description goes under it
	} else {
		int seg_w = 0;
		r->ctrl = sr_control(screen, it, &seg_w);
		const char* v = (r->ctrl == SR_STEPPED || r->ctrl == SR_PICKER || r->ctrl == SR_OPENS || r->ctrl == SR_VALUE)
							? sr_value_text(it)
							: NULL;
		if (v) {
			snprintf(r->val_fit, sizeof(r->val_fit), "%s", v);
			r->val = r->val_fit;
		}
		int fixed = 0; // the control's width past its text
		switch (r->ctrl) {
		case SR_SWITCH:
			fixed = NX_DP(SR_SWITCH_W_DP);
			break;
		case SR_SEGMENTS:
			fixed = seg_w;
			break;
		case SR_STEPPED:
			if (it->type == ITEM_COLOR)
				fixed = sr_swatch_d() + NX_DP(SR_VALUE_GAP_DP);
			break;
		case SR_PICKER:
		case SR_OPENS:
			fixed = gw->chevron + (r->val && r->val[0] ? NX_DP(SR_VALUE_GAP_DP) : 0);
			break;
		default:
			break;
		}
		// a stepped row keeps room for its "<" ">" whether editing or not, so selecting it or entering edit mode
		// never rewraps its description (the row's height stays). Segments take none: the lit one and the edit
		// ring show the change.
		if (r->ctrl == SR_STEPPED)
			fixed += 2 * (gw->arrow + NX_DP(SR_ARROW_GAP_DP));
		int val_w = r->val ? sr_text_w(font.tiny, r->val) : 0;
		// the value takes what the label leaves, at least half the room (up to that the label's width doesn't matter)
		int room = inner - NX_DP(SR_GAP_DP) - fixed;
		if (val_w > 0 && val_w > room / 2) {
			int label_w = sr_text_w(font.small, it->name);
			int cap = room - label_w;
			if (cap < room / 2)
				cap = room / 2;
			if (val_w > cap) {
				char full[sizeof(r->val_fit)];
				snprintf(full, sizeof(full), "%s", r->val_fit);
				GFX_truncateText(font.tiny, full, r->val_fit, sizeof(r->val_fit), cap > 0 ? cap : 0, 0);
				val_w = sr_text_w(font.tiny, r->val);
			}
		}
		r->ctrl_w = fixed + val_w;
		r->col_w = inner - (r->ctrl_w > 0 ? r->ctrl_w + NX_DP(SR_GAP_DP) : 0);
		if (r->col_w < 0)
			r->col_w = 0;
	}
	Uint32 key = dc ? sr_desc_key(it, !sr_capture(it) && !it->on_clear, r->col_w) : 0;
	if (dc && dc->key == key) {
		r->nlines = dc->nlines;
		r->info = dc->info;
		memcpy(r->lines, dc->lines, sizeof(dc->lines));
	} else {
		sr_layout_desc(it, r);
		if (dc) {
			dc->key = key;
			dc->nlines = r->nlines;
			dc->info = r->info;
			memcpy(dc->lines, r->lines, sizeof(dc->lines));
		}
	}
	r->h += r->nlines * TTF_FontHeight(sr_desc_font());
	if (r->ctrl == SR_SEGMENTS) {
		int min_h = sr_seg_h() + 2 * NX_DP(SR_SEG_AIR_DP);
		if (r->h < min_h)
			r->h = min_h;
	}
}

static void sr_draw_switch(SDL_Surface* dst, const SettingItem* it, int x_end, int cy) {
	int w = NX_DP(SR_SWITCH_W_DP), h = NX_DP(SR_SWITCH_H_DP), in = NX_DP(SR_SWITCH_INSET_DP);
	int x = x_end - w, y = cy - h / 2;
	bool on = SR_switchOnIndex((const char* const*)it->labels, it->label_count) == it->current_idx;
	SDL_Color white = {255, 255, 255, 255};
	sr_shape(dst, x, y, w, h, h / 2.0f, 0, on ? sr_rgba(UI_accent(), SR_SWITCH_ON_ALPHA) : sr_rgba(white, SR_SWITCH_OFF_ALPHA));
	int d = h - 2 * in;
	sr_shape(dst, on ? x + w - in - d : x + in, y + in, d, d, d / 2.0f, 0, on ? UI_accent() : white);
}

static void sr_draw_segments(SDL_Surface* dst, const SettingItem* it, int x_end, int cy) {
	int w = sr_segments_w(it), h = sr_seg_h(), in = NX_DP(SR_SEG_INSET_DP);
	int x = x_end - w, y = cy - h / 2;
	SDL_Color white = {255, 255, 255, SR_SEG_RING_ALPHA};
	sr_shape(dst, x, y, w, h, h / 2.0f, SR_DPF(1), white);
	int sx = x + in, sh = h - 2 * in;
	for (int i = 0; i < it->label_count; i++) {
		int tw = sr_text_w(font.tiny, it->labels[i]);
		int sw = tw + 2 * NX_DP(SR_SEG_PAD_X_DP);
		bool lit = i == it->current_idx;
		if (lit)
			sr_shape(dst, sx, y + in, sw, sh, sh / 2.0f, 0, UI_accent());
		sr_text(dst, font.tiny, it->labels[i], lit ? UI_onAccent() : UI_getListTextColor(0), sx + (sw - tw) / 2,
				cy - TTF_FontHeight(font.tiny) / 2);
		sx += sw;
	}
}

// the "›" ending at x_end, centred on cy; returns its left
static int sr_draw_chevron(SDL_Surface* dst, int x_end, int cy) {
	return sr_text_end(dst, sr_chevron_font(), SR_CHEVRON, COLOR_GRAY, x_end, cy);
}

// The control at the row's end (x_end), centred on cy
static void sr_draw_control(SDL_Surface* dst, const SettingItem* it, const SRRow* r, int x_end, int cy, bool editing) {
	SDL_Color text = UI_getListTextColor(0);
	SDL_Color accent = UI_accent();
	int arrow_gap = NX_DP(SR_ARROW_GAP_DP);
	if (editing && r->ctrl == SR_STEPPED) { // "<" at the control's start, ">" at its end, the control between
		sr_text(dst, font.tiny, "<", accent, x_end - r->ctrl_w, cy - TTF_FontHeight(font.tiny) / 2);
		x_end = sr_text_end(dst, font.tiny, ">", accent, x_end, cy) - arrow_gap;
	}
	switch (r->ctrl) {
	case SR_SWITCH:
		sr_draw_switch(dst, it, x_end, cy);
		break;
	case SR_SEGMENTS:
		sr_draw_segments(dst, it, x_end, cy);
		break;
	case SR_STEPPED: {
		int vx = sr_text_end(dst, font.tiny, r->val, text, x_end, cy);
		if (it->type == ITEM_COLOR && it->values && it->current_idx >= 0 && it->current_idx < it->label_count) {
			Uint32 rgb = (Uint32)it->values[it->current_idx];
			int d = sr_swatch_d();
			int sx = vx - NX_DP(SR_VALUE_GAP_DP) - d, sy = cy - d / 2;
			sr_shape(dst, sx, sy, d, d, d / 2.0f, 0, (SDL_Color){(rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255});
			sr_shape(dst, sx, sy, d, d, d / 2.0f, SR_DPF(1), (SDL_Color){255, 255, 255, 255});
		}
		break;
	}
	case SR_PICKER:
	case SR_OPENS: {
		int cx = sr_draw_chevron(dst, x_end, cy);
		if (r->val && r->val[0])
			sr_text_end(dst, font.tiny, r->val, text, cx - NX_DP(SR_VALUE_GAP_DP), cy);
		break;
	}
	case SR_VALUE:
		if (r->val && r->val[0])
			sr_text_end(dst, font.tiny, r->val, text, x_end, cy);
		break;
	default:
		break;
	}
}

// The "?" after the label: a 1.5 dp grey ring the tiny font's size, a "?" in it
static void sr_draw_info(SDL_Surface* dst, int x, int cy) {
	int d = SCALE1(FONT_TINY);
	sr_shape(dst, x, cy - d / 2, d, d, d / 2.0f, SR_DPF(SR_INFO_RING_DP), COLOR_GRAY);
	TTF_Font* f = font.micro ? font.micro : font.tiny;
	int qw = sr_text_w(f, "?");
	sr_text(dst, f, "?", COLOR_GRAY, x + (d - qw) / 2, cy - TTF_FontHeight(f) / 2);
}

static int sr_info_w(void) {
	return NX_DP(SR_INFO_GAP_DP) + SCALE1(FONT_TINY);
}

static void sr_draw_row(SDL_Surface* dst, SettingItem* it, const SRRow* r, int y, bool selected, bool editing) {
	SDL_Color text = UI_getListTextColor(0);
	int base_h = sr_base_h();

	if (it->type == ITEM_SECTION) {
		// sentence case as written, the accent, its foot SR_SECTION_GAP_DP over the row under it
		char fitted[256];
		GFX_truncateText(font.tiny, it->name ? it->name : "", fitted, sizeof(fitted), r->w - 2 * NX_DP(SETTINGS_ROW_INSET_DP),
						 0);
		int ty = y + r->h - NX_DP(SR_SECTION_GAP_DP) - TTF_FontAscent(font.tiny);
		sr_text(dst, font.tiny, fitted, sr_section_color(), r->label_x, ty);
		return;
	}

	if (selected) {
		int rad = NX_DP(SR_PLATE_RADIUS_DP);
		sr_shape(dst, r->x, y, r->w, r->h, rad, 0, sr_rgba(UI_accent(), SR_PLATE_ALPHA));
		if (editing)
			sr_shape(dst, r->x, y, r->w, r->h, rad, SR_DPF(SR_EDIT_RING_DP), sr_rgba(UI_accent(), 255));
	}

	int small_h = TTF_FontHeight(font.small);
	int top_h = r->nlines == 0 && !it->custom_draw ? r->h : base_h;
	int air = (top_h - small_h) / 2;
	int label_cy = y + top_h / 2;

	if (it->type == ITEM_PARAGRAPH) {
		TTF_Font* df = sr_desc_font();
		for (int l = 0; l < r->nlines; l++)
			sr_text(dst, df, r->lines[l], COLOR_GRAY, r->label_x, y + air + l * TTF_FontHeight(df));
		return;
	}

	if (it->custom_draw) {
		it->custom_draw(dst, it, r->x, y, r->w, base_h, selected);
	} else {
		int label_max = r->col_w - (r->info ? sr_info_w() : 0);
		char label[512];
		GFX_truncateText(font.small, it->name ? it->name : "", label, sizeof(label), label_max > 0 ? label_max : 0, 0);
		int lw = sr_text(dst, font.small, label, text, r->label_x, y + air);
		if (r->info)
			sr_draw_info(dst, r->label_x + lw + NX_DP(SR_INFO_GAP_DP), label_cy);
		// the control centred on the row (the label and its description)
		sr_draw_control(dst, it, r, r->x + r->w - NX_DP(SETTINGS_ROW_INSET_DP), y + r->h / 2, editing);
	}

	TTF_Font* df = sr_desc_font();
	int line_h = TTF_FontHeight(df);
	for (int l = 0; l < r->nlines; l++)
		sr_text(dst, df, r->lines[l], COLOR_GRAY, r->label_x, y + air + small_h + l * line_h);
}

int SettingsRows_listTop(SDL_Surface* screen, bool titled) {
	ListLayout layout = UI_calcListLayout(screen);
	return titled ? layout.avail_top + UI_optionsTitleGap(SCALE1(6), NX_DP(2)) : layout.list_y;
}

void SettingsRows_render(SDL_Surface* screen, SettingsPage* page, int top, int bottom, int editing_vis_idx,
						 SDL_Rect* sel_rect_out, bool* info_cut_out) {
	if (sel_rect_out)
		*sel_rect_out = (SDL_Rect){0, 0, 0, 0};
	if (info_cut_out)
		*info_cut_out = false;
	if (!screen || !page)
		return;
	int n = settings_page_visible_count(page);
	int view_h = bottom - top;
	if (n <= 0 || view_h <= 0)
		return;

	int selected = page->selected;
	SettingItem* sel = settings_page_visible_item(page, selected);
	if (!sel || sel->type == ITEM_SECTION)
		selected = -1, sel = NULL; // a page of labels alone draws no selection
	bool editing = sel && editing_vis_idx == selected && sr_value_item(sel);

	// the page's description (row -1, a label the cursor never takes): wrapped in the label column, the full width
	char head[SR_PAGE_DESC_LINES][SR_LINE_MAX];
	int head_n = 0, head_x = 0, head_h = 0;
	TTF_Font* df = sr_desc_font();
	if (page->desc && page->desc[0]) {
		int sx, sw;
		sr_span(screen->w, NULL, &sx, &sw);
		int inset = NX_DP(SETTINGS_ROW_INSET_DP);
		bool more = false;
		head_x = sx + inset;
		head_n = sr_wrap(df, page->desc, sw - 2 * inset, head, SR_PAGE_DESC_LINES, &more);
		if (head_n > 0)
			head_h = head_n * TTF_FontHeight(df) + NX_DP(SR_PAGE_DESC_GAP_DP);
	}
	int hn = head_h > 0 ? 1 : 0; // the arrays' rows: the description first, then the page's

	// every row laid out once (its height grows by its description), kept for drawing
	static SRRow* rows;
	static SRDescCache* descs; // by visible index, across draws
	static int rows_cap;
	if (n > rows_cap) {
		SRRow* grown = realloc(rows, (size_t)n * sizeof(*rows));
		if (!grown)
			return;
		rows = grown;
		SRDescCache* dgrown = realloc(descs, (size_t)n * sizeof(*descs));
		if (!dgrown)
			return;
		memset(dgrown + rows_cap, 0, (size_t)(n - rows_cap) * sizeof(*descs));
		descs = dgrown;
		rows_cap = n;
	}
	SettingItem* its[n]; // the visible rows' items
	int found = 0;
	for (int i = 0; i < page->item_count && found < n; i++)
		if (page->items[i].visible)
			its[found++] = &page->items[i];
	n = found;
	int m = n + hn;
	int ys[m], hs[m];
	bool secs[m];
	SRGlyphW gw = {sr_text_w(sr_chevron_font(), SR_CHEVRON), sr_text_w(font.tiny, "<")};
	int y = 0;
	if (hn) {
		ys[0] = 0, hs[0] = head_h, secs[0] = true;
		y = head_h;
	}
	for (int i = 0; i < n; i++) {
		SettingItem* it = its[i];
		sr_layout(screen, it, &rows[i], &descs[i], &gw);
		bool sec = it->type == ITEM_SECTION;
		if (sec)
			rows[i].h += sr_section_lead(i); // a group label's lead room over it (its label sits at its foot)
		secs[i + hn] = sec;
		hs[i + hn] = rows[i].h;
		ys[i + hn] = y;
		y += rows[i].h;
	}
	int content_h = y;
	int fade_h = NX_DP(SR_FADE_DP);
	int scroll = SR_keepInView(ys, hs, secs, m, selected >= 0 ? selected + hn : -1, page->scroll, view_h, fade_h);
	page->scroll = scroll;

	SDL_Rect old_clip;
	SDL_GetClipRect(screen, &old_clip);
	SDL_Rect area = {0, top, screen->w, view_h};
	SDL_SetClipRect(screen, &area);
	for (int l = 0; l < head_n; l++)
		sr_text(screen, df, head[l], COLOR_GRAY, head_x, top - scroll + l * TTF_FontHeight(df));
	for (int i = 0; i < n; i++) {
		int sy = top + ys[i + hn] - scroll;
		if (sy + rows[i].h <= top || sy >= bottom)
			continue;
		SettingItem* it = its[i];
		bool is_sel = i == selected;
		sr_draw_row(screen, it, &rows[i], sy, is_sel, is_sel && editing);
		if (is_sel) {
			if (sel_rect_out)
				*sel_rect_out = (SDL_Rect){rows[i].x, sy, rows[i].w, rows[i].h};
			if (info_cut_out)
				*info_cut_out = rows[i].info;
		}
	}
	SDL_SetClipRect(screen, &old_clip);

	int max = content_h - view_h;
	UI_renderScrollFades(screen, 0, top, screen->w, view_h, scroll > 0, max > 0 && scroll < max);

	// a status message (e.g. "Scanning for networks...") centred under rows that leave room for it
	if (page->status_msg && page->status_msg[0] && content_h + sr_base_h() <= view_h) {
		int area_y = top + content_h, area_h = bottom - area_y;
		int w = sr_text_w(font.small, page->status_msg);
		sr_text(screen, font.small, page->status_msg, COLOR_GRAY, (screen->w - w) / 2,
				area_y + (area_h - TTF_FontHeight(font.small)) / 2);
	}
}
