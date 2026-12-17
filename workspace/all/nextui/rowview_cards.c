// A game list's card row (the Carousel with a card Art type) and the game caption: the row's box and card places
// (carousel_place.c), each card composed from its picture (homeart.c) or tile (tiles.c) at the selected card's size and
// scaled to its own, drawn as GPU sprites or into the screen, the side fades, the caption under or beside the row
// (carousel_caption.c, carousel_draw.c) with an older one of it standing in while its own is made, the cards and
// captions made ahead, and the Vertical stack's cards and side caption (stackview.c places them). The cut-out row
// (rowview_cuts.c) shares the row's box, the caption and the far-to-near order.

#include "rowview_internal.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_accent.h"
#include "ui_fade.h"

#include "carousel_caption.h"
#include "carousel_draw.h"
#include "carousel_place.h"
#include "cutout_place.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "gamelist.h"
#include "home_name.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "row_model.h"
#include "stack_model.h"
#include "tiles.h"
#include "types.h"
#include "ui_layout_profile.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TILE_W_SPEC 140.0f // the Grid tile's width: tiles.c's insets scale by tile_w / 140 (never above 1)

// The selection's caption in sprite mode: a kept one of the same game and look whose info rows are older stands in
// while its own is made between frames (CarDraw_captionOrStandIn).
CarCaptionWait cap_wait = {0};

void captionsClear(void) { // the captions themselves are carousel_draw.c's
	cap_wait = (CarCaptionWait){0};
}

///////////////////////////////////////
// The caption

// A neighbour's (its caption made ahead) asks behind the selection's request (GameInfo_prefetch), never displacing it.
static int gameSegments(Entry* e, InfoSeg segs[3]) {
	GameInfo info;
	int n = top->entries->count;
	bool sel = n > 0 && top->entries->items[View_selectedIndex(n)] == e;
	if (!(sel ? GameInfo_get(e->path, &info) : GameInfo_prefetch(e->path, &info)) ||
		!GameInfo_forPage(INFO_PAGE_GAMES, &info))
		return 0;
	return GameInfo_segments(time(NULL), info.has_time ? info.last_played : 0, info.has_time ? info.seconds : -1,
							 info.has_ra ? info.unlocked : 0, info.has_ra ? info.total : 0,
							 info.has_ra ? info.next : NULL, true, segs);
}

// A caption made ahead, then its texture as a job of its own (sprite mode): the two together rarely fit what's left of
// a frame. Returns false when the texture didn't fit (the caller stops for this frame; a later one finds the caption
// kept and uploads it).
static bool captionTexture(SDL_Surface* c, Uint32 deadline) {
	if (!c || !RowView_gameSprites() || c->userdata)
		return true;
	if (!RowView_jobFits(deadline, PF_JOB_ITEM))
		return false;
	PLAT_textureForSurface(c);
	return true;
}

bool RowView_captionStale(void) {
	return cap_wait.refresh;
}

void RowView_captionRefreshed(void) {
	CarDraw_captionRefreshed(&cap_wait);
}

///////////////////////////////////////
// The card row (a game list's Carousel with a card Art type, Horizontal)
//
// Every card is drawn from its picture (or composed look) at the selected card's size and scaled to its own: the
// side cards taper step by step, so no two rest sizes would cover them. The whole card scales, its corners and edge
// with it.

CarLit car_lit = {0};	  // which card is lit, easing as the selection moves
CarGlide car_glide = {0}; // the caption height the centred row is placed by

// The all-games list's line over the name (the Games tab's, or its list pushed over Home): the game's console, while
// its Page title shows the console.
static bool overLineShown(void) {
	return GameList_allGamesList() && CFG_getTitleConsole();
}

// A game list's Carousel row's box and caption, cards and cut-outs alike: left-anchored or centred by the profile,
// its text sizes and line heights, the line over the name.
CarRowGeo* carRowGeo(SDL_Surface* screen, RowGeo* g, RowKind kind) {
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	memset(g, 0, sizeof(*g));
	g->kind = kind;
	g->cx = screen->w / 2;
	CarRowGeo* c = &g->car;
	c->box = screen->h / pxPerDp() - 2 * BAR_DP;
	c->art = CFG_getCarouselArt();
	c->left = prof.carousel_left_anchored;
	c->text = c->left ? Car_leftText() : Car_centredText(prof.small_screen);
	c->name_h = CarDraw_lineH(c->text.name_dp, true);
	c->row_h = CarDraw_lineH(c->text.info_dp, false);
	c->over_h = overLineShown() ? c->row_h + CAR_ROW_GAP : 0;
	return c;
}

