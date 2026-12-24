#ifndef HOME_CAROUSEL_INTERNAL_H
#define HOME_CAROUSEL_INTERNAL_H

// What the files of Home's Carousel share (home_carousel.c, home_carousel_stack.c, home_carousel_prefetch.c). Not for any
// other module.

#include "home_internal.h"

#include "carousel_caption.h"
#include "carousel_draw.h"
#include "carousel_items.h"
#include "carousel_prefetch.h"
#include "carousel_row.h"
#include "home_carousel_layout.h"
#include "stack_model.h"

// The row's geometry this frame (dp unless named px).
typedef struct {
	// across: the row's place (carousel_row.h) by Layouts > Home > Art type, its over_h the console over the name;
	// stood on end: its Art type, cut, box, aspect, text sizes and reach
	CarRowGeo row;
	float body_w;
	int full_w, full_h;		   // px: the selected card, or the room a cut-out is fitted into
	float extent[HOMECAR_MAX]; // cut-outs: each item's width at full size (stood on end: its height)
	// Orientation Vertical left / right: the row stood on end at one side, the caption beside it (stack_model.h)
	bool vert, right; // right: Vertical right, mirrored (the caption's text against the stack)
	StackGeom sg;
	StackSizes ss;
	float body_top, body_h; // the stack's body: the box between the rows it is clipped to
} CarGeo;

typedef struct {
	CarCaptionSpec spec;
	CarRows rows;
	char name[256], over[128];
} CarCaption;

// Prefetch (Home_prefetchStep) works for the last sprite frame's row: its selection and the items it drew, armed by
// each render (carRender), disarmed at each frame's start (carFrameBegin) and once everything ahead is built (or the
// row it was for is gone).
typedef struct {
	bool armed;
	int sel, n, screen_w;
	int first, last; // the items the frame drew within reach
	bool bar_focus;
	int bar_place;
} CarPrefetch;

typedef struct {
	bool lacks[2];
	unsigned gen;
} CarAheadInfo;

// home_carousel.c
extern CarGeo cg;
extern CarFrame car_frame;
extern CarCaptionWait car_cap_wait;
extern CarWarm car_warm;
void carLayer(SDL_Surface* dst, SDL_Surface* s, SDL_Rect r, int a, Uint8 dim);
void carDrawCard(SDL_Surface* dst, int i, SDL_Rect r, float alpha, float dim);
bool carStackWheelCard(int i);
void carCutSize(int i, float* w, float* h);
bool carCutInView(int i, float pos);
const char* carPath(int i);
SDL_Surface* carBoxart(int i, const char* path, CutPic* pic);
float carCutColour(float d);
void carCutAt(SDL_Surface* dst, int i, float w, float h, float floor_h, float cx, float cy, float scale,
			  float alpha, float colour);
bool carCaption(int i, float beside_left, int screen_w, bool ahead, CarCaption* out);
int carItemLooks(int i, SDL_Surface* out[4]);
bool carRowCaption(int i, float pos, int screen_w, bool ahead, CarCaption* out, float* beside_bottom);

// home_carousel_stack.c
void carStackGeo(SDL_Surface* dst);
void carStackRender(SDL_Surface* dst, float pos, int* first, int* last);

// home_carousel_prefetch.c
extern CarPrefetch car_pf;
extern CarAheadInfo car_ahead_info;

#endif
