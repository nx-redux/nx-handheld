// The cut-out Carousel's rows in dp: the centred one (the box art slot grown into the box and held to a share of the
// width, a Wheel's and a Mix's slot of their own shape, each picture spaced by its drawn width with the Portrait
// cards' gap, scale and taper) and the left-anchored one (each picture in a place of its own shape, the caption past
// the selected one's drawn edge). The main-menu tabs' rows: their slots, fades, counts and names. Pure, host-tested.

#include "cutout_place.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static float clampf(float v, float lo, float hi) {
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

float Cut_slotScale(float box, float caption_h, float item_h) {
	if (item_h <= 0)
		return 1;
	float f = item_h / CUT_SPEC_H;
	float rest = CAR_RING_ROOM + CUT_CAPTION_GAP * f + caption_h;
	float fits = (box - 2 * CUT_SLOT_MARGIN - rest) / item_h;
	return fmaxf(1, fminf(fits, CUT_SLOT_MAX * CUT_SPEC_H / item_h));
}

// The slot's height fit: the slot, its ring room, the caption gap and the reserve fit the box.
static float slotFit(float box, float caption_h) {
	return Car_rowFactor(CUT_SPEC_H, box, CUT_CAPTION_GAP + caption_h);
}

float Cut_captionGap(float box, float caption_h) {
	return CAR_RING_ROOM + CUT_CAPTION_GAP * slotFit(box, caption_h);
}

CutRow Cut_rowPlace(int car_art, float box, float body_w, float caption_h, float usual_caption_h) {
	float f = slotFit(box, caption_h);
	float s = Cut_slotScale(box, caption_h, CUT_SPEC_H * f);
	float w = CUT_SPEC_W * f * s, h = CUT_SPEC_H * f * s;
	// held to a share of the width: a box art fitted in it no wider, and no taller than a placeholder case that wide
	float most = CUT_BOX_MAX_SHARE * body_w;
	if (w > most && w > 0) {
		h = fminf(h, most / CUT_PLACEHOLDER_ASPECT);
		w = most;
	}
	float cap_gap = Cut_captionGap(box, caption_h);
	// a wide picture's slot at a card's size: its caption gap is wider than a card's, counted in the reserve so the
	// block keeps its margins
	float more = fmaxf(0, cap_gap - CAR_CAPTION_GAP);
	if (car_art == CAROUSEL_ART_WHEEL) {
		w = Car_gamePlace(box, body_w, CAR_ASPECT_LANDSCAPE, caption_h + more, usual_caption_h + more).g.w;
		h = w / CUT_WHEEL_ASPECT;
	} else if (car_art == CAROUSEL_ART_MIX) {
		h = Car_gamePlace(box, body_w, 1, caption_h + more, usual_caption_h + more).g.h;
		w = h * CUT_MIX_ASPECT;
	}
	// spaced and stepped as the Portrait cards, so switching Art type between the two keeps the row's rhythm
	CarGeom p = Car_gamePlace(box, body_w, CAR_ASPECT_PORTRAIT, caption_h, usual_caption_h).g;
	CutRow r = {{w, h, p.scale, p.gap, p.taper}, h, cap_gap};
	return r;
}

float Cut_kindAspect(int car_art) {
	switch (car_art) {
	case CAROUSEL_ART_BOX2D:
		return CUT_PLACEHOLDER_ASPECT;
	case CAROUSEL_ART_WHEEL:
		return CUT_WHEEL_ASPECT;
	case CAROUSEL_ART_MIX:
		return CUT_MIX_ASPECT;
	default:
		return CUT_BOX3D_ASPECT;
	}
}

float Cut_drawnW(float slot_w, float slot_h, float aspect) {
	return aspect <= 0 ? slot_w : fminf(slot_w, slot_h * aspect);
}

float Cut_statAspect(int car_art) {
	// a square of a Wheel slot's height leaves a stat card's words too small to read
	return car_art == CAROUSEL_ART_WHEEL ? CAR_ASPECT_LANDSCAPE : 1;
}