void computeCardGeo(SDL_Surface* screen, RowGeo* g) {
	CarRowGeo* c = carRowGeo(screen, g, ROW_CAROUSEL);
	float box = c->box, body_w = screen->w / pxPerDp();
	c->aspect = Car_cardAspect(c->art);
	float w, h, side, gap;
	if (c->left) {
		// a square card at full size would crowd its caption and the side cards
		float share = c->aspect == 1.0f ? CAR_LEFT_SQUARE_SHARE : 1.0f;
		c->lp = Car_leftPlace(box, body_w, c->aspect, NX_EDGE_DP, NX_EDGE_DP, c->name_h, c->row_h, share,
							  CAR_LEFT_SIDE_MIN, c->over_h);
		c->reach = CarLeft_reach(&c->lp);
		w = c->lp.sel_w, h = c->lp.sel_h, side = c->lp.side, gap = CAR_LEFT_FIRST_GAP;
	} else {
		// the line over the name is room kept in the caption's head, as the name's
		float head = c->name_h + c->over_h;
		c->rows = Car_captionRowCount(box, body_w, c->aspect, head, c->row_h);
		c->place = Car_gamePlace(box, body_w, c->aspect, Car_captionH(head, c->row_h, c->rows),
								 Car_captionH(head, c->row_h, 1));
		c->reach = Car_reach(&c->place.g, body_w / 2);
		w = c->place.g.w, h = c->place.g.h, side = c->place.g.scale, gap = c->place.g.gap;
	}
	g->sz = (CarGeom){w, h, side, gap, 1.0f};
	g->full_w = View_dpPx(w);
	g->full_h = View_dpPx(h);
}

// The caption e shows under (or beside) the card row. layout: the one the row is placed by instead, every Info
// element the settings show whether the game has it or not, so a game's missing facts never move the row.
// beside_left: where a caption beside a left-anchored card starts (dp).
void cardCaption(const RowGeo* g, Entry* e, TileKind kind, bool layout, float beside_left, CardCaption* out) {
	const CarRowGeo* c = &g->car;
	CarLine facts[CARCAP_MAX_LINES];
	int n = 0;
	if (kind == TILE_GAME && layout) {
		if (CFG_getInfoTime(INFO_PAGE_GAMES))
			facts[n++] = (CarLine){CARLINE_TIME, "0"};
		if (CFG_getInfoAch(INFO_PAGE_GAMES)) {
			facts[n++] = (CarLine){CARLINE_ACH, "0"};
			facts[n++] = (CarLine){CARLINE_NEXT, "0"};
		}
	} else if (kind == TILE_GAME) {
		InfoSeg segs[3];
		n = CarCap_fromSegs(segs, gameSegments(e, segs), facts);
	}
	// the page title's line, kept as the caption's one row; beside a left card without the next goal
	CarLine line[CARCAP_MAX_LINES], left_line[CARCAP_MAX_LINES];
	int nline = CarCap_headerLine(facts, n, line);
	const CarLine* keep = line;
	if (c->left) {
		nline = CarCap_leftLine(line, nline, left_line);
		keep = left_line;
	}
	CarRows all;
	CarCap_rows(facts, n, &all);
	CarCap_cut(&all, keep, nline, c->left ? c->lp.caption_rows : c->rows, &out->rows);
	out->over[0] = '\0';
	if (overLineShown())
		HomeName_console(e->path, ROMS_PATH, out->over, sizeof(out->over));
	int screen_w = g->cx * 2;
	bool beside = c->left && !c->lp.under;
	out->spec = (CarCaptionSpec){
		.path = e->path,
		.over = out->over,
		.name = View_displayName(e),
		.name_lines = beside ? c->lp.name_lines : 1,
		.rows = &out->rows,
		.name_dp = c->text.name_dp,
		.info_dp = c->text.info_dp,
		.w = beside ? screen_w - View_dpPx(NX_EDGE_DP) - View_dpPx(beside_left) : screen_w - 2 * View_dpPx(NX_EDGE_DP),
		.align = c->left ? CAR_ALIGN_START : CAR_ALIGN_CENTRE,
		.shadow = pictureRow(), // readable over the Backdrop picture
	};
}

