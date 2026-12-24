#include "ui_richlistview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api.h"
#include "defines.h"
#include "ui_accent.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h"
#include "ui_emptystate.h"
#include "ui_font.h"
#include "ui_list_layout.h"
#include "ui_menubar.h"

#define WIDE_ROW_H 40  // logical px
#define WIDE_IMG_GAP 6 // the thumbnail's margins, above and below together

// ---- Thumbnail cache ----

void UI_thumbCacheInit(UIThumbCache* t, int count, SDL_Surface* (*load)(void* ctx, int row), void* ctx) {
	*t = (UIThumbCache){.count = count, .load = load, .ctx = ctx};
	if (count <= 0)
		return;
	t->surfs = calloc(count, sizeof(*t->surfs));
	t->tried = calloc(count, sizeof(*t->tried));
}

SDL_Surface* UI_thumbCacheGet(UIThumbCache* t, int row) {
	if (!t->surfs || !t->tried || row < 0 || row >= t->count)
		return NULL;
	if (!t->tried[row]) {
		t->tried[row] = true;
		t->surfs[row] = t->load(t->ctx, row);
	}
	return t->surfs[row];
}

void UI_thumbCacheTickIdle(UIThumbCache* t) {
	while (t->tried && t->next < t->count && t->tried[t->next])
		t->next++;
	if (t->next < t->count)
		UI_thumbCacheGet(t, t->next);
}

void UI_thumbCacheFree(UIThumbCache* t) {
	for (int i = 0; t->surfs && i < t->count; i++)
		if (t->surfs[i])
			SDL_FreeSurface(t->surfs[i]);
	free(t->surfs);
	free(t->tried);
	*t = (UIThumbCache){0};
}

// ---- Layout ----

static ListLayout rich_layout(UIRichListStyle style, SDL_Surface* screen) {
	ListLayout layout = UI_calcListLayout(screen);
	int row_h = style == UI_RICHLIST_WIDE
					? SCALE1(WIDE_ROW_H)
					: UI_listFitRowHeight(layout.avail_bottom - layout.avail_top, SCALE1(PILL_SIZE) * 3 / 2);
	UI_listLayoutSetRowHeight(&layout, row_h, 0);
	if (layout.items_per_page < 1)
		layout.items_per_page = 1;
	return layout;
}

int UI_richListViewThumbSize(UIRichListStyle style, SDL_Surface* screen) {
	if (style == UI_RICHLIST_WIDE)
		return SCALE1(WIDE_ROW_H - WIDE_IMG_GAP);
	return UI_richRowImageSize(rich_layout(style, screen).item_h);
}

int UI_richListViewPageRows(UIRichListStyle style, SDL_Surface* screen) {
	return rich_layout(style, screen).items_per_page;
}

// The rows' fonts, fetched right where they are used (a UIFont pointer is only valid until the next UIFont_get).
static TTF_Font* title_font(UIRichListStyle style, int px) {
	TTF_Font* f = style == UI_RICHLIST_WIDE ? UI_textRole(UI_TEXT_LABEL, false) : UIFont_getPx(px, false);
	return f ? f : font.large;
}

static TTF_Font* second_font(int px) {
	TTF_Font* f = UIFont_getPx(px, false);
	return f ? f : font.small;
}

// A WIDE row's geometry: the thumbnail on the list text start with the capsule its margin left of it, running to where
// a list pill may end; each line's box 1.2 x its size with the glyphs centred, the pair centred in the row.
static RichRowPos wide_pos(SDL_Surface* screen, int row_h, int y) {
	RichRowPos pos;
	int pad = SCALE1(WIDE_IMG_GAP) / 2;
	pos.capsule_x = UI_listTextX() - pad;
	if (pos.capsule_x < 0)
		pos.capsule_x = 0;
	pos.capsule_w = screen->w - UI_listEdgeInset() - pos.capsule_x;
	pos.image_x = pos.capsule_x + pad;
	pos.image_y = y + pad;
	pos.image_size = SCALE1(WIDE_ROW_H - WIDE_IMG_GAP);
	pos.text_x = pos.image_x + pos.image_size + NX_DP(NX_RICH_LIST_GAP_DP);
	pos.text_max_width = pos.capsule_x + pos.capsule_w - row_h / 2 - pos.text_x;
	if (pos.text_max_width < 0)
		pos.text_max_width = 0;

	pos.title_px = UI_textRolePx(UI_TEXT_LABEL);
	pos.second_px = UI_textRolePx(UI_TEXT_SECONDARY);
	int title_box = (int)(pos.title_px * 1.2f + 0.5f);
	int second_box = (int)(pos.second_px * 1.2f + 0.5f);
	int top = y + (row_h - title_box - second_box) / 2;
	pos.title_y = top + (title_box - TTF_FontHeight(title_font(UI_RICHLIST_WIDE, pos.title_px))) / 2;
	pos.second_y = top + title_box + (second_box - TTF_FontHeight(second_font(pos.second_px))) / 2;
	return pos;
}