// Item i's centre with the selection resting on k.
static float restDx(const CarGeom* g, int k, int i, const float* widths) {
	if (i == k)
		return 0;
	int dir = i > k ? 1 : -1;
	float x = widths[k] / 2 + g->gap;
	for (int j = k + dir; j != i; j += dir)
		x += widths[j] * Car_sideScale(g, (float)abs(j - k)) + g->gap;
	return dir * (x + widths[i] * Car_sideScale(g, (float)abs(i - k)) / 2);
}

float Cut_dx(const CarGeom* g, int i, float pos, const float* widths, int n) {
	if (n <= 1 || i < 0 || i >= n)
		return (i - pos) * ((n > 0 ? widths[0] : g->w) * g->scale + g->gap);
	int k0 = (int)clampf(floorf(pos), 0, n - 2);
	float f = pos - k0;
	return (1 - f) * restDx(g, k0, i, widths) + f * restDx(g, k0 + 1, i, widths);
}

float Cut_reach(const CarGeom* g, const float* widths, int n, float half_w) {
	CarGeom narrowest = *g;
	for (int i = 0; i < n; i++)
		narrowest.w = i == 0 ? widths[0] : fminf(narrowest.w, widths[i]);
	return Car_reach(&narrowest, half_w);
}

// A side item's alpha d steps out, before the last step's fade.
static float receded(float d) {
	return fmaxf(0.2f, 0.5f - 0.12f * (d - 1));
}

float Cut_alpha(float d, float reach) {
	d = fabsf(d);
	if (d >= reach)
		return 0;
	if (d <= 1)
		return 1 - 0.5f * d;
	if (d <= reach - 1)
		return receded(d);
	return receded(reach - 1) * (reach - d);
}

float Cut_saturation(float d) {
	return fmaxf(0, 1 - fabsf(d));
}

float Cut_selTop(float box, float row_h, float cap_gap, float drawn_caption_h) {
	float under = drawn_caption_h > 0 ? cap_gap + drawn_caption_h : 0;
	float top = fmaxf((box - row_h - under) / 2, fminf(CAR_RING_ROOM, (box - row_h) / 2));
	return top + CAR_BLOCK_DROP;
}

CarLeft Cut_leftPlace(int car_art, float box, float body_w, float inset, float name_h, float row_h, float over_h) {
	float aspect = Cut_kindAspect(car_art);
	if (car_art == CAROUSEL_ART_MIX)
		return Car_leftPlace(box, body_w, aspect, inset, inset, name_h, row_h, 1, CAR_LEFT_MIX_SIDE_MIN, over_h);
	return Car_leftPlace(box, body_w, aspect, inset, inset, name_h, row_h, CAR_LEFT_CUTOUT_SHARE, CAR_LEFT_SIDE_MIN,
						 over_h);
}

void CarLeft_cutOutSize(const CarLeft* l, float aspect, float* w, float* h) {
	Car_cardInRoom(l->room_w, l->sel_h, aspect, w, h);
}

float CarLeft_cutOutCaptionLeft(const CarLeft* l, float sel_w) {
	return l->under ? l->caption_left : l->left + sel_w + CAR_LEFT_FIRST_GAP;
}

// Cut-out i's left edge with the selection resting on k.
static float restLeft(const CarLeft* l, int k, int i, const float* widths) {
	float x = l->left;
	if (i > k) {
		x += widths[k] + CAR_LEFT_FIRST_GAP;
		for (int j = k + 1; j < i; j++)
			x += widths[j] * l->side + CAR_LEFT_SIDE_GAP;
	} else {
		for (int j = k - 1; j >= i; j--)
			x -= widths[j] * l->side + CAR_LEFT_SIDE_GAP;
	}
	return x;
}

float CarLeft_cutOutLeft(const CarLeft* l, int i, float pos, const float* widths, int n) {
	if (n <= 1 || i < 0 || i >= n)
		return CarLeft_itemLeft(l, i - pos);
	int k0 = (int)clampf(floorf(pos), 0, n - 2);
	float f = pos - k0;
	return (1 - f) * restLeft(l, k0, i, widths) + f * restLeft(l, k0 + 1, i, widths);
}

float CarLeft_cutOutTop(const CarLeft* l, float d, float h) {
	return CarLeft_selBottom(l) - h * CarLeft_scale(l, d);
}

