// Unified list widget: render + state + input for the OS's pill lists,
// composed from the ui_list.c primitives (glide core, marquee, pill
// helpers).
#include <stdlib.h>
#include <string.h>
#include "ui_listview.h"
#include "initial_jump.h"
#include "list_nav.h"
#include "api.h"
#include "defines.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_emptystate.h"
#include "ui_list_layout.h"

#define LISTVIEW_ICON_SIZE 24 // logical px, SCALE1'd at draw
#define LISTVIEW_ICON_SPACING 6
#define LISTVIEW_MAX_VISIBLE 32 // list_h / (item_h*3/4) tops out well below this

static void get_row_safe(ListView* v, int i, bool selected, ListViewRow* out) {
	memset(out, 0, sizeof(*out));
	// Provider may not be wired yet: full-mode callers UI_listViewReset on
	// module entry, but get_row/ctx are only assigned by the first render -
	// input runs first that frame.
	if (v->get_row)
		v->get_row(v->ctx, i, selected, out);
	if (!out->label)
		out->label = ""; // normalizes both the provider and no-provider paths
}

static bool row_is_header(ListView* v, int i) {
	ListViewRow row;
	get_row_safe(v, i, false, &row);
	return row.is_header;
}

static bool row_is_header_cb(void* v, int i) {
	return row_is_header(v, i);
}

// Header rows' layout: ListNav_rowHeight (a quarter-row gap above, a half-row label band, a quarter-row gap below).
static int row_height(ListView* v, int i, int item_h) {
	return ListNav_rowHeight(row_is_header(v, i), i, item_h);
}

// A list in the large font is a main list: its text per device (UI_mainListFont).
static bool is_main_list(ListView* v) {
	return !v->font || v->font == font.large;
}

static TTF_Font* row_font(ListView* v) {
	return is_main_list(v) ? UI_mainListFont() : v->font;
}

// Selectable-row steps over the headers (ListNav_step, ListNav_nearest, ListNav_adjacent).
static int step_selectable(ListView* v, int from, int dir) {
	return ListNav_step(v->count, v->no_wrap, from, dir, row_is_header_cb, v);
}

static int nearest_selectable(ListView* v, int target, int dir) {
	return ListNav_nearest(v->count, target, dir, row_is_header_cb, v);
}

static bool adjacent_selectable(ListView* v, int a, int b) {
	return ListNav_adjacent(a, b, row_is_header_cb, v);
}

ListViewAction UI_listViewHandleInput(ListView* v) {
	ListViewAction a = {LISTVIEW_NONE, v->count > 0 ? v->selected : -1, 0};

	if (v->count > 0) {
		int page = v->last_visible > 0 ? v->last_visible : 1;
		int prev = v->selected;
		if (PAD_justRepeated(BTN_UP)) {
			v->selected = step_selectable(v, v->selected, -1);
		} else if (PAD_justRepeated(BTN_DOWN)) {
			v->selected = step_selectable(v, v->selected, +1);
		} else if (!v->no_lr_paging && PAD_justRepeated(BTN_LEFT)) {
			v->selected = nearest_selectable(v, v->selected - page, -1);
		} else if (!v->no_lr_paging && PAD_justRepeated(BTN_RIGHT)) {
			v->selected = nearest_selectable(v, v->selected + page, +1);
		}
		if (v->selected != prev) {
			v->input_pending = true;
			a.index = v->selected;
		}
	}

	if (PAD_justPressed(BTN_A) && v->count > 0 &&
		!row_is_header(v, v->selected)) {
		a.type = LISTVIEW_ACTIVATED;
		return a;
	}
	if (PAD_justPressed(BTN_A) && v->count == 0) {
		// Empty list: report A as a button so empty-state actions (e.g. an
		// advertised A/NEW) can fire; index is already -1.
		a.type = LISTVIEW_BUTTON;
		a.btn = BTN_A;
		return a;
	}
	if (PAD_justPressed(BTN_B)) {
		a.type = LISTVIEW_BACK;
		return a;
	}
	if (PAD_tappedMenu(SDL_GetTicks())) {
		a.type = LISTVIEW_MENU;
		return a;
	}
	if (PAD_justPressed(BTN_X)) {
		a.type = LISTVIEW_BUTTON;
		a.btn = BTN_X;
		return a;
	}
	if (PAD_justPressed(BTN_Y)) {
		a.type = LISTVIEW_BUTTON;
		a.btn = BTN_Y;
		return a;
	}
	return a;
}

// First letter of row i's label (its jump_label when set), uppercased
// ('a'-'z' -> 'A'-'Z'); leading spaces skipped. Used only by the initial-jump
// navigation below.
static char row_initial(void* ctx, int i) {
	ListViewRow row;
	get_row_safe((ListView*)ctx, i, false, &row);
	return InitialJump_labelInitial(row.jump_label ? row.jump_label : row.label);
}

