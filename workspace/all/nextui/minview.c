// The Minimal style over a root tab or a game list (minview.h): one line a name at one pitch, the selection's line a
// third of the way down the band, solid and grown in the accent, the others outlined in the ink on the distance ladder
// (minimal_body.h). A list can hold thousands of names, so only those near the selection are composed (MinNames: a
// few dozen kept, the farthest dropped first).

#include "minview.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_accent.h"
#include "ui_contextmenu.h"
#include "ui_ease.h"
#include "ui_layout_profile.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_scale.h"

#include "gamelist.h"
#include "home.h"
#include "home_list_layout.h" // HomeMinGlide
#include "imgloader.h"		  // screen
#include "list_window.h"
#include "menutabs.h"
#include "minimal_body.h"
#include "minimal_draw.h"
#include "rowview.h" // RowView_beginSprites (the frame drew GPU sprites)
#include "view_common.h"

#define SLIDE_MS 300 // a one-name move's slide, UI_easeStandard (as Home's Minimal)
// A list opening (A on a folder: the name becomes the next list's title) and closing (B: the title drops back into
// its row): after the others fade out (MIN_LEAVE_MS), the name flies between its row and the title bar over MORPH_MS
// while the new list's names rise into place, each RISE_STAGGER_MS after the one above (or, back, fade in).
#define MORPH_MS 280
#define RISE_DELAY_MS 80
#define RISE_MS 220
#define RISE_STAGGER_MS 30
#define RISE_DP 24.0f

static MinBody body;
static MinNames names;
static MinMetrics m;
static bool have_m = false;
static unsigned seen_top = 0; // the Directory serial (0: none)
static unsigned seen_gen = 0;
static int seen_n = -1, seen_w = 0, seen_scale = 0;
static bool seen_top_bar = true;
static bool seen_bottom_bar = false;
static Uint32 seen_accent = 0;

static float pos_from = 0, pos_to = 0; // the shown position: the selection's index, tweened between
static Tween slide_tw;
static unsigned slide_ms = SLIDE_MS; // the slide's length: SLIDE_MS, or the glide's settle (glideRelease)
static bool slide_decel = false;	 // the slide eases out (the glide's settle) rather than UI_easeStandard
static HomeMinGlide glide;			 // a held UP/DOWN's glide (as Home's Minimal)
static int last_sel = -1;
static bool sprites = false; // this frame draws the names as GPU sprites (not under a context menu)
static MinOpen open_band;

static bool leaving = false; // A on a folder: the other names fading out before it opens
static Uint32 leave_start = 0;
typedef struct {
	bool active;
	bool back; // B: from the title down into the row
	Uint32 start;
	SDL_Rect row;	   // the name's row in the list (forward: where it was; back: where it lands, set on its frame)
	SDL_Rect title;	   // the title's text in the bar
	SDL_Surface* name; // the name, solid in the accent, as the list draws it (at the grow)
	SDL_Surface* text; // the title as the bar draws it
} Morph;
static Morph morph;
static bool morph_pending = false;	 // the leave ran; the morph starts if the list that opens is a Minimal one
static SDL_Surface* black_px = NULL; // one black pixel the GPU stretches over the bar's title while the name flies

static float clamp01(float v) {
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float currentPos(void) {
	if (glide.dir)
		return glide.pos;
	float t = tweenProgress(&slide_tw, slide_ms);
	return pos_from + (pos_to - pos_from) * (slide_decel ? UI_easeOutCubic(t) : UI_easeStandard(t));
}

// The names' fonts fetched again from the body's sizes: each frame and each input-side use starts here, since the
// font cache may close a size another page evicted (the same pointer comes back while it stays cached).
static bool fonts(void) {
	have_m = MinDraw_metricsFor(&body, &m);
	return have_m;
}

// A list, tab, screen size, scale, bottom row or accent change: drop what was composed for the last one, lay the body
// out again and snap to the selection.
static bool syncList(SDL_Surface* dst, int n, int lastScreen) {
	SDL_Color a = UI_accent();
	Uint32 accent = (Uint32)a.r << 16 | (Uint32)a.g << 8 | a.b;
	bool top_bar = MenuTabs_topRowKept();
	bool bottom_bar = MenuTabs_bottomBar();
	bool changed = top->serial != seen_top || MenuTabs_generation() != seen_gen || n != seen_n || dst->w != seen_w ||
				   View_scaleKey() != seen_scale || top_bar != seen_top_bar || bottom_bar != seen_bottom_bar ||
				   accent != seen_accent || lastScreen != SCREEN_GAMELIST;
	if (!changed)
		return false;
	seen_top = top->serial;
	seen_gen = MenuTabs_generation();
	seen_n = n;
	seen_w = dst->w;
	seen_scale = View_scaleKey();
	seen_top_bar = top_bar;
	seen_bottom_bar = bottom_bar;
	seen_accent = accent;
	MinBody_compute(dst->w, dst->h, pxPerDp(), UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).minimal_name_dp,
					top_bar ? BAR_HEIGHT : 0, bottom_bar ? BAR_HEIGHT : 0, &body);
	fonts();
	MinNames_clear(&names);
	return true;
}