bool CarLeft_cutOutVisible(const CarLeft* l, int i, float pos, const float* widths, int n) {
	float x = CarLeft_cutOutLeft(l, i, pos, widths, n);
	float w = i >= 0 && i < n ? widths[i] : l->sel_w;
	return x + w * CarLeft_scale(l, i - pos) > 0 && x < l->body_w;
}

bool CarLeft_cutOutMoreAfter(const CarLeft* l, float at, const float* widths, int n) {
	if (n <= 0)
		return false;
	int last = n - 1;
	return CarLeft_cutOutLeft(l, last, at, widths, n) + widths[last] * CarLeft_scale(l, last - at) > l->body_w;
}

bool CarLeft_cutOutMoreBefore(const CarLeft* l, float at, const float* widths, int n) {
	return n > 0 && CarLeft_cutOutLeft(l, 0, at, widths, n) < 0;
}

float CarLeft_cutOutReach(const CarLeft* l, float narrowest) {
	CarLeft c = *l;
	c.sel_w = fminf(c.sel_w, narrowest);
	return CarLeft_reach(&c);
}

CutMenuRow Cut_menuRow(CutMenuSlot slot, float box, float body_w, bool small) {
	CarGeom g;
	float full_w;
	if (slot == CUT_MENU_LOGO) {
		float f = Car_rowFactor(CUT_LOGO_SPEC_H * CUT_LOGO_SELECTED, box, 0);
		float h = CUT_LOGO_SPEC_H * CUT_LOGO_SELECTED * f;
		// the slot, its pad and the gap shrink together, so the pad leaves the neighbours room on a narrow body
		float fit = h > 0 && body_w > 0 ? fminf(1, CUT_PAD_MAX_SHARE * body_w / (CUT_PAD_W_K * h)) : 1;
		if (small)
			fit *= CUT_SMALL_CONSOLE;
		g = (CarGeom){CUT_LOGO_SPEC_W * CUT_LOGO_SELECTED * f * fit, h * fit, CUT_LOGO_SIDE / CUT_LOGO_SELECTED,
					  CUT_LOGO_GAP * f * fit, 1};
		full_w = CUT_LOGO_SPEC_W;
	} else {
		bool coll = slot == CUT_MENU_COLLECTION;
		float f = Car_rowFactor(CUT_MENU_SLOT_H, box, 0);
		full_w = coll ? CUT_COLL_W : CUT_TOOL_W;
		g = (CarGeom){full_w * f, CUT_MENU_SLOT_H * f, coll ? CUT_COLL_SIDE : CUT_TOOL_SIDE,
					  CUT_MENU_SLOT_GAP * CUT_CONTENT_GAP_K * f, 1};
	}
	CutMenuRow r = {g, fminf(1, g.w / full_w), fmaxf(CAR_RING_ROOM, (box - g.h - CAR_RING_ROOM) / 2), 0};
	r.centre = r.row_top + g.h / 2;
	return r;
}

float Cut_menuAlpha(float d) {
	d = fabsf(d);
	if (d <= 1)
		return 1 - (1 - CUT_MENU_FIRST_ALPHA) * d;
	if (d <= 2)
		return CUT_MENU_FIRST_ALPHA - (CUT_MENU_FIRST_ALPHA - CUT_MENU_FAR_ALPHA) * (d - 1);
	if (d <= 3)
		return CUT_MENU_FAR_ALPHA;
	return fmaxf(0, CUT_MENU_FAR_ALPHA * (CUT_MENU_REACH - d));
}

float Cut_menuItemAlpha(CutMenuSlot slot, float d) {
	return slot == CUT_MENU_TOOL ? Cut_alpha(d, CUT_MENU_REACH) : Cut_menuAlpha(d);
}

float Cut_countGrowth(float scale) {
	return scale <= 0 ? 1 : fmaxf(1, CUT_COUNT_MIN_DP / CUT_COUNT_DP / scale);
}

float Cut_countScale(float scale) {
	return scale * Cut_countGrowth(scale);
}

float Cut_countRoom(float scale, float line_h) {
	return line_h <= 0 ? 0 : CUT_COUNT_UNDER_LOGO * scale + line_h * Cut_countScale(scale);
}

