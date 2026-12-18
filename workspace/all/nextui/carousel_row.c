// A game row across the screen in dp, a game list's Carousel row and Home's alike: its place, a card's rect, a
// cut-out's size and view test, the caption's place. Pure, host-tested.

#include "carousel_row.h"

#include "../common/nx_edge.h"

#include <math.h>
#include <string.h>

// dp as px, rounded half up (floored, as View_dpPx).
static int dpPx(float dp, float pd) {
	return (int)floorf(dp * pd + 0.5f);
}

void CarRow_place(CarRowGeo* c, int art, bool cut, float box, float body_w, bool left, CarText text, float name_h,
				  float row_h, bool over_line) {
	memset(c, 0, sizeof(*c));
	c->box = box;
	c->art = art;
	c->cut = cut;
	c->left = left;
	c->text = text;
	c->name_h = name_h;
	c->row_h = row_h;
	c->over_h = over_line ? row_h + CAR_ROW_GAP : 0;
	// the line over the name is room kept in the caption's head, as the name's
	float head = c->name_h + c->over_h;
	if (cut) {
		c->aspect = Cut_kindAspect(art);
		if (left)
			c->lp = Cut_leftPlace(art, box, body_w, NX_EDGE_DP, c->name_h, c->row_h, c->over_h);
		else { // the rows the Portrait cards keep
			c->rows = Car_captionRowCount(box, body_w, CAR_ASPECT_PORTRAIT, head, c->row_h);
			c->slot = Cut_rowPlace(art, box, body_w, Car_captionH(head, c->row_h, c->rows),
								   Car_captionH(head, c->row_h, 1));
		}
		return;
	}
	c->aspect = Car_cardAspect(art);
	if (left) {
		// a square card at full size would crowd its caption and the side cards
		float share = c->aspect == 1.0f ? CAR_LEFT_SQUARE_SHARE : 1.0f;
		c->lp = Car_leftPlace(box, body_w, c->aspect, NX_EDGE_DP, NX_EDGE_DP, c->name_h, c->row_h, share,
							  CAR_LEFT_SIDE_MIN, c->over_h);
		c->reach = CarLeft_reach(&c->lp);
	} else {
		c->rows = Car_captionRowCount(box, body_w, c->aspect, head, c->row_h);
		c->place = Car_gamePlace(box, body_w, c->aspect, Car_captionH(head, c->row_h, c->rows),
								 Car_captionH(head, c->row_h, 1));
		c->reach = Car_reach(&c->place.g, body_w / 2);
	}
}

void CarRow_fullSize(const CarRowGeo* c, float* w, float* h) {
	if (c->cut) {
		*w = c->left ? c->lp.room_w : c->slot.g.w;
		*h = c->left ? c->lp.sel_h : c->slot.g.h;
	} else {
		*w = c->left ? c->lp.sel_w : c->place.g.w;
		*h = c->left ? c->lp.sel_h : c->place.g.h;
	}
}

bool CarRow_cardRect(const CarRowGeo* c, float pd, float box_y, float screen_w, float d, float shift, CarRowRect* r,
					 float* alpha, float* dim) {
	float x, y, w, h; // px: the drawn card's left, top and size
	if (c->left) {
		if (fabsf(d) >= c->reach || !CarLeft_visible(&c->lp, d))
			return false;
		float s = CarLeft_scale(&c->lp, d);
		w = c->lp.sel_w * s * pd, h = c->lp.sel_h * s * pd;
		x = CarLeft_itemLeft(&c->lp, d) * pd;
		y = (box_y + CarLeft_itemTop(&c->lp, d)) * pd;
		*alpha = 1.0f;
		*dim = CarLeft_dim(&c->lp, d);
	} else {
		CarItem it = Car_item(&c->place.g, d, c->reach);
		if (!it.visible || !(it.alpha > 0.0f))
			return false;
		w = c->place.g.w * it.scale * pd, h = c->place.g.h * it.scale * pd;
		// scaled about the centre of its unscaled card's place
		x = screen_w / 2.0f + it.dx * pd - w / 2;
		y = (box_y + Car_cardTop(&c->place, fabsf(d)) + c->place.g.h / 2 + shift) * pd - h / 2;
		*alpha = it.alpha;
		*dim = it.dim;
	}
	*r = (CarRowRect){(int)floorf(x + 0.5f), (int)floorf(y + 0.5f), (int)(w + 0.5f), (int)(h + 0.5f)};
	// on screen only: a card past the body's edge asks for no picture
	return r->w > 0 && r->h > 0 && r->x + r->w > 0 && r->x < screen_w;
}