// The card d steps from the row's position (index - pos): its rect (px), its alpha (the last step's fade) and its dim
// (the black layer a card that isn't a game takes). False when it isn't drawn.
static bool cardPlace(const RowGeo* g, float d, float shift, SDL_Rect* r, float* alpha, float* dim) {
	const CarRowGeo* c = &g->car;
	float pd = pxPerDp();
	float x, y, w, h; // px: the drawn card's left, top and size
	if (c->left) {
		if (fabsf(d) >= c->reach || !CarLeft_visible(&c->lp, d))
			return false;
		float s = CarLeft_scale(&c->lp, d);
		w = c->lp.sel_w * s * pd, h = c->lp.sel_h * s * pd;
		x = CarLeft_itemLeft(&c->lp, d) * pd;
		y = (BAR_DP + CarLeft_itemTop(&c->lp, d)) * pd;
		*alpha = 1.0f;
		*dim = CarLeft_dim(&c->lp, d);
	} else {
		CarItem it = Car_item(&c->place.g, d, c->reach);
		if (!it.visible || !(it.alpha > 0.0f))
			return false;
		w = c->place.g.w * it.scale * pd, h = c->place.g.h * it.scale * pd;
		// scaled about the centre of its unscaled card's place
		x = g->cx + it.dx * pd - w / 2;
		y = (BAR_DP + Car_cardTop(&c->place, fabsf(d)) + c->place.g.h / 2 + shift) * pd - h / 2;
		*alpha = it.alpha;
		*dim = it.dim;
	}
	*r = (SDL_Rect){(int)floorf(x + 0.5f), (int)floorf(y + 0.5f), (int)(w + 0.5f), (int)(h + 0.5f)};
	// on screen only: a card past the body's edge asks for no picture
	return r->w > 0 && r->h > 0 && r->x + r->w > 0 && r->x < 2 * g->cx;
}

// The overlays a game card's picture takes as sprites, made at the selected card's size: the GPU scales them with
// the card, its corners and edge included, as the whole card scales. The ink edge is the Carousels' one
// (CarDraw_inkEdge).
static struct {
	int w, h;
	SDL_Surface* mask;
	bool built; // made for w x h (NULL: a remembered failure, not made every frame)
} card_ov;

void cardOverlaysClear(void) {
	GFX_freeSurfaceAndTexture(card_ov.mask);
	memset(&card_ov, 0, sizeof(card_ov));
}

static bool cardOverlays(int w, int h) {
	if (!card_ov.built || card_ov.w != w || card_ov.h != h) {
		cardOverlaysClear();
		card_ov.w = w, card_ov.h = h;
		card_ov.built = true;
		card_ov.mask = Tiles_cornerMask(w, h);
	}
	return card_ov.mask && CarDraw_inkEdge(w, h);
}

// Over the Backdrop picture a card fades into the picture by its alpha and has clear corners (a game's picture comes
// with them cut, a composed card is made on a clear ground); on plain black it is composed on the black, and fades
// and darkens as a black layer over it.
static int cardRadius(const RowGeo* g) {
	return pictureRow() ? Tiles_cornerRadius(g->full_w, g->full_h) : 0;
}