float Cut_logoDrawnH(float slot_w, float slot_h, float aspect) {
	return aspect <= 0 ? slot_h / 2 : fminf(slot_h, slot_w / aspect);
}

float Cut_logoCountTop(float drawn_h, float scale) {
	return (drawn_h / 2 + CUT_COUNT_UNDER_LOGO) * scale;
}

float Cut_collNameDp(float word_w, float avail, float k) {
	float full = CUT_COLL_NAME_DP * k;
	float room = avail - CUT_COLL_FIT_MARGIN;
	if (word_w <= room || word_w <= 0)
		return full;
	return fmaxf(full * room / word_w, CUT_COLL_NAME_MIN_DP * k);
}

float Cut_toolNameDp(float slot_w, float k) {
	return fminf(CUT_TOOL_NAME_DP * k, (slot_w - 2 * CUT_NAME_PAD) / CUT_TOOL_LONGEST_EM);
}

float Cut_contentW(float a, float b, float slot_w) {
	return fminf(slot_w, fmaxf(a, b) + 2 * CUT_NAME_PAD);
}

CutPadBox Cut_padBox(float slot_h) {
	CutPadBox b = {slot_h * CUT_PAD_W_K, slot_h * CUT_PAD_H_K};
	return b;
}

const char* Cut_toolLines(const char* name) {
	// the tiles' two lines: one word the breaker cannot split, and a name that would otherwise keep one line
	if (!name)
		return NULL;
	if (!strcmp(name, "RetroAchievements"))
		return "Retro\nAchievements";
	if (!strcmp(name, "Cheats & Patches"))
		return "Cheats &\nPatches";
	return NULL;
}

#define CUT_TEXT_MAX 512 // a slot name's longest, bytes: past it the line is cut anyway