static const char* nameOf(int i, char* buf, size_t size) {
	return GameList_entryName((Entry*)top->entries->items[i], buf, size);
}

static MinName* nameFor(int i, int sel) {
	char buf[MAX_PATH];
	return MinNames_get(&names, &m, i, sel, nameOf(i, buf, sizeof(buf)), MinBody_nameRoom(&body, 0));
}

// Name i's top on the screen at the shown position p.
static int nameY(int i, float p) {
	return (int)lroundf(MinBody_nameY(&body, i, p, true));
}

// What a name keeps of its alpha (and how far below its place it is) in the transitions: the others fading out on A,
// the new list's names rising in after a list opened (k: its place from the top of the screen), the parent's fading
// back in around the name dropping into its row.
static float transitionAlpha(int i, int sel, int k, int* rise) {
	*rise = 0;
	float a = i == sel ? 1.0f : MinOpen_othersAlpha(&open_band);
	if (leaving && i != sel)
		a *= 1.0f - clamp01((SDL_GetTicks() - leave_start) / (float)MIN_LEAVE_MS);
	if (morph.active) {
		float t = (float)(SDL_GetTicks() - morph.start);
		if (morph.back) {
			if (i == sel) // the flying name lands here
				return 0.0f;
			a *= clamp01((t - RISE_DELAY_MS) / (float)RISE_MS);
		} else {
			float e = UI_easeOutCubic((t - RISE_DELAY_MS - k * RISE_STAGGER_MS) / (float)RISE_MS);
			*rise = (int)lroundf((1.0f - e) * NX_DP(RISE_DP));
			a *= e;
		}
	}
	return a;
}

// Name i on its line: the outline on the ladder giving way to the solid as it fills, grown from its top left.
static void drawName(SDL_Surface* dst, int i, float p, int sel, int k, const SDL_Rect* clip) {
	int rise;
	float ta = transitionAlpha(i, sel, k, &rise);
	if (ta <= 0.0f)
		return;
	MinDraw_nameAt(nameFor(i, sel), &m, body.x, nameY(i, p) + rise, MinBody_alpha(&body, i, p, true) * ta,
				   MinBody_fill(i, p, true), MinBody_scale(i, p, true), clip, sprites, dst);
}

static void morphFree(void) {
	GFX_freeSurfaceAndTexture(morph.name);
	GFX_freeSurfaceAndTexture(morph.text);
	morph = (Morph){0};
}

// The name between its row and the title: scaled from its grow down to the title's height as it flies, crossfading
// into the title as the bar draws it; forward, the bar's own title stays covered until the name has landed there.
static void drawMorph(SDL_Surface* dst) {
	if (!morph.active)
		return;
	float t = clamp01((SDL_GetTicks() - morph.start) / (float)MORPH_MS);
	float k = UI_easeStandard(morph.back ? 1.0f - t : t); // 0: at the row, 1: at the title
	SDL_Rect whole = {0, 0, dst->w, dst->h};
	if (!morph.back && t < 1.0f) {
		if (!black_px) {
			black_px = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_ARGB8888);
			if (black_px)
				SDL_FillRect(black_px, NULL, 0xFF000000u);
		}
		int pad = NX_DP(4);
		SDL_Rect cover = {morph.title.x - pad, 0, morph.title.w + 2 * pad, barPx()};
		MinDraw_blit(black_px, cover, 1.0f, &whole, 255, sprites, dst);
	}
	float s = body.pitch > 0 ? MINBODY_GROW + ((float)morph.title.h / body.pitch - MINBODY_GROW) * k : 1.0f;
	float x = morph.row.x + (morph.title.x - morph.row.x) * k;
	float y = morph.row.y + (morph.title.y - morph.row.y) * k;
	if (morph.name)
		MinDraw_blit(morph.name,
					 (SDL_Rect){(int)lroundf(x - m.outline * s), (int)lroundf(y - m.outline * s),
								(int)lroundf(morph.name->w * s), (int)lroundf(morph.name->h * s)},
					 1.0f - k, &whole, 255, sprites, dst);
	if (morph.text)
		MinDraw_blit(morph.text, (SDL_Rect){(int)lroundf(x), (int)lroundf(y), 0, 0}, k, &whole, 255, sprites, dst);
}