// A card composed at the selected size: on the black ground (clear over the picture), a game's picture (the unlit
// look's own, or in colour) or its title, any other card's content (plain or lit). For a frame drawn in the screen, a
// card without a picture, and a card that isn't a game. Cached per look.
static SDL_Surface* cardTile(const RowGeo* g, Entry* e, TileKind kind, bool lit, bool greys) {
	int w = g->full_w, h = g->full_h;
	bool clear = pictureRow();
	SDL_Surface* pic = NULL;
	int state = 0;
	unsigned gen = 0;
	if (kind == TILE_GAME) {
		// valid until the next HomeArt_*
		HomeArtState st = HomeArt_card(e->path, g->car.art, w, h, cardRadius(g), &pic);
		// changes after HomeArt_forget (Fetch art): a re-decoded picture misses the cache
		gen = HomeArt_lastGen();
		state = st == HOMEART_READY && pic ? 2 : (st == HOMEART_LOADING ? 1 : 0);
	}
	bool grey = kind == TILE_GAME && state == 2 && greys && !lit; // the unlit look's grey picture
	SDL_Color ac = lit ? UI_accent() : (SDL_Color){0, 0, 0, 0};
	SDL_Color ink = lit ? UI_onAccent() : (SDL_Color){0, 0, 0, 0};
	SDL_Color edge = Tiles_inkEdgeColor();
	char key[ITEM_KEY];
	snprintf(key, sizeof(key), "K|%d|%d|%d|%d|%d|%d|%d|%02x%02x%02x%02x%02x%02x%02x%02x%02x|%d|%u|%s|%s", w, h,
			 (int)kind, lit, grey, g->car.art, clear, ac.r, ac.g, ac.b, ink.r, ink.g, ink.b, edge.r, edge.g, edge.b,
			 state, gen, e->path, View_displayName(e));
	SDL_Surface* s;
	if (itemFind(key, &s))
		return s;
	s = newSurface(w, h, false);
	if (s) {
		// on the black ground, opaque: copied, stretched without blending, or lerped toward the black under it; on a
		// clear one the tile's rounded base leaves its corners clear, and it is blended
		if (!clear) {
			SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, 0, 0, 0, 255));
			SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
		}
		float tile_dp = w / pxPerDp();
		TileSpec t = {.kind = kind, .name = View_displayName(e), .carousel = true, .drained = kind == TILE_GAME};
		t.scale = tile_dp / TILE_W_SPEC > 1.0f ? 1.0f : tile_dp / TILE_W_SPEC;
		if (kind == TILE_TOOL)
			t.icon_file = toolIconFile(e, t.name);
		else if (kind == TILE_GAME) {
			SDL_Surface* drained = grey ? HomeArt_drained(pic, gen, CAR_DRAIN_LEVEL) : NULL;
			if (state == 2)
				t.picture = drained ? drained : pic;
			else
				t.kind = TILE_TITLE; // no picture at all (HomeArt couldn't make one): its title
			if (state == 1)
				t.name = NULL; // still loading: the black base and the edge only
		}
		Tiles_draw(s, (SDL_Rect){0, 0, w, h}, &t, lit ? 1.0f : 0.0f);
	}
	return itemStore(key, s);
}

// Whether a card's lit look differs from its unlit one: a game's picture only when it greys unlit, a title (a game's
// without a picture too) and every other card's content always, its ink lighting up.
static bool cardTwoLooks(const RowGeo* g, Entry* e, TileKind kind, bool greys) {
	if (kind != TILE_GAME || greys)
		return true;
	SDL_Surface* pic = NULL;
	return !(HomeArt_card(e->path, g->car.art, g->full_w, g->full_h, cardRadius(g), &pic) == HOMEART_READY && pic);
}

// One layer of a card as a sprite into r at alpha a, darkened toward black by shade (a colour mod: clear corners stay
// clear).
static void cardSprite(SDL_Surface* screen, SDL_Surface* s, SDL_Rect r, int a, Uint8 shade) {
	if (shade == 255) {
		surfaceSprite(screen, s, NULL, r, a);
		return;
	}
	SDL_Texture* t = s && a > 0 ? PLAT_textureForSurface(s) : NULL;
	if (t)
		PLAT_spriteAddShaded(t, NULL, &r, spriteAlpha(a), shade, &screen->clip_rect);
}

// A card from its composed looks into r at alpha a, darkened by shade: a game's single look unless it greys unlit,
// else the plain one with the lit one fading in over it.
static void cardComposed(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, SDL_Rect r, float lit,
						 bool greys, int a, Uint8 shade) {
	bool two = cardTwoLooks(g, e, kind, greys);
	SDL_Surface* plain = !two ? cardTile(g, e, kind, true, greys) : lit < 1.0f ? cardTile(g, e, kind, false, greys)
																			   : NULL;
	SDL_Surface* lit_s = two && lit > 0.0f ? cardTile(g, e, kind, true, greys) : NULL;
	int lit_a = plain ? (int)(lit * 255.0f + 0.5f) : 255;
	if (rv_frame.sprites) {
		cardSprite(screen, plain, r, a, shade);
		cardSprite(screen, lit_s, r, lit_a * a / 255, shade);
		return;
	}
	if (pictureRow()) { // clear corners: blended over the picture
		for (int k = 0; k < 2; k++) {
			SDL_Surface* s = k == 0 ? plain : lit_s;
			int la = k == 0 ? a : lit_a * a / 255;
			if (s && la > 0)
				blitCentred(screen, s, r.x + r.w / 2, r.y + r.h / 2, (float)r.w / s->w, (Uint8)la, shade);
		}
		return;
	}
	drawTileSurface(screen, plain, r, 255);
	drawTileSurface(screen, lit_s, r, lit_a);
}