bool UI_listViewJumpInitial(ListView* v, int dir) {
	if (!v || v->count <= 1)
		return false;
	int n = v->count;
	int target = InitialJump_target(n, v->selected, dir, row_initial, v);
	if (target < 0)
		return false; // already in the first/last letter group
	if (row_is_header(v, target))
		target = nearest_selectable(v, target, dir > 0 ? +1 : -1);
	if (target < 0 || target >= n || target == v->selected)
		return false;
	v->selected = target;
	v->input_pending = true;
	return true;
}

void UI_listViewReset(ListView* v, int count, const void* list_id) {
	v->count = count;
	v->list_id = list_id;
	v->selected = 0;
	v->scroll = 0;
	v->drawn_id = list_id;
	v->drawn_count = count;
	v->prev_selected = -1;
	v->input_pending = true;
	GFX_clearLayers(LAYER_SCROLLTEXT);
	ScrollText_clear(&v->marquee);
	// glide: the list_id change (or same-id relocation's own travel) is
	// handled by UI_listGlideDrawAtY on the next render.
}

bool UI_listViewBusy(ListView* v) {
	return v->input_pending || UI_listGlideActive(&v->glide) ||
		   ScrollText_needsRender(&v->marquee);
}

void UI_listViewTickIdle(ListView* v) {
	ScrollText_activateAfterDelay(&v->marquee);
	if (ScrollText_isScrolling(&v->marquee))
		ScrollText_animateOnly(&v->marquee);
}

// The widest a row's pill may be: the list's, less the room its annotation takes on the right margin, so a long label
// ends before it. A very long annotation still leaves the label a third of the list.
static int lv_row_max_width(SDL_Surface* screen, const ListViewRow* row, int max_width) {
	if (!row->annotation || !row->annotation[0])
		return max_width;
	int ann_w = 0;
	GFX_measureText(font.tiny, row->annotation, &ann_w, NULL);
	int limit = screen->w - UI_listTextX() - ann_w - SCALE1(BUTTON_PADDING) - UI_listPillX();
	if (limit < max_width / 3)
		limit = max_width / 3;
	return limit < max_width ? limit : max_width;
}

// A header's or an annotation's text from the text cache (*owned false: the cache's, not to free), else rendered
// (*owned true): a list redrawn every frame of a glide rasterizes none of them again.
static SDL_Surface* lv_text(TTF_Font* f, const char* text, SDL_Color c, bool* owned) {
	SDL_Surface* s = GFX_getCachedText(f, text, c);
	*owned = false;
	if (!s) {
		s = GFX_renderText(f, text, c);
		*owned = true;
	}
	return s;
}

