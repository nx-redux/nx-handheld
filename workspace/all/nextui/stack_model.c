// stack_model.c — the Vertical orientation's stack geometry (dp) and d-pad rules (LIST-LAYOUT §8f.2–3). SDL-free.
#include "stack_model.h"
#include "row_model.h"
#include <math.h>

static float minf(float a, float b) {
	return a < b ? a : b;
}
static float maxf(float a, float b) {
	return a > b ? a : b;
}

StackSizes Stack_mainSizes(StackKind k, float body_w) {
	StackSizes s = {0, 0, 0.5f, 0, 0};
	switch (k) {
	case STACK_MAIN_CONSOLES: { // by the screen alone (u = body_w / 960 dp, px independent of the UI scale)
		float u = body_w / 960.0f;
		// the gap never under 16 dp: the "N games" line under each logo is UI-scale text and needs that room
		s.item_w = 490 * u, s.item_h = 149 * u, s.gap = maxf(30 * u, 16), s.cap = 26, s.side_alpha = ROW_LOGO_SIDE_ALPHA;
		break;
	}
	case STACK_MAIN_COLLECTIONS:
		s.item_w = 400, s.item_h = 100, s.gap = 14;
		break;
	default:																							// Tools
		s.item_w = 150, s.item_h = 140, s.scale = 0.6f, s.gap = 10, s.side_alpha = ROW_LOGO_SIDE_ALPHA; // as Consoles
		break;
	}
	s.item_w = maxf(0.0f, minf(s.item_w, body_w - 2 * STACK_GUTTER_DP));
	return s;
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

float Stack_cardAlpha(float d, float reach) {
	d = fabsf(d);
	if (d >= reach)
		return 0;
	return d <= reach - 1 ? 1.0f : reach - d;
}

float Stack_selectionY(float body_h, float cap) {
	return body_h / 2 - cap / 2;
}

void Stack_padExtra(const StackSizes* s, float pad_h, float off, float clear, float* up, float* down) {
	*up = maxf(0.0f, pad_h / 2 - off + clear - s->item_h / 2);
	*down = maxf(0.0f, pad_h / 2 + off + clear - (s->item_h / 2 + s->cap));
}

StackItem Stack_item(const StackSizes* s, float index, float pos) {
	StackItem it;
	float diff = index - pos, d = fabsf(diff), t = minf(d, 1.0f);
	float first = s->item_h / 2 + (diff < 0 ? s->extra_up : s->extra_down) + s->gap + s->item_h * s->scale / 2;
	float off = t * first + maxf(0.0f, d - 1) * (s->item_h * s->scale + s->gap);
	it.dy = diff < 0 ? -off : off + s->cap * t; // below the selection: the cap's room too, eased in over a step
	it.scale = 1 + (s->scale - 1) * t;
	it.alpha = Row_slotAlpha(d);
	if (s->side_alpha > 0) // Consoles: its neighbours a step dimmer than the curve, as the horizontal Carousel's
		it.alpha *= 1 - (1 - s->side_alpha) * t;
	it.d = d;
	it.visible = d < STACK_HIDE_D;
	return it;
}

static bool inBody(const StackSizes* s, float index, float pos, float body_h, float above, float below) {
	StackItem it = Stack_item(s, index, pos);
	if (!it.visible)
		return false;
	float cy = Stack_selectionY(body_h, s->cap) + it.dy, half = s->item_h * it.scale / 2;
	return cy + half > -above && cy - half < body_h + below;
}

void Stack_visibleRange(const StackSizes* s, int n, float pos, float body_h, int* first, int* last) {
	Stack_visibleRangeIn(s, n, pos, body_h, 0, 0, first, last);
}

void Stack_visibleRangeIn(const StackSizes* s, int n, float pos, float body_h, float above, float below, int* first,
						  int* last) {
	*first = 0;
	*last = -1;
	if (n <= 0)
		return;
	// the candidates (d < 4), then trimmed from both ends to what reaches the body (offsets grow with the distance)
	int f, l;
	Row_visibleRange(n, pos, &f, &l);
	while (f <= l && !inBody(s, (float)f, pos, body_h, above, below))
		f++;
	while (l >= f && !inBody(s, (float)l, pos, body_h, above, below))
		l--;
	if (f > l)
		return;
	*first = f;
	*last = l;
}

StackCount Stack_countOn(float item_cy, float item_scale, float drawn_h, float gap, float d) {
	StackCount c;
	c.scale = item_scale;
	c.top = item_cy + (drawn_h / 2 + gap) * item_scale;
	d = fabsf(d);
	c.alpha = d < 1 ? 1 - d : 0.0f;
	return c;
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