// A game card as GPU sprites at alpha a, no composed look (composing one costs 9-13 ms on the Brick, and a held D-pad
// brings several new cards in a step): the picture drawn square at r, its unlit look under the colour one fading in
// when it greys, the black corner mask rounding it on the black ground (over the picture its corners come cut) and
// the ink edge over it. False when the card has no picture to show (HomeArt couldn't make one): its composed title
// draws instead.
static bool cardSprites(SDL_Surface* screen, const RowGeo* g, Entry* e, SDL_Rect r, float lit, bool greys, int a) {
	SDL_Surface* pic = NULL;
	int rad = cardRadius(g);
	// valid until the next HomeArt_*
	HomeArtState st = HomeArt_card(e->path, g->car.art, g->full_w, g->full_h, rad, &pic);
	unsigned gen = HomeArt_lastGen();
	bool ready = st == HOMEART_READY && pic;
	if (!ready && st != HOMEART_LOADING)
		return false;
	bool want_grey = ready && greys && lit < 1.0f;
	SDL_Surface* grey = want_grey ? HomeArt_drained(pic, gen, CAR_DRAIN_LEVEL) : NULL;
	// one new texture a frame past the selection's (each look's that shows): the black base and the edge meanwhile,
	// as while it loads
	bool drew = false;
	if (grey && CarFrame_allow(&rv_frame, grey)) {
		surfaceSprite(screen, grey, NULL, r, a);
		drew = true;
	}
	float ca = want_grey ? lit : 1.0f; // the colour one over the grey as it lights
	if (ready && ca > 0.0f && CarFrame_allow(&rv_frame, pic)) {
		surfaceSprite(screen, pic, NULL, r, (int)(ca * a + 0.5f));
		drew = true;
	}
	if (!cardOverlays(g->full_w, g->full_h))
		return true;
	if (drew && rad == 0)
		surfaceSprite(screen, card_ov.mask, NULL, r, 255); // black corners over the black ground
	SDL_Color c = Tiles_inkEdgeColor();
	SDL_Texture* t = PLAT_textureForSurface(CarDraw_inkEdge(g->full_w, g->full_h));
	if (t)
		PLAT_spriteAddTinted(t, NULL, &r, spriteAlpha(c.a * a / 255), (SDL_Color){c.r, c.g, c.b, 255},
							 &screen->clip_rect);
	return true;
}

// A card at r, lit by lit, faded by its alpha and (a card that isn't a game) darkened by its dim: on plain black both
// as a black layer over it, over the picture its alpha toward the picture and its dim a colour mod. A game's unlit look
// is its own (grey or in colour, by Appearance > Unselected art), so nothing dims it.
static void drawCard(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, SDL_Rect r, float lit, float alpha,
					 float dim) {
	bool greys = RowView_gameGreys();
	if (pictureRow()) {
		int a = (int)(alpha * 255.0f + 0.5f);
		if (a <= 0)
			return;
		Uint8 shade = kind == TILE_GAME ? 255 : (Uint8)((1.0f - dim) * 255.0f + 0.5f);
		if (!(rv_frame.sprites && kind == TILE_GAME && cardSprites(screen, g, e, r, lit, greys, a)))
			cardComposed(screen, g, e, kind, r, lit, greys, a, shade);
		return;
	}
	float keep = (kind == TILE_GAME ? 1.0f : 1.0f - dim) * alpha;
	int dark = (int)((1.0f - keep) * 255.0f + 0.5f);
	if (dark >= 255)
		return; // black on black
	if (!(rv_frame.sprites && kind == TILE_GAME && cardSprites(screen, g, e, r, lit, greys, 255)))
		cardComposed(screen, g, e, kind, r, lit, greys, 255, 255);
	if (dark <= 0)
		return;
	SDL_Texture* black = rv_frame.sprites ? CarDraw_blackTexture() : NULL;
	if (black)
		PLAT_spriteAdd(black, NULL, &r, (Uint8)dark, &screen->clip_rect);
	else if (!rv_frame.sprites)
		UI_dimRect(screen, &r, (Uint8)dark);
}