// The title's name the bar draws over this list (nextui's listTitle, at the game lists' gutter), and its rect. None
// while the bar draws no name (console lists follow Games > PAGE TITLE: Console, others Top row > Tab name).
static SDL_Surface* titleSurface(SDL_Rect* r) {
	TTF_Font* f = GameList_titleFont();
	if (!f || !top || !top->name || !top->path)
		return NULL;
	bool is_console = prefixMatch(ROMS_PATH, top->path) && !exactMatch(ROMS_PATH, top->path);
	if (!(is_console ? CFG_getTitleConsole() : CFG_getTabName()))
		return NULL;
	char* name = top->name;
	trimSortingMeta(&name);
	char caps[MIN_LINE_MAX], fitted[MIN_LINE_MAX];
	GameList_titleText(name, caps, sizeof(caps));
	MinDraw_ellipsize(f, caps, fitted, screen ? screen->w * 8 / 10 : 0);
	SDL_Surface* s = fitted[0] ? GFX_renderText(f, fitted, COLOR_GRAY) : NULL;
	if (!s)
		return NULL;
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	*r = (SDL_Rect){NX_DP(NX_MENU_GUTTER_DP), (UI_menuBarHeight() - s->h) / 2, s->w, s->h};
	return s;
}

// The selected name solid in the accent as the list draws it (before the grow), and its row on the screen.
static SDL_Surface* rowSurface(SDL_Rect* r) {
	int n = top ? top->entries->count : 0;
	if (!screen || n <= 0 || !fonts())
		return NULL;
	int sel = View_selectedIndex(n);
	MinName* s = nameFor(sel, sel);
	SDL_Color acc = UI_accent();
	acc.a = 255;
	*r = (SDL_Rect){body.x, nameY(sel, currentPos()), s->text_w, body.pitch};
	return MinDraw_name(&m, s->text, acc, false);
}

bool MinView_afterOpen(bool opened_list) {
	bool pending = morph_pending;
	morph_pending = false;
	if (!pending || !opened_list || !MinView_active() || !animationsOn()) {
		morphFree();
		return false;
	}
	GFX_freeSurfaceAndTexture(morph.text);
	morph.text = titleSurface(&morph.title);
	if (!morph.text) { // no name in the title to fly into
		morphFree();
		return false;
	}
	morph.back = false;
	morph.start = SDL_GetTicks();
	morph.active = true;
	return true;
}

void MinView_beforeBack(void) {
	morphFree();
	if (!MinView_active() || !animationsOn() || !have_m)
		return;
	morph.text = titleSurface(&morph.title); // the title the bar draws now: where the name flies down from
}

bool MinView_afterBack(void) {
	if (!morph.text || !MinView_active() || !screen) {
		morphFree();
		return false;
	}
	// the parent's body and names are this frame's: built now, before its first draw
	syncList(screen, top->entries->count, SCREEN_GAMELIST);
	last_sel = -1;
	pos_from = pos_to = (float)View_selectedIndex(top->entries->count);
	slide_tw.active = false;
	glide.dir = 0;
	morph.name = rowSurface(&morph.row);
	if (!morph.name) {
		morphFree();
		return false;
	}
	morph.back = true;
	morph.start = SDL_GetTicks();
	morph.active = true;
	return true;
}

// The selected name's whole text on the List's marquee while the names hold still and its own was cut (a name that
// fits never scrolls: the grown font measures a little wider than the grow, which would scroll it by a pixel or two);
// else none.
static void marquee(int n, int sel, float p) {
	bool still = n > 0 && fonts() && sprites && !slide_tw.active && !glide.dir && !open_band.active && !leaving &&
				 !morph.active;
	MinName* s = still ? nameFor(sel, sel) : NULL;
	char buf[MAX_PATH];
	const char* whole = s ? nameOf(sel, buf, sizeof(buf)) : NULL;
	if (!s || !s->solid || !s->text[0] || !whole || strcmp(s->text, whole) == 0) {
		GameList_minimalMarquee(NULL, NULL, 0, 0, 0, (SDL_Color){0}, NULL);
		return;
	}
	SDL_Color acc = UI_accent();
	acc.a = 255;
	GameList_minimalMarquee(whole, m.grown, body.x, nameY(sel, p), (int)(s->room * MINBODY_GROW), acc,
							PLAT_textureForSurface(s->solid));
}