static bool isGap(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool isContinuation(char c) {
	return ((unsigned char)c & 0xC0) == 0x80;
}

// The first n bytes of s (up to its end) into out, trimmed, each run of spaces one space; past CUT_TEXT_MAX - 1 bytes
// cut on a character's start.
static void squeeze(const char* s, size_t n, char* out) {
	size_t o = 0;
	bool gap = false;
	for (size_t i = 0; i < n && s[i]; i++) {
		if (isGap(s[i])) {
			gap = o > 0;
			continue;
		}
		if (o + (gap ? 2 : 1) >= CUT_TEXT_MAX) {
			// the last character is cut short: drop what of it was copied (after a space nothing of it was: a stray
			// continuation byte there is malformed input, and the word before it stays whole)
			if (!gap && isContinuation(s[i])) {
				while (o > 0 && isContinuation(out[o - 1]))
					o--;
				if (o > 0)
					o--; // its lead byte
				while (o > 0 && out[o - 1] == ' ')
					o--;
			}
			break;
		}
		if (gap)
			out[o++] = ' ';
		gap = false;
		out[o++] = s[i];
	}
	out[o] = 0;
}

// s into a line, cut to 255 bytes on a character's start.
static void putLine(char line[256], const char* s) {
	size_t n = strlen(s);
	if (n > 255) {
		n = 255;
		while (n > 0 && isContinuation(s[n]))
			n--;
	}
	memcpy(line, s, n);
	line[n] = 0;
}

// The most words from p that fit max_w, at least one: the bytes to its break (p has a space).
static size_t fillWords(const char* p, int max_w, int (*measure)(const char*, void*), void* ctx) {
	char head[CUT_TEXT_MAX];
	size_t at = (size_t)(strchr(p, ' ') - p);
	for (const char* sp = strchr(p + at + 1, ' '); sp; sp = strchr(sp + 1, ' ')) {
		memcpy(head, p, (size_t)(sp - p));
		head[sp - p] = 0;
		if (measure(head, ctx) > max_w)
			break;
		at = (size_t)(sp - p);
	}
	return at;
}

// p's bytes [a, b) into a line.
static void putSpan(char line[256], const char* p, size_t a, size_t b) {
	char part[CUT_TEXT_MAX];
	memcpy(part, p + a, b - a);
	part[b - a] = 0;
	putLine(line, part);
}

// text into at most max_lines (1 to CUT_LINES_MAX) lines from lines[0], as Cut_balancedLines.
static int breakLines(const char* text, int max_w, int (*measure)(const char*, void*), void* ctx,
					  char (*lines)[256], int max_lines) {
	char all[CUT_TEXT_MAX], head[CUT_TEXT_MAX];
	const char* forced = max_lines > 1 ? strchr(text, '\n') : NULL;
	if (forced) { // its first line, the rest broken on the lines left (moved up when the first is empty)
		squeeze(text, (size_t)(forced - text), head);
		int n = *head ? 1 : 0;
		if (n)
			putLine(lines[0], head);
		return n + breakLines(forced + 1, max_w, measure, ctx, lines + n, max_lines - n);
	}
	squeeze(text, SIZE_MAX, all);
	if (!*all)
		return 0;
	if (max_lines == 1 || !strchr(all, ' ') || measure(all, ctx) <= max_w) {
		putLine(lines[0], all);
		return 1;
	}
	// two lines: each break is at a space, the even split that fits
	size_t best = 0;
	int best_long = 0, best_diff = 0;
	for (const char* sp = strchr(all, ' '); sp; sp = strchr(sp + 1, ' ')) {
		size_t at = (size_t)(sp - all);
		memcpy(head, all, at);
		head[at] = 0;
		int w1 = measure(head, ctx), w2 = measure(sp + 1, ctx);
		if (w1 > max_w || w2 > max_w)
			continue;
		int longer = w1 > w2 ? w1 : w2, diff = abs(w1 - w2);
		if (!best || longer < best_long || (longer == best_long && diff < best_diff)) {
			best = at;
			best_long = longer;
			best_diff = diff;
		}
	}
	if (best) {
		putSpan(lines[0], all, 0, best);
		putLine(lines[1], all + best + 1);
		return 2;
	}
	// three lines: the pair of breaks that fits, the longest line shortest, then the least spread
	size_t best_a = 0, best_b = 0;
	int best_spread = 0;
	for (const char* sa = max_lines > 2 ? strchr(all, ' ') : NULL; sa; sa = strchr(sa + 1, ' ')) {
		size_t a = (size_t)(sa - all);
		memcpy(head, all, a);
		head[a] = 0;
		int w1 = measure(head, ctx);
		if (w1 > max_w)
			break;
		for (const char* sb = strchr(sa + 1, ' '); sb; sb = strchr(sb + 1, ' ')) {
			size_t b = (size_t)(sb - all);
			memcpy(head, sa + 1, b - a - 1);
			head[b - a - 1] = 0;
			int w2 = measure(head, ctx);
			if (w2 > max_w)
				break;
			int w3 = measure(sb + 1, ctx);
			if (w3 > max_w)
				continue;
			int longest = w1, least = w1;
			longest = w2 > longest ? w2 : longest, least = w2 < least ? w2 : least;
			longest = w3 > longest ? w3 : longest, least = w3 < least ? w3 : least;
			if (!best_a || longest < best_long || (longest == best_long && longest - least < best_spread)) {
				best_a = a, best_b = b;
				best_long = longest;
				best_spread = longest - least;
			}
		}
	}
	if (best_a) {
		putSpan(lines[0], all, 0, best_a);
		putSpan(lines[1], all, best_a + 1, best_b);
		putLine(lines[2], all + best_b + 1);
		return 3;
	}
	// no split fits: each line but the last as many words as fit, the last the rest
	const char* p = all;
	int n = 0;
	while (n < max_lines - 1 && strchr(p, ' ') && measure(p, ctx) > max_w) {
		size_t at = fillWords(p, max_w, measure, ctx);
		putSpan(lines[n++], p, 0, at);
		p += at + 1;
	}
	putLine(lines[n++], p);
	return n;
}

int Cut_balancedLines(const char* text, int max_w, int (*measure)(const char*, void*), void* ctx,
					  char lines[CUT_LINES_MAX][256], int max_lines) {
	for (int i = 0; i < CUT_LINES_MAX; i++)
		lines[i][0] = 0;
	if (!text || max_lines < 1)
		return 0;
	return breakLines(text, max_w, measure, ctx, lines, max_lines < CUT_LINES_MAX ? max_lines : CUT_LINES_MAX);
}