// The fades at the screen's sides over the cards: centred, both sides always, over every card's band; left-anchored,
// over the side cards only, each side while a game lies past it.
static void cardFades(SDL_Surface* screen, const RowGeo* g, int n, float pos, float shift) {
	const CarRowGeo* c = &g->car;
	if (c->left) {
		int top = View_dpPx(BAR_DP + CarLeft_rowTop(&c->lp)), bottom = View_dpPx(BAR_DP + CarLeft_selBottom(&c->lp));
		CarDraw_edgeFades(screen, top, bottom - top, CarLeft_moreBefore(&c->lp, pos, n),
						  CarLeft_moreAfter(&c->lp, pos, n), rv_frame.sprites);
		return;
	}
	const CarPlace* p = &c->place;
	float side = Car_cardTop(p, 1), far = Car_cardTop(p, CAR_TAPER_STEPS);
	int top = View_dpPx(BAR_DP + fminf(p->sel_top, side) + shift);
	int bottom = View_dpPx(BAR_DP + fmaxf(fmaxf(p->sel_top, side), far) + p->g.h + shift);
	CarDraw_edgeFades(screen, top, bottom - top, true, true, rv_frame.sprites);
}

// The selection's caption, made, or kept; in sprite mode an older one of it may stand in while prefetchCards makes
// its own (CarDraw_captionOrStandIn).
static SDL_Surface* cardCaptionSurface(const CardCaption* cc, int* h) {
	return CarDraw_captionOrStandIn(&cc->spec, h, rv_frame.sprites, &cap_wait);
}

// The caption at its place: centred from top (dp in the box), left-anchored under the row or beside the selection
// from beside_left (dp).
void drawCardCaption(SDL_Surface* screen, const RowGeo* g, const CardCaption* cc, float top, float beside_left) {
	int h = 0;
	SDL_Surface* s = cardCaptionSurface(cc, &h);
	if (!s)
		return;
	const CarRowGeo* c = &g->car;
	int x = View_dpPx(NX_EDGE_DP), y;
	if (!c->left)
		y = View_dpPx(BAR_DP + top);
	else if (c->lp.under)
		y = View_dpPx(BAR_DP + c->lp.caption_top);
	else { // beside the selection, on the side items: it ends at its place
		x = View_dpPx(beside_left);
		y = View_dpPx(BAR_DP + CarLeft_captionBottom(&c->lp)) - h;
	}
	SDL_Rect r = {x, y, s->w, s->h};
	if (rv_frame.sprites)
		surfaceSprite(screen, s, NULL, r, 255);
	else
		SDL_BlitSurface(s, NULL, screen, &r);
}

// The items within reach of pos (at most max, the nearest) into order, far to near (the selection lands on top);
// their count.
int farToNear(float pos, int n, float reach, int max, int order[CAR_ORDER_MAX]) {
	int first, last;
	Car_window(pos, n, reach, &first, &last);
	Car_windowCap(pos, max, &first, &last);
	return Car_farToNear(pos, first, last, order, CAR_ORDER_MAX);
}

// The card row at pos, the selection sel: the cards far to near (the selection lands on top), the edge fades, the
// caption.
void drawCards(SDL_Surface* screen, const RowGeo* g, int n, int sel, float pos, bool snap) {
	const CarRowGeo* c = &g->car;
	CarLit_select(&car_lit, sel, snap);
	// the selection's caption first (its game info asked for before the neighbours' made ahead): its glide places the
	// row
	Entry* se = top->entries->items[sel];
	TileKind sk = kindFor(sel, se);
	CardCaption cap;
	cardCaption(g, se, sk, false, c->lp.caption_left, &cap);
	float shift = 0;
	if (!c->left) {
		CardCaption lay;
		cardCaption(g, se, sk, true, 0, &lay);
		CarGlide_to(&car_glide, CarDraw_captionH(&lay.spec), snap);
		shift = Car_shift(&c->place, CarGlide_value(&car_glide));
	}

	int order[CAR_ORDER_MAX];
	int count = farToNear(pos, n, c->reach, HOMEART_CARD_ROW_MAX, order); // no more pictures than the pool holds
	for (int j = 0; j < count; j++) {
		int i = order[j];
		SDL_Rect r;
		float alpha, dim;
		if (!cardPlace(g, (float)i - pos, shift, &r, &alpha, &dim))
			continue;
		Entry* e = top->entries->items[i];
		rv_frame.selected = i == sel;
		drawCard(screen, g, e, kindFor(i, e), r, CarLit_of(&car_lit, i), alpha, dim);
		rv_frame.selected = false;
	}
	cardFades(screen, g, n, pos, shift);
	drawCardCaption(screen, g, &cap, c->place.caption_top + shift, c->lp.caption_left);
}