bool MinView_active(void) {
	return GameList_currentStyle() == MENU_STYLE_MINIMAL && !Home_active();
}

void MinView_render(SDL_Surface* dst, int lastScreen) {
	if (!dst || !top)
		return;
	int n = top->entries->count;
	bool snap = syncList(dst, n, lastScreen);
	fonts();
	SDL_FillRect(dst, &(SDL_Rect){0, body.top, dst->w, body.bottom - body.top}, SDL_MapRGBA(dst->format, 0, 0, 0, 255));
	if (n <= 0 || !have_m || body.bottom <= body.top) {
		last_sel = -1;
		slide_tw.active = false;
		glide.dir = 0;
		if (morph.active)
			morphFree();
		if (n <= 0)
			UI_renderCenteredMessage(dst, GameList_emptyText());
		marquee(0, 0, 0);
		return;
	}

	// a one-name move slides; anything farther (a wrap, a page, a letter, a new list) snaps
	// (a held glide moves the names itself, glideStep)
	int sel = View_selectedIndex(n);
	if (snap)
		glide.dir = 0;
	if (glide.dir)
		; // glideStep placed them
	else if (snap || last_sel < 0 || abs(sel - last_sel) != 1 || !animationsOn()) {
		pos_from = pos_to = (float)sel;
		slide_tw.active = false;
	} else if (sel != last_sel) {
		pos_from = currentPos();
		pos_to = (float)sel;
		slide_ms = SLIDE_MS;
		slide_decel = false;
		tweenStart(&slide_tw);
	}
	last_sel = sel;
	float p = currentPos();

	SDL_Rect clip = {0, body.top, dst->w, body.bottom - body.top};
	sprites = !ContextMenu_isOpen();
	RowView_beginSprites(sprites); // marks the frame as a sprite frame (the host uploads only the bars)
	SDL_Rect prev_clip;
	SDL_GetClipRect(dst, &prev_clip);
	SDL_SetClipRect(dst, &clip);
	int first, end;
	MinBody_window(&body, p, n, &first, &end);
	for (int i = first; i < end; i++) // k: its place from the top, so the top one rises first
		drawName(dst, i, p, sel, i - first, &clip);
	if (morph.active && morph.back) // where the name lands: its row on this frame
		morph.row.y = nameY(sel, p);
	SDL_SetClipRect(dst, &prev_clip);
	// unclipped: a dropped bottom row's dim lies below the band
	GameList_bodyFades(dst, body.top, body.bottom, body.fade, MinBody_moreAbove(&body, p, true),
					   MinBody_moreBelow(&body, n, p, true), sprites);
	drawMorph(dst);
	MinOpen_draw(&open_band, &m, sprites, dst); // over everything, the bars included
	marquee(n, sel, p);							// last: a scrolling strip presents the frame itself
	RowView_beginSprites(false);
	sprites = false;
}

static void selectName(int i, int n) {
	top->selected = i;
	ListWindow_selectAtTop(n, GameList_rowCount(), i, &top->start, &top->end); // a later switch to List finds it
}

// A on the selection: a folder's name gets ready to become the next list's title (the others fade out first); a
// game's or a tool's band starts on its row. False with Menu animations off (it opens straight away).
static bool openStart(int n) {
	if (!screen || !animationsOn() || !fonts())
		return false;
	int sel = View_selectedIndex(n);
	if (((Entry*)top->entries->items[sel])->type == ENTRY_DIR) {
		morphFree();
		morph.name = rowSurface(&morph.row);
		leaving = true;
		leave_start = SDL_GetTicks();
		return true;
	}
	float p = currentPos();
	MinName* s = nameFor(sel, sel);
	SDL_Rect from = {body.x, nameY(sel, p), s->text_w, body.pitch};
	return MinOpen_startName(&open_band, &m, s->text, from, MinBody_scale(sel, p, true));
}

// Let go: the names ease out into the next name the glide was heading for, from its speed (as Home's Minimal).
static void glideRelease(int n) {
	pos_from = glide.pos;
	int to = HomeMin_glideSettle(&glide, n, &slide_ms);
	pos_to = (float)to;
	slide_decel = true;
	tweenStart(&slide_tw);
	if (!slide_tw.active || pos_from == pos_to)
		slide_tw.active = false, pos_from = pos_to;
	if (to != View_selectedIndex(n))
		selectName(to, n);
	last_sel = to; // the render doesn't slide again to it
}