void UI_listViewRender(ListView* v, SDL_Surface* screen) {
	// 1. Guards. Defensive twin of UI_listViewReset: clears the marquee and
	// lets the id change snap the glide, but preserves selected/scroll -
	// hosted callers (settings page stack) sync a restored cursor before
	// calling render, and full-mode callers are expected to have called
	// UI_listViewReset themselves. Selection is clamped below either way.
	if (v->list_id != v->drawn_id || v->count != v->drawn_count) {
		v->drawn_id = v->list_id;
		v->drawn_count = v->count;
		v->prev_selected = -1;
		GFX_clearLayers(LAYER_SCROLLTEXT);
		ScrollText_clear(&v->marquee);
	}
	v->input_pending = false;

	// list_y_override: the band starts under the caller's own header (its top margin strip included)
	ListLayout layout = v->list_y_override > 0
							? UI_calcListLayoutEx(screen, v->list_y_override, -1, SCALE1(PILL_SIZE), 0)
							: UI_calcListLayout(screen);
	if (v->max_width_override > 0)
		layout.max_width = v->max_width_override;
	// the rows against the caller's header instead of centred in the band (the half of the leftover above them
	// read as a gap under a header such as Xtras' tabs, a wide one at a large UI scale)
	if (v->list_anchor_top && v->list_y_override > 0) {
		int shift = layout.list_y - layout.strip - v->list_y_override;
		if (shift > 0) {
			layout.list_y -= shift;
		}
	}

	if (v->title)
		UI_renderMenuBar(screen, v->title);

	if (v->count == 0) {
		v->last_visible = 0;
		if (v->empty_title) {
			if (v->empty_btn_pairs)
				UI_renderEmptyStateButtons(screen, v->empty_title,
										   v->empty_subtitle, v->empty_btn_pairs);
			else {
				// B's label as the screen's hints have it (EXIT at a tool's first level, BACK deeper)
				const char* b_label = "BACK";
				for (int i = 0; v->hint_pairs && v->hint_pairs[i] && v->hint_pairs[i + 1]; i += 2) {
					if (strcmp(v->hint_pairs[i], "B") == 0) {
						b_label = v->hint_pairs[i + 1];
						break;
					}
				}
				if (v->empty_y_label)
					UI_renderEmptyStateButtons(screen, v->empty_title, v->empty_subtitle,
											   (char*[]){"B", (char*)b_label, "Y", (char*)v->empty_y_label, NULL});
				else
					UI_renderEmptyStateButtons(screen, v->empty_title, v->empty_subtitle,
											   (char*[]){"B", (char*)b_label, NULL});
			}
		} else if (v->hint_pairs) {
			UI_renderButtonHintBar(screen, v->hint_pairs);
		}
		return;
	}

	// Clamp selection into [0, count) and off headers.
	if (v->selected < 0)
		v->selected = 0;
	if (v->selected >= v->count)
		v->selected = v->count - 1;
	if (row_is_header(v, v->selected))
		v->selected = nearest_selectable(v, v->selected, +1);
	bool sel_is_header = row_is_header(v, v->selected); // all-header list

	// 2. Pixel-based scroll windowing: walk heights from scroll until the
	// band is filled; advance scroll until selected is fully visible, a row
	// clear of the scroll fades. Uniform rows degenerate to UI_scrollKeepClear.
	int visible = 0;
	int first = ListNav_windowKeepClear(v->count, v->selected, v->scroll, layout.list_h, layout.item_h,
										LISTVIEW_MAX_VISIBLE, row_is_header_cb, v, &visible);
	v->scroll = first;
	v->last_visible = visible;

	// 3. Glide pre-pass: per-row y in the same walk, selected row's pill
	// width (label truncation + badge reservation via the prefix path).
	int y_at[LISTVIEW_MAX_VISIBLE];
	int yy = layout.list_y;
	int sel_y = layout.list_y;
	int band_y = -1;
	int band_end = layout.list_y;
	for (int n = 0; n < visible; n++) {
		int i = first + n;
		bool hdr = row_is_header(v, i);
		y_at[n] = yy;
		if (!hdr && band_y < 0)
			band_y = yy; // pill band starts at the first entry row
		if (i == v->selected)
			sel_y = yy;
		yy += row_height(v, i, layout.item_h);
		if (!hdr)
			band_end = yy; // ...and ends after the last entry row
	}
	if (band_y < 0)
		band_y = layout.list_y;
	int band_h = band_end - band_y;

	char sel_trunc[256];
	ListViewRow sel_row;
	int sel_pill_w = 0;
	if (!sel_is_header) {
		get_row_safe(v, v->selected, true, &sel_row);
		int sel_prefix = 0;
		if (sel_row.icon)
			sel_prefix += SCALE1(LISTVIEW_ICON_SIZE + LISTVIEW_ICON_SPACING);
		if (sel_row.badge && sel_row.badge[0]) {
			int btw = 0, bth = 0;
			GFX_measureText(font.tiny, sel_row.badge, &btw, &bth);
			sel_prefix += btw + SCALE1(PADDING);
		}
		sel_pill_w = UI_calcListPillWidth(row_font(v), sel_row.label, sel_trunc,
										  lv_row_max_width(screen, &sel_row, layout.max_width), sel_prefix);
	}

	// Adjacent-step-across-header pre-target: an
	// adjacent selection step whose pixel travel exceeds one row (a header
	// sits between) must read as continuous travel, not the core's
	// edge-entry jump. Pre-target the anim from its true position and mark
	// the target seen; UI_listGlideDrawAtY below then just ticks.
	if (v->list_id == v->glide.list_id && !UI_listGlideActive(&v->glide) &&
		adjacent_selectable(v, v->prev_selected, v->selected) &&
		sel_y != v->glide.prev_target_y &&
		abs(sel_y - v->glide.anim.current_y) > layout.item_h) {
		UI_pillAnimSetTarget(&v->glide.anim, sel_y, sel_pill_w, true);
		v->glide.prev_target_y = sel_y;
	}
	v->prev_selected = v->selected;

	ListGlideFrame gf = UI_listGlideDrawAtY(&v->glide, screen, v->list_id,
											sel_y, band_y, band_h,
											layout.item_h, sel_pill_w, true);

	// 4. Row loop.
	char truncated[256];
	for (int n = 0; n < visible; n++) {
		int i = first + n;
		int y = y_at[n];
		bool row_sel = !sel_is_header &&
					   UI_listGlideRowSelected(&gf, y, layout.item_h);
		ListViewRow row;
		get_row_safe(v, i, row_sel, &row);

		if (row.is_header) {
			int label_y = y + ListNav_headerTopGap(i, layout.item_h);
			int h = layout.item_h / 2;
			bool owned;
			SDL_Surface* surf = lv_text(font.small, row.label, COLOR_GRAY, &owned);
			if (surf) {
				int x = UI_listTextX();
				SDL_BlitSurface(surf, NULL, screen,
								&(SDL_Rect){x, label_y + (h - surf->h) / 2, 0, 0});
				if (owned)
					SDL_FreeSurface(surf);
			}
			continue;
		}

		int icon_offset = 0;
		if (row.icon)
			icon_offset = SCALE1(LISTVIEW_ICON_SIZE + LISTVIEW_ICON_SPACING);
		int prefix = icon_offset;
		int b_tw = 0, b_th = 0;
		if (row.badge && row.badge[0]) {
			GFX_measureText(font.tiny, row.badge, &b_tw, &b_th);
			prefix += b_tw + SCALE1(PADDING);
		}

		ListLayout row_layout = layout;
		row_layout.max_width = lv_row_max_width(screen, &row, layout.max_width);
		ListItemPos pos = UI_renderListItemPill(screen, &row_layout, row_font(v),
												row.label, truncated, y,
												false, prefix);

		if (row.icon) {
			int isz = SCALE1(LISTVIEW_ICON_SIZE);
			int icon_y = y + (layout.item_h - isz) / 2;
			SDL_Rect src = {0, 0, row.icon->w, row.icon->h};
			SDL_Rect dst = {pos.text_x, icon_y, isz, isz};
			SDL_BlitScaled(row.icon, &src, screen, &dst);
		}

		int text_x = pos.text_x + icon_offset;
		int text_w = pos.pill_width - SCALE1(BUTTON_PADDING * 2) - prefix;
		// Marquee only on the settled selected row; one state per widget.
		// Static rows draw the ellipsis-truncated label.
		if (row_sel && !gf.animating) {
			UI_renderListItemText(screen, &v->marquee, row.label, row_font(v),
								  text_x, pos.text_y, text_w, true);
		} else if (row.dim_from > 0 && row.dim_from < (int)strlen(row.label)) {
			// Dimmed-suffix row (e.g. a search result's "(TAG)", or a duplicate
			// game-list row): name in the list colour, the disambiguating suffix
			// (e.g. " (TAG)") dimmed in COLOR_DARK_TEXT, exactly as the game
			// list draws it (gamelist_list_render.c). The marquee branch above stays single
			// colour: the scroll texture is one surface.
			char name_part[256];
			int nlen = row.dim_from < 255 ? row.dim_from : 255;
			memcpy(name_part, row.label, nlen);
			name_part[nlen] = '\0';
			UI_renderListItemTextDimSuffix(screen, name_part, row.label + row.dim_from,
										   row_font(v), text_x, pos.text_y, text_w, row_sel);
		} else {
			UI_renderListItemText(screen, NULL, truncated, row_font(v),
								  text_x, pos.text_y, text_w, row_sel);
		}

		if (row.annotation && row.annotation[0]) {
			SDL_Color ann_color = row_sel ? COLOR_GRAY : COLOR_DARK_TEXT;
			bool owned;
			SDL_Surface* ann = lv_text(font.tiny, row.annotation, ann_color, &owned);
			if (ann) {
				SDL_BlitSurface(
					ann, NULL, screen,
					&(SDL_Rect){screen->w - UI_listTextX() - ann->w,
								y + (layout.item_h - ann->h) / 2, 0, 0});
				if (owned)
					SDL_FreeSurface(ann);
			}
		}

		if (row.badge && row.badge[0]) {
			// in the pill, right-aligned
			SDL_Color badge_color = row_sel ? UI_getListTextColor(true) : COLOR_GRAY;
			int badge_x = UI_listPillX() + pos.pill_width - SCALE1(PADDING * 2) - b_tw;
			GFX_blitText(font.tiny, (char*)row.badge, 0, badge_color, screen,
						 &(SDL_Rect){badge_x, pos.text_y + SCALE1(2), b_tw, b_th});
		}
	}

	// 5. Chrome. Scroll fades over the rows drawn (yy: the walk's end), as wide as the rows' band (a list beside a
	// preview pane, max_width_override, keeps the fade off the pane).
	int fade_w = v->max_width_override > 0 ? UI_listPillX() + layout.max_width : screen->w;
	UI_renderScrollFades(screen, 0, layout.list_y, fade_w, yy - layout.list_y, first > 0, first + visible < v->count);
	if (v->hint_pairs)
		UI_renderButtonHintBar(screen, v->hint_pairs);
}
