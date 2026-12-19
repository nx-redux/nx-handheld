// stack_model.c — the Vertical orientation's stack geometry (dp) and d-pad rules. SDL-free.
#include "stack_model.h"
#include <math.h>

static float minf(float a, float b) {
	return a < b ? a : b;
}
static float maxf(float a, float b) {
	return a > b ? a : b;
}

static float clampf(float v, float lo, float hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

static float jsRound(float v) {
	return floorf(v + 0.5f);
}

// The item from want and its shape ar at the body's left, its caption past it.
static StackGeom side(float body_w, float gutter, float want, float ar, float scale, float gap) {
	float h = jsRound(want), w = jsRound(h * ar);
	float margin = maxf(gutter, jsRound(STACK_SIDE_MARGIN_SHARE * body_w));
	float most = body_w - STACK_CAPTION_MIN_DP - 2 * margin - STACK_SIDE_CAP_GAP_DP;
	if (w > most) {
		w = maxf(1, floorf(most));
		h = jsRound(w / ar);
	}
	float x = margin + w / 2;
	return (StackGeom){w, h, x, x + w / 2 + STACK_SIDE_CAP_GAP_DP, margin, scale, gap};
}

static StackGeom aligned(StackGeom g, float body_w, bool right) {
	if (right) {
		float cap_x = g.cap_x;
		g.cx = body_w - g.cx;
		g.cap_x = g.cap_right;
		g.cap_right = cap_x;
	}
	return g;
}

StackGeom Stack_carouselGeom(float body_w, float box, float gutter, float aspect, bool right) {
	float want = clampf(STACK_TILE_SHARE * box, STACK_TILE_MIN, CAR_SPEC_H);
	StackGeom g = side(body_w, gutter, want, CAR_ASPECT_WIDE, CAR_SPEC_SCALE, CAR_SPEC_GAP);
	if (aspect > 0) {
		float w, h;
		Car_cardInRoom(g.w, g.h, aspect, &w, &h);
		g = side(body_w, gutter, h, aspect, CAR_SPEC_SCALE, CAR_SPEC_GAP);
	}
	return aligned(g, body_w, right);
}

#define STACK_CUT_SCALE 0.5f
#define STACK_CUT_GAP 16.0f
#define STACK_RIGHT_CAPTION_KEEP 0.4f // Right: the box margin only while the caption keeps this of its mirrored width

StackGeom Stack_boxGeom(float body_w, float box, float gutter, bool wide, bool right) {
	float column = Stack_carouselGeom(body_w, box, gutter, 0, false).w;
	float height = clampf(STACK_BOX_SHARE * box, STACK_BOX_MIN, STACK_BOX_MAX);
	float want = wide ? height : minf(height, CUT_BOX_MAX_SHARE * body_w / STACK_BOX_AR);
	float ar = wide ? maxf(STACK_BOX_AR, column / jsRound(want)) : STACK_BOX_AR;
	StackGeom left = side(body_w, gutter, want, ar, STACK_CUT_SCALE, STACK_CUT_GAP);
	StackGeom g = aligned(left, body_w, right);
	if (right && !wide) {
		float box_left = left.cx - minf(left.w, left.h * CUT_PLACEHOLDER_ASPECT) / 2;
		float mirrored = body_w - g.cap_right - g.cap_x;
		if (body_w - g.cap_right - box_left >= STACK_RIGHT_CAPTION_KEEP * mirrored)
			g.cap_x = box_left;
	}
	return g;
}

StackGeom Stack_wheelGeom(float body_w, float box, float gutter, bool right) {
	float column = Stack_carouselGeom(body_w, box, gutter, CAR_ASPECT_LANDSCAPE, false).w;
	StackGeom g = side(body_w, gutter, column / CUT_WHEEL_ASPECT, CUT_WHEEL_ASPECT, STACK_CUT_SCALE, STACK_CUT_GAP);
	return aligned(g, body_w, right);
}

float Stack_steps(const StackSizes* s, int count, float pos, float sel_y, float top, float bottom,
				  float (*dy)(int i, void* ctx), void* ctx) {
	if (count <= 1 || !(bottom > top))
		return STACK_HIDE_D;
	int k = (int)clampf(floorf(pos + 0.5f), 0, count - 1);
	int n = 1;
	for (; n < STACK_MAX_STEPS; n++) {
		float half = s->item_h * Stack_item(s, (float)n, 0).scale / 2;
		float up = sel_y + (dy ? dy(k - n, ctx) : Stack_item(s, (float)(k - n), pos).dy);
		float down = sel_y + (dy ? dy(k + n, ctx) : Stack_item(s, (float)(k + n), pos).dy);
		if (!(up + half > top || down - half < bottom))
			break;
	}
	return maxf(STACK_HIDE_D, n + 1.0f);
}

void Stack_visibleRange(const StackSizes* s, int n, float pos, float reach, float sel_y, float top, float bottom,
						float (*dy)(int i, void* ctx), StackExtentFn extent, void* ctx, int* first, int* last) {
	Car_window(pos, n, reach, first, last);
	for (int end = 0; end < 2; end++) {
		while (*first <= *last) {
			int i = end == 0 ? *first : *last;
			StackItem it = Stack_item(s, (float)i, pos);
			float cy = sel_y + (dy ? dy(i, ctx) : it.dy), up, down;
			extent(i, it.scale, ctx, &up, &down);
			if (cy + down > top && cy - up < bottom)
				break;
			if (end == 0)
				(*first)++;
			else
				(*last)--;
		}
	}
}

float Stack_cutDy(const StackSizes* s, const float* h, int n, int i, float pos) {
	if (!h || i < 0 || i >= n)
		return Stack_item(s, (float)i, pos).dy;
	CarGeom g = {s->item_h, s->item_w, s->scale, s->gap, 1.0f}; // the cut-out row's spacing on end
	return Cut_dx(&g, i, pos, h, n);
}

int Stack_captionY(int cy, int h, int body_top, int body_h) {
	int y = cy - h / 2;
	if (y + h > body_top + body_h)
		y = body_top + body_h - h;
	if (y < body_top)
		y = body_top;
	return y;
}

float Stack_cardAlpha(float d, float reach) {
	d = fabsf(d);
	if (d >= reach)
		return 0;
	return d <= reach - 1 ? 1.0f : reach - d;
}

float Stack_selectionY(float body_h, float cap) {
	return body_h / 2 - cap / 2;
}

StackItem Stack_item(const StackSizes* s, float index, float pos) {
	StackItem it;
	float diff = index - pos, d = fabsf(diff), t = minf(d, 1.0f);
	float first = s->item_h / 2 + s->gap + s->item_h * s->scale / 2;
	float off = t * first + maxf(0.0f, d - 1) * (s->item_h * s->scale + s->gap);
	it.dy = diff < 0 ? -off : off + s->cap * t; // below the selection: the cap's room too, eased in over a step
	it.scale = 1 + (s->scale - 1) * t;
	it.d = d;
	it.visible = d < STACK_HIDE_D;
	return it;
}

StackSizes Stack_consoleSizes(float box, float body_w, bool small, float line_h) {
	CutMenuRow r = Cut_menuRow(CUT_MENU_LOGO, box, body_w, small);
	float w = maxf(0.0f, minf(r.g.w, body_w - 2 * STACK_GUTTER_DP));
	return (StackSizes){w, r.g.h, STACK_MENU_SCALE, STACK_MENU_GAP, Cut_countRoom(1.0f, line_h),
						minf(1.0f, w / CUT_LOGO_SPEC_W)};
}

StackReach Stack_logoReach(float drawn_h, float line_h) {
	return (StackReach){drawn_h / 2, drawn_h / 2, line_h, 0, 0};
}

StackReach Stack_slotReach(float slot_h) {
	return (StackReach){slot_h / 2, slot_h / 2, 0, 0, 0};
}

float Stack_reachUp(const StackReach* r, float scale) {
	return r->up * scale;
}

float Stack_reachDown(const StackReach* r, float scale) {
	return r->down * scale + Cut_countRoom(scale, r->line);
}

float Stack_padDy(const StackReach* r) {
	return (Stack_reachDown(r, 1.0f) - Stack_reachUp(r, 1.0f)) / 2;
}

StackReach Stack_withPad(StackReach r, float pad_h) {
	float dy = Stack_padDy(&r);
	r.pad_up = pad_h / 2 - dy + PAD_CLEAR_DP;
	r.pad_down = pad_h / 2 + dy + PAD_CLEAR_DP;
	return r;
}

// An item's reach up / down in the step to its neighbour: the selection's at full size (or its pad's, further), a side
// item's at scale (a side item never shows its pad).
static float reachUpIn(const StackReach* r, bool selected, float scale) {
	return selected ? maxf(Stack_reachUp(r, 1.0f), r->pad_up) : Stack_reachUp(r, scale);
}
static float reachDownIn(const StackReach* r, bool selected, float scale) {
	return selected ? maxf(Stack_reachDown(r, 1.0f), r->pad_down) : Stack_reachDown(r, scale);
}

float Stack_centreAt(int j, int k, float scale, float gap, StackReachFn reach, void* ctx) {
	StackReach cur = reach(k, ctx);
	float y = -Stack_padDy(&cur); // the selection's mark and count centred as one block
	for (int m = k; m < j; m++) {
		StackReach next = reach(m + 1, ctx);
		y += reachDownIn(&cur, m == k, scale) + gap + reachUpIn(&next, false, scale);
		cur = next;
	}
	for (int m = k; m > j; m--) {
		StackReach prev = reach(m - 1, ctx);
		y -= reachUpIn(&cur, m == k, scale) + gap + reachDownIn(&prev, false, scale);
		cur = prev;
	}
	return y;
}

float Stack_reachDy(int i, float pos, int n, const StackSizes* s, StackReachFn reach, void* ctx) {
	float base = s->cap / 2;
	if (n <= 1)
		return base + Stack_centreAt(i, 0, s->scale, s->gap, reach, ctx);
	int k = (int)clampf(floorf(pos), 0, (float)(n - 2));
	float f = pos - k;
	float a = Stack_centreAt(i, k, s->scale, s->gap, reach, ctx);
	float b = Stack_centreAt(i, k + 1, s->scale, s->gap, reach, ctx);
	return base + a + (b - a) * f;
}

float Stack_edgeAlpha(float y, float body_h, float fade) {
	if (!(fade > 0))
		return 1.0f;
	float a = clampf(minf(y, body_h - y) / fade, 0, 1);
	return a * a * (3 - 2 * a); // smoothstep: no line where the fade starts or ends
}

int Stack_round(float v) {
	return (int)floorf(v + 0.5f);
}

StackNav Stack_navigate(int n, int sel, StackKey key, bool fresh, bool main_menu) {
	StackNav nav = {STACK_NAV_NONE, sel, 0};
	if (n <= 0) {
		nav.sel = 0;
		if (main_menu && fresh && (key == STACK_KEY_LEFT || key == STACK_KEY_RIGHT))
			nav.action = STACK_NAV_SWITCH_TAB, nav.dir = key == STACK_KEY_LEFT ? -1 : 1;
		return nav;
	}
	if (sel < 0)
		sel = 0;
	if (sel > n - 1)
		sel = n - 1;
	nav.sel = sel;
	switch (key) {
	case STACK_KEY_UP:
		if (sel > 0)
			nav.action = STACK_NAV_MOVE, nav.sel = sel - 1;
		else if (fresh && n > 1) // the first item: a fresh press wraps to the last (as the List)
			nav.action = STACK_NAV_MOVE, nav.sel = n - 1;
		break;
	case STACK_KEY_DOWN:
		if (sel < n - 1)
			nav.action = STACK_NAV_MOVE, nav.sel = sel + 1;
		else if (fresh && n > 1) // the last item: a fresh press wraps to the first
			nav.action = STACK_NAV_MOVE, nav.sel = 0;
		break;
	case STACK_KEY_LEFT:
	case STACK_KEY_RIGHT:
		if (main_menu && fresh)
			nav.action = STACK_NAV_SWITCH_TAB, nav.dir = key == STACK_KEY_LEFT ? -1 : 1;
		break;
	}
	return nav;
}
