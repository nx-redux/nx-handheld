// A Carousel's cut-out items: a game's picture (or the placeholder case) resolved to what draws and its scale.

#include "carousel_items.h"

#include "cutout_place.h"
#include "homeart.h"
#include "menustyle_model.h"
#include "rowview.h"
#include "view_common.h"

SDL_Surface* CarItems_cutPicture(const char* path, int art, int full_w, int full_h, CutPic* out) {
	out->loading = false;
	out->gen = 0;
	out->ox = out->oy = 0;
	out->drawn = CAROUSEL_ART_BOX3D;
	out->aspect = 0;
	SDL_Surface* s = NULL;
	HomeArtState st = path ? HomeArt_boxart(path, art, full_w, full_h, &s, &out->ox, &out->oy) : HOMEART_NONE;
	if (st == HOMEART_READY && s) {
		out->gen = HomeArt_lastGen();
		out->drawn = HomeArt_boxartKind();
		int aw = s->w - 2 * out->ox, ah = s->h - 2 * out->oy;
		if (aw > 0 && ah > 0)
			out->aspect = (float)aw / ah;
		return s;
	}
	out->loading = st == HOMEART_LOADING;
	if (!out->loading)
		out->aspect = CUT_PLACEHOLDER_ASPECT;
	return NULL;
}

bool CarItems_cutLook(SDL_Surface* s, const CutPic* pic, const char* path, float w_dp, float h_dp, int room_w_px,
					  float floor_h_dp, float scale, CutLook* out) {
	out->s = s;
	out->gen = pic->gen;
	out->k = scale;
	out->floor_dy = 0;
	if (s) {
		float pd = pxPerDp(), aw = (float)(s->w - 2 * pic->ox);
		// a wheel on the slot's floor, so its caption is the row's gap away whatever its shape
		if (floor_h_dp > 0 && pic->drawn == CAROUSEL_ART_WHEEL)
			out->floor_dy = (floor_h_dp - (s->h - 2 * pic->oy) / pd) / 2;
		if (aw > 0)
			out->k = scale * w_dp * pd / aw; // drawn at its place's width
	} else if (!pic->loading) {
		// the case of the placeholder's shape, fitted in the item's place, greying as a box
		out->s = CarItems_cutCase(path, room_w_px, h_dp, &out->gen);
	}
	return out->s != NULL;
}

SDL_Surface* CarItems_cutCase(const char* path, int room_w_px, float h_dp, unsigned* gen) {
	return path ? RowView_placeholderCase(path, room_w_px, View_dpPx(h_dp), gen) : NULL;
}