static RichRowPos row_pos(const UIRichListView* v, SDL_Surface* screen, const ListLayout* layout,
						  const UIRichListRow* row, int y) {
	if (v->style == UI_RICHLIST_WIDE)
		return wide_pos(screen, layout->item_h, y);
	// the capsule hugs the longer line: the whole second line's width
	char second[256] = "";
	size_t used = 0;
	for (int i = 0; i < UI_RICHLIST_SPANS && row->spans[i].text && used < sizeof(second) - 1; i++) {
		snprintf(second + used, sizeof(second) - used, "%s", row->spans[i].text);
		used += strlen(second + used);
	}
	return UI_renderRichRow(screen, layout, row->title, second, y, false);
}

// ---- Drawing ----

static void get_row(UIRichListView* v, int i, UIRichListRow* out) {
	memset(out, 0, sizeof(*out));
	if (v->get_row)
		v->get_row(v->ctx, i, out);
	if (!out->title)
		out->title = "";
}

// Draw text within max_w px. Returns its width, or -1 when it didn't fit (cut, or ended in "...").
static int draw_text(SDL_Surface* screen, TTF_Font* f, const char* text, SDL_Color color, int x, int y, int max_w,
					 bool ellipsis) {
	if (!f || !text || !text[0])
		return 0;
	if (max_w <= 0)
		return -1;
	char fit[256];
	bool over = false;
	if (ellipsis) {
		int w = 0;
		GFX_measureText(f, text, &w, NULL);
		if (w > max_w) {
			over = true;
			if (GFX_truncateText(f, text, fit, sizeof(fit), max_w, 0) > max_w)
				return -1; // not even the ellipsis fits
			text = fit;
		}
	}
	// the cache's surface isn't ours to free; it refuses oversized strings
	SDL_Surface* s = GFX_getCachedText(f, text, color);
	bool owned = !s;
	if (!s)
		s = GFX_renderText(f, text, color);
	if (!s)
		return 0;
	int w = s->w;
	if (w > max_w && !ellipsis) {
		over = true;
		w = max_w;
	}
	SDL_BlitSurface(s, &(SDL_Rect){0, 0, w, s->h}, screen, &(SDL_Rect){x, y});
	if (owned)
		SDL_FreeSurface(s);
	return over ? -1 : w;
}

static void draw_thumb(const UIRichListView* v, SDL_Surface* screen, SDL_Surface* thumb, const RichRowPos* pos) {
	int size = pos->image_size;
	if (thumb) {
		SDL_BlitScaled(thumb, NULL, screen, &(SDL_Rect){pos->image_x, pos->image_y, size, size});
	} else if (v->fallback_asset) {
		UI_fillRoundedRect(screen, pos->image_x, pos->image_y, size, size, size / 2,
						   SDL_MapRGB(screen->format, TRIAD_DARK_GRAY));
		SDL_Rect r;
		GFX_assetRect(v->fallback_asset, &r);
		GFX_blitAssetColor(v->fallback_asset, NULL, screen,
						   &(SDL_Rect){pos->image_x + (size - r.w) / 2, pos->image_y + (size - r.h) / 2}, THEME_COLOR1);
	}
}

// The selected row's capsule, gliding there when the list does. Returns where it is drawn.
static ListGlideFrame draw_capsule(UIRichListView* v, SDL_Surface* screen, const ListLayout* layout,
								   const RichRowPos* pos, int sel_y) {
	ListGlide* g = &v->glide_state;
	int row_h = layout->item_h;
	bool changed = !g->list_id || v->list_id != g->list_id;
	g->list_id = v->list_id;
	if (changed || sel_y != g->prev_target_y) {
		// a jump over more than a row (a wrap) snaps: UI_fillRoundedRect's corners ignore the clip, so the capsule
		// can't come in from outside the rows as the ListView's does
		bool animate = v->glide && !changed && (g->anim.active || abs(sel_y - g->anim.current_y) <= row_h);
		UI_pillAnimSetTarget(&g->anim, sel_y, pos->capsule_w, animate);
		g->prev_target_y = sel_y;
	}
	ListGlideFrame f;
	f.pill_y = UI_pillAnimTick(&g->anim);
	f.animating = UI_pillAnimIsActive(&g->anim);
	if (!f.animating) // a width change without a move (new text) snaps
		g->anim.current_w = g->anim.target_w = pos->capsule_w;

	UI_fillRoundedRect(screen, pos->capsule_x, f.pill_y, g->anim.current_w, row_h, row_h / 2,
					   UI_accentMapped(screen->format));
	return f;
}

static void drop_marquee(UIRichListView* v) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	ScrollText_clear(&v->marquee_state);
}

static void draw_empty(const UIRichListView* v, SDL_Surface* screen) {
	if (!v->empty_title)
		return;
	const char* b_label = "BACK";
	for (int i = 0; v->hint_pairs && v->hint_pairs[i] && v->hint_pairs[i + 1]; i += 2) {
		if (strcmp(v->hint_pairs[i], "B") == 0) {
			b_label = v->hint_pairs[i + 1];
			break;
		}
	}
	UI_renderEmptyStateButtons(screen, v->empty_title, v->empty_subtitle, (char*[]){"B", (char*)b_label, NULL});
}