// A frame of a held glide: on at its speed, the selection the name nearest; let go (or the other way pressed), it
// settles. True while it glides.
static bool glideStep(int n, bool* dirty) {
	if (!glide.dir)
		return false;
	*dirty = true;
	if (n <= 0) {
		glide.dir = 0;
		return false;
	}
	if (!PAD_isPressed(glide.dir > 0 ? BTN_DOWN : BTN_UP) || PAD_isPressed(glide.dir > 0 ? BTN_UP : BTN_DOWN)) {
		glideRelease(n);
		return false;
	}
	int sel = (int)lroundf(HomeMin_glideStep(&glide, SDL_GetTicks(), n));
	if (sel != View_selectedIndex(n))
		selectName(sel, n);
	last_sel = sel;
	return true;
}

MinViewInput MinView_handleInput(unsigned long now, bool* dirty) {
	(void)now;
	if (open_band.active) { // the band: the item opens once it has gone dark; nothing else meanwhile
		*dirty = true;
		if (!MinOpen_done(&open_band))
			return MINVIEW_HANDLED;
		open_band.active = false;
		return MINVIEW_OPEN;
	}
	if (leaving) { // a folder: it opens once the others have faded out (MinView_afterOpen takes it from there)
		*dirty = true;
		if (SDL_GetTicks() - leave_start < MIN_LEAVE_MS)
			return MINVIEW_HANDLED;
		leaving = false;
		morph_pending = true;
		return MINVIEW_OPEN;
	}
	int n = top ? top->entries->count : 0;
	if (glideStep(n, dirty) && PAD_justPressed(BTN_A)) // A mid-glide: on the name it settles on
		glideRelease(n);
	if (n <= 0)
		return MINVIEW_PASS;
	if (PAD_justPressed(BTN_A)) {
		*dirty = true;
		return openStart(n) ? MINVIEW_HANDLED : MINVIEW_OPEN;
	}
	int btn = PAD_justRepeated(BTN_UP) ? BTN_UP : PAD_justRepeated(BTN_DOWN) ? BTN_DOWN
																			 : 0;
	if (!btn)
		return MINVIEW_PASS;
	if (!PAD_justPressed(btn) && animationsOn()) { // held: glide (from the first repeat on)
		int dir = btn == BTN_UP ? -1 : 1;
		if (glide.dir != dir) {
			HomeMin_glideStart(&glide, dir, currentPos(), SDL_GetTicks());
			slide_tw.active = false;
		}
		*dirty = true;
		return MINVIEW_HANDLED;
	}
	int sel = View_selectedIndex(n), to = sel + (btn == BTN_UP ? -1 : 1);
	if (to < 0 || to >= n) // a fresh press wraps to the other end; a held one stops
		to = PAD_justPressed(btn) && n > 1 ? (to < 0 ? n - 1 : 0) : sel;
	if (to != sel) {
		selectName(to, n);
		*dirty = true;
	}
	return MINVIEW_HANDLED;
}

bool MinView_animating(void) {
	if (!MinView_active()) {
		slide_tw.active = false;
		glide.dir = 0;
		open_band.active = false;
		leaving = false;
		morph_pending = false;
		morphFree();
		return false;
	}
	bool a = tweenTick(&slide_tw, slide_ms);
	if (a && !slide_tw.active)
		pos_from = pos_to;
	bool transition = false;
	if (morph.active) {
		Uint32 t = SDL_GetTicks() - morph.start, end = MORPH_MS;
		if (!morph.back && RISE_DELAY_MS + RISE_MS + 12 * RISE_STAGGER_MS > end)
			end = RISE_DELAY_MS + RISE_MS + 12 * RISE_STAGGER_MS; // the last names on screen still rising
		if (morph.back && RISE_DELAY_MS + RISE_MS > end)
			end = RISE_DELAY_MS + RISE_MS;
		if (t >= end)
			morphFree();
		transition = true; // one settled frame after
	}
	return a || open_band.active || leaving || transition || glide.dir;
}

void MinView_quit(void) {
	MinNames_clear(&names);
	seen_top = 0;
	MinOpen_free(&open_band);
	morphFree();
	GFX_freeSurfaceAndTexture(black_px);
	black_px = NULL;
}
