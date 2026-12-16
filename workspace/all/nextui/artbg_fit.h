#ifndef ARTBG_FIT_H
#define ARTBG_FIT_H

#include <math.h>

// The List's fitted-picture box (artbg.h ArtBg_fitRect), SDL-free so it can be host-tested
// (common/tests/test_artbg_fit.c): `w_share` of the screen's width by ARTBG_FIT_BOX_H_FRAC of its height, its right
// edge `margin` px in from the screen's right edge, vertically centred.
#define ARTBG_FIT_BOX_W_SHARE 0.38f
#define ARTBG_FIT_BOX_W_SHARE_SMALL 0.28f
#define ARTBG_FIT_BOX_H_FRAC 0.70f

typedef struct {
	int x, y, w, h;
} ArtBgFitBox;

static inline ArtBgFitBox ArtBg_fitBox(int screen_w, int screen_h, int margin, float w_share) {
	if (margin < 0)
		margin = 0;
	int w = (int)floorf((float)screen_w * w_share + 0.5f);
	if (w > screen_w - margin)
		w = screen_w - margin;
	if (w < 0)
		w = 0;
	int h = (int)floorf((float)screen_h * ARTBG_FIT_BOX_H_FRAC + 0.5f);
	if (h > screen_h)
		h = screen_h;
	return (ArtBgFitBox){screen_w - margin - w, (screen_h - h) / 2, w, h};
}

#endif // ARTBG_FIT_H