void UI_richListViewRender(UIRichListView* v, SDL_Surface* screen) {
	if (v->marquee && (v->list_id != v->drawn_id || v->count != v->drawn_count))
		drop_marquee(v);
	v->drawn_id = v->list_id;
	v->drawn_count = v->count;
	v->input_pending = false;

	if (v->title)
		UI_renderMenuBar(screen, v->title);
	if (v->count <= 0) {
		v->selected = v->scroll = 0;
		draw_empty(v, screen);
		return;
	}
	if (v->selected >= v->count)
		v->selected = v->count - 1;
	if (v->selected < 0)
		v->selected = 0;

	ListLayout layout = rich_layout(v->style, screen);
	int rows = layout.items_per_page;
	v->scroll = UI_scrollKeepClear(v->selected, v->scroll, rows, v->count); // a row clear of the scroll fades

	UIRichListRow row;
	int sel_y = layout.list_y + (v->selected - v->scroll) * layout.item_h;
	get_row(v, v->selected, &row);
	RichRowPos sel_pos = row_pos(v, screen, &layout, &row, sel_y);
	ListGlideFrame glide = draw_capsule(v, screen, &layout, &sel_pos, sel_y);
	v->drawn_title_px = sel_pos.title_px;
	if (v->marquee && glide.animating)
		drop_marquee(v); // the row left behind stops scrolling

	for (int r = 0; r < rows && v->scroll + r < v->count; r++) {
		int i = v->scroll + r;
		int y = layout.list_y + r * layout.item_h;
		bool sel = UI_listGlideRowSelected(&glide, y, layout.item_h);
		SDL_Color ink = UI_getListTextColor(sel);
		get_row(v, i, &row);
		RichRowPos pos = row_pos(v, screen, &layout, &row, y);

		draw_thumb(v, screen, row.thumb, &pos);

		TTF_Font* f = title_font(v->style, pos.title_px);
		if (v->marquee && i == v->selected && !glide.animating)
			UI_renderListItemText(screen, &v->marquee_state, row.title, f, pos.text_x, pos.title_y,
								  pos.text_max_width, true);
		else
			draw_text(screen, f, row.title, !sel && row.title_color ? *row.title_color : ink, pos.text_x, pos.title_y,
					  pos.text_max_width, v->ellipsis);

		f = second_font(pos.second_px);
		int x = pos.text_x, end = pos.text_x + pos.text_max_width;
		for (int k = 0; k < UI_RICHLIST_SPANS && row.spans[k].text; k++) {
			int w = draw_text(screen, f, row.spans[k].text, sel ? ink : row.spans[k].color, x, pos.second_y, end - x,
							  v->ellipsis);
			if (w < 0)
				break; // the rest of the line is past the end
			x += w;
		}
	}

	UI_renderScrollIndicatorsAt(screen, &layout, v->scroll, rows, v->count);
	if (v->hint_pairs)
		UI_renderButtonHintBar(screen, v->hint_pairs);
}

// ---- Input and loop ----

ListViewAction UI_richListViewHandleInput(UIRichListView* v) {
	ListViewAction a = {LISTVIEW_NONE, -1, 0};
	if (v->count > 0) {
		int prev = v->selected;
		if (PAD_justRepeated(BTN_UP))
			v->selected = v->selected > 0 ? v->selected - 1 : v->count - 1;
		else if (PAD_justRepeated(BTN_DOWN))
			v->selected = v->selected + 1 < v->count ? v->selected + 1 : 0;
		if (v->selected != prev)
			v->input_pending = true;
		a.index = v->selected;
	}
	if (PAD_justPressed(BTN_A)) {
		a.type = v->count > 0 ? LISTVIEW_ACTIVATED : LISTVIEW_BUTTON;
		a.btn = v->count > 0 ? 0 : BTN_A;
	} else if (PAD_justPressed(BTN_B)) {
		a.type = LISTVIEW_BACK;
	} else if (PAD_justPressed(BTN_X)) {
		a.type = LISTVIEW_BUTTON;
		a.btn = BTN_X;
	} else if (PAD_justPressed(BTN_Y)) {
		a.type = LISTVIEW_BUTTON;
		a.btn = BTN_Y;
	}
	return a;
}

bool UI_richListViewBusy(UIRichListView* v) {
	return v->input_pending || UI_listGlideActive(&v->glide_state) ||
		   (v->marquee && ScrollText_needsRender(&v->marquee_state));
}

void UI_richListViewTickIdle(UIRichListView* v) {
	if (!v->marquee)
		return;
	ScrollText_activateAfterDelay(&v->marquee_state);
	if (ScrollText_isScrolling(&v->marquee_state)) {
		// the title's font may have been closed since the last frame: fetch it again
		v->marquee_state.last_font = title_font(v->style, v->drawn_title_px);
		ScrollText_animateOnly(&v->marquee_state);
	}
}

void UI_richListViewReset(UIRichListView* v, int count, const void* list_id) {
	v->count = count;
	v->list_id = list_id;
	v->selected = 0;
	v->scroll = 0;
	v->glide_state = (ListGlide){0};
	v->input_pending = true;
	drop_marquee(v);
}