// One card ahead: its picture (and grey copy) with their textures in sprite mode, else its composed looks.
void prefetchCard(const RowGeo* g, Entry* e, TileKind k) {
	bool sprites = RowView_gameSprites();
	bool greys = RowView_gameGreys();
	if (sprites && k == TILE_GAME) {
		SDL_Surface* pic = NULL;
		HomeArtState st = HomeArt_card(e->path, g->car.art, g->full_w, g->full_h, cardRadius(g), &pic);
		if (st == HOMEART_READY && pic) {
			SDL_Surface* grey = greys ? HomeArt_drained(pic, HomeArt_lastGen(), CAR_DRAIN_LEVEL) : NULL;
			PLAT_textureForSurface(pic);
			if (grey)
				PLAT_textureForSurface(grey);
		}
		if (cardOverlays(g->full_w, g->full_h)) {
			if (!cardRadius(g)) // (over the picture the corners come cut: no mask)
				PLAT_textureForSurface(card_ov.mask);
			PLAT_textureForSurface(CarDraw_inkEdge(g->full_w, g->full_h));
		}
		if (st != HOMEART_NONE)
			return; // else its composed title
	}
	bool two = cardTwoLooks(g, e, k, greys);
	prefetchTexture(cardTile(g, e, k, !two, greys), sprites);
	if (two)
		prefetchTexture(cardTile(g, e, k, true, greys), sprites);
}

// What the next step in either direction shows first (cards and cut-outs): the selection's own caption when an older
// one stood in, the neighbours' captions, the neighbours, and the items coming into view past the window's ends.
// Builds until done or the deadline; true when it stopped with more to build.
bool prefetchCards(const RowGeo* g, int n, int sel, Uint32 deadline) {
	bool skipped = false;
	// the selection's own caption first when the frame showed an older one of it
	if (cap_wait.refresh && screen && sel >= 0 && sel < n) {
		if (!RowView_jobFits(deadline, PF_JOB_CAPTION))
			return true;
		Uint32 t0 = SDL_GetTicks();
		Entry* e = top->entries->items[sel];
		CardCaption cc;
		cardCaption(g, e, kindFor(sel, e), false, besideLeft(g, sel), &cc);
		int h;
		SDL_Surface* c = CarDraw_caption(&cc.spec, &h);
		RowView_jobDone(PF_JOB_CAPTION, t0);
		RowView_captionRefreshed();
		if (!captionTexture(c, deadline))
			return true;
	}
	for (int di = 1; screen && di >= -1; di -= 2) {
		int i = sel + di;
		if (i < 0 || i >= n)
			continue;
		if (!RowView_jobFits(deadline, PF_JOB_CAPTION)) {
			skipped = true; // the cards still get their turn: the caption waits for a roomier frame
			break;
		}
		Uint32 t0 = SDL_GetTicks();
		Entry* e = top->entries->items[i];
		CardCaption cc;
		cardCaption(g, e, kindFor(i, e), false, besideLeft(g, i), &cc);
		int h;
		SDL_Surface* c = CarDraw_caption(&cc.spec, &h);
		RowView_jobDone(PF_JOB_CAPTION, t0);
		if (!captionTexture(c, deadline)) {
			skipped = true;
			break;
		}
	}
	// what a step either way brings in at the row's ends: past the cards' window, or the cut-outs' last in view (a
	// window of narrow ones can reach past what the box-art pool holds)
	int ahead, behind;
	if (g->car.cut) {
		int f, l;
		cutViewEnds(g, (float)(sel + 1 < n ? sel + 1 : sel), n, &f, &ahead);
		cutViewEnds(g, (float)(sel > 0 ? sel - 1 : 0), n, &behind, &l);
	} else {
		int first, last;
		Car_window((float)sel, n, g->car.reach, &first, &last);
		Car_windowCap((float)sel, HOMEART_CARD_ROW_MAX, &first, &last);
		ahead = last + 1, behind = first - 1;
	}
	const int jobs[] = {sel + 1, sel - 1, ahead, behind};
	for (size_t j = 0; j < sizeof(jobs) / sizeof(jobs[0]); j++) {
		int i = jobs[j];
		if (i < 0 || i >= n)
			continue;
		if (!RowView_jobFits(deadline, PF_JOB_ITEM))
			return true;
		Uint32 t0 = SDL_GetTicks();
		Entry* e = top->entries->items[i];
		if (g->car.cut)
			prefetchCut(g, i, sel, e, kindFor(i, e));
		else
			prefetchCard(g, e, kindFor(i, e));
		RowView_jobDone(PF_JOB_ITEM, t0);
	}
	return skipped;
}