void CarRow_cutSize(const CarRowGeo* c, float aspect, float* w, float* h) {
	if (c->left) {
		CarLeft_cutOutSize(&c->lp, aspect, w, h);
		return;
	}
	*w = Cut_drawnW(c->slot.g.w, c->slot.g.h, aspect);
	*h = c->slot.g.h;
}

float CarRow_cutReach(const CarRowGeo* c, const float* extent, int n, float body_w) {
	float narrowest = c->lp.sel_w;
	for (int i = 0; i < n; i++)
		narrowest = fminf(narrowest, extent[i]);
	return c->left ? CarLeft_cutOutReach(&c->lp, narrowest) : Cut_reach(&c->slot.g, extent, n, body_w / 2);
}

bool CarRow_cutInView(const CarRowGeo* c, const float* extent, int n, int i, float pos, float body_w) {
	if (i < 0 || i >= n)
		return false;
	if (c->left)
		return CarLeft_cutOutVisible(&c->lp, i, pos, extent, n);
	float d = (float)i - pos;
	if (!(Cut_alpha(d, c->reach) > 0.0f))
		return false;
	float half = extent[i] * Car_sideScale(&c->slot.g, fabsf(d)) / 2;
	float cx = body_w / 2 + Cut_dx(&c->slot.g, i, pos, extent, n);
	return cx + half > 0 && cx - half < body_w;
}

float CarRow_cutScale(const CarRowGeo* c, float d) {
	return c->left ? CarLeft_scale(&c->lp, d) : Car_sideScale(&c->slot.g, fabsf(d));
}

CarRowCut CarRow_cutCentre(const CarRowGeo* c, const float* extent, int n, int i, float pos, float w, float h,
						   float scale, float box_y, float mid_x, float sel_top) {
	float d = (float)i - pos;
	CarRowCut p;
	if (c->left) {
		p.alpha = 1.0f - 0.5f * fminf(fabsf(d), 1.0f);
		p.cx = CarLeft_cutOutLeft(&c->lp, i, pos, extent, n) + w * scale / 2;
		p.cy = box_y + CarLeft_cutOutTop(&c->lp, d, h) + h * scale / 2;
	} else {
		p.alpha = Cut_alpha(d, c->reach);
		p.cx = mid_x + Cut_dx(&c->slot.g, i, pos, extent, n);
		// every item stepped down from the selection as the cards are, from the slot's centre
		p.cy = box_y + Car_sideTop(sel_top, c->slot.row_h, scale) + c->slot.row_h / 2;
	}
	return p;
}

CarRowRect CarRow_captionRect(const CarRowGeo* c, float pd, float box_y, float top, float beside_left, int w,
							  int content_h) {
	int x = dpPx(NX_EDGE_DP, pd), y;
	if (!c->left)
		y = dpPx(box_y + top, pd);
	else if (c->lp.under)
		y = dpPx(box_y + c->lp.caption_top, pd);
	else { // beside the selection, on the side items: it ends at its place
		x = dpPx(beside_left, pd);
		y = dpPx(box_y + CarLeft_captionBottom(&c->lp), pd) - content_h;
	}
	return (CarRowRect){x, y, w, content_h};
}