///////////////////////////////////////
// A game list's vertical stack (stackview.c places it): its cards and cut-outs drawn as the row's, its caption beside
// it

void RowView_gameStackGeo(bool cut, float w, float h, float scale, float gap, RowGeo* g) {
	memset(g, 0, sizeof(*g));
	g->kind = cut ? ROW_BACKDROP_BOX : ROW_CAROUSEL;
	g->vertical = true;
	g->k = 1.0f;
	g->sz = (CarGeom){w, h, scale, gap, 1.0f};
	g->full_w = View_dpPx(w);
	g->full_h = View_dpPx(h);
	CarRowGeo* c = &g->car;
	c->art = CFG_getCarouselArt();
	c->cut = cut;
	c->aspect = cut ? Cut_kindAspect(c->art) : Car_cardAspect(c->art);
	c->text = Car_stackText();
}

void RowView_drawStackCard(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, SDL_Rect r, float lit,
						   float alpha, bool selected) {
	rv_frame.selected = selected;
	drawCard(screen, g, e, kind, r, lit, alpha, 0); // no black layer on a game list's cards
	rv_frame.selected = false;
}

// The caption beside a stack: the line over the name, the name in up to 3 lines, then every info row the game has
// (one line each), in a column w px wide, its text at the column's start (right: its end, against the stack). A
// cut-out stack's keeps a text shadow: its pictures have no card ground under the caption's side.
static void stackCaption(const RowGeo* g, Entry* e, TileKind kind, int w, bool right, CardCaption* out) {
	CarLine facts[CARCAP_MAX_LINES];
	int n = 0;
	if (kind == TILE_GAME) {
		InfoSeg segs[3];
		n = CarCap_fromSegs(segs, gameSegments(e, segs), facts);
	}
	CarCap_rows(facts, n, &out->rows);
	out->over[0] = '\0';
	if (overLineShown())
		HomeName_console(e->path, ROMS_PATH, out->over, sizeof(out->over));
	CarText t = Car_stackText();
	out->spec = (CarCaptionSpec){
		.path = e->path,
		.over = out->over,
		.name = View_displayName(e),
		.name_lines = STACK_CAPTION_NAME_LINES,
		.rows = &out->rows,
		.name_dp = t.name_dp,
		.info_dp = t.info_dp,
		.w = w,
		.align = right ? CAR_ALIGN_END : CAR_ALIGN_START,
		.shadow = g->car.cut,
	};
}

void RowView_drawSideCaption(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int x, int w, int cy,
							 int body_top, int body_h, bool right) {
	if (w <= 0 || body_h <= 0)
		return;
	CardCaption cc;
	stackCaption(g, e, kind, w, right, &cc);
	int h = 0;
	SDL_Surface* s = cardCaptionSurface(&cc, &h);
	if (!s)
		return;
	int y = cy - h / 2; // centred on the selection, kept in the body
	if (y + h > body_top + body_h)
		y = body_top + body_h - h;
	if (y < body_top)
		y = body_top;
	SDL_Rect r = {x, y, s->w, s->h};
	if (rv_frame.sprites)
		surfaceSprite(screen, s, NULL, r, 255);
	else
		SDL_BlitSurface(s, NULL, screen, &r);
}

bool RowView_prefetchSideCaption(const RowGeo* g, Entry* e, TileKind kind, int w, bool right, Uint32 deadline) {
	Uint32 t0 = SDL_GetTicks();
	CardCaption cc;
	stackCaption(g, e, kind, w, right, &cc);
	int h;
	SDL_Surface* c = CarDraw_caption(&cc.spec, &h);
	RowView_jobDone(PF_JOB_CAPTION, t0);
	return captionTexture(c, deadline);
}
