#include "ui_buttonhintbar.h"
#include "ui_hintbar_layout.h"
#include "ui_draw.h"
#include "ui_list.h"
#include "api.h"
#include "defines.h"

int UI_renderButtonHintBar(SDL_Surface* dst, char** pairs) {
	return UI_renderButtonHintBarEx(dst, pairs, 204);
}

int UI_renderButtonHintBarEx(SDL_Surface* dst, char** pairs, Uint8 scrim_alpha) {
	return UI_renderButtonHintBarAt(dst, pairs, scrim_alpha, -1);
}

struct Hint {
	char* hint;
	char* button;
	int ow;
};

#define HINT_CANDIDATES 8

// The hints to draw, into hints: hardware hints first (always kept), then the caller's pairs; over max (all of them)
// or max_own (the caller's), or wider than room (with a BUTTON_MARGIN before each and after the last), the least
// needed are dropped (UI_hintDropRank), never a hardware hint. Returns the count; *total_w their width with the
// margins.
static int fitHints(char** pairs, int max, int max_own, int room, struct Hint* hints, int* total_w) {
	IndicatorType show_setting = PWR_getShowSetting();
	char** hw_pairs = show_setting ? GFX_getHardwareHintPairs(show_setting) : NULL;

	const char* buttons[HINT_CANDIDATES];
	int keep[HINT_CANDIDATES];
	int count = 0;
	int nkeep = 0;
	*total_w = 0;

	// Parse hardware hints first (always kept), then caller pairs
	char** groups[] = {hw_pairs, pairs};
	for (int g = 0; g < 2; g++) {
		if (!groups[g])
			continue;
		for (int i = 0; groups[g][i * 2] && count < HINT_CANDIDATES; i++) {
			char* button = groups[g][i * 2];
			char* hint = groups[g][i * 2 + 1];
			if (!hint)
				break;
			int w = GFX_getButtonWidth(hint, button);
			buttons[count] = button;
			keep[count] = g == 0;
			nkeep += g == 0;
			hints[count++] = (struct Hint){hint, button, w};
			*total_w += SCALE1(BUTTON_MARGIN) + w;
		}
	}

	if (count == 0)
		return 0;
	*total_w += SCALE1(BUTTON_MARGIN);

	// Too many, or too wide: the least needed go first (UI_hintDropRank: B, A, MENU, Y, X, START, SELECT, ...),
	// never a hardware hint
	while (count > max || count - nkeep > max_own || *total_w > room) {
		int d = UI_hintDropPick(buttons, keep, count);
		if (d < 0)
			break;
		*total_w -= SCALE1(BUTTON_MARGIN) + hints[d].ow;
		for (int k = d; k + 1 < count; k++)
			hints[k] = hints[k + 1], buttons[k] = buttons[k + 1], keep[k] = keep[k + 1];
		count--;
	}
	return count;
}

int UI_renderButtonHintBarAt(SDL_Surface* dst, char** pairs, Uint8 scrim_alpha, int left) {
	struct Hint hints[HINT_CANDIDATES];
	int total_w;
	// the hints between the side margins (fitHints' room counts a BUTTON_MARGIN before the first and after the last)
	int room = dst->w - 2 * (left >= 0 ? left : UI_listTextX()) + 2 * SCALE1(BUTTON_MARGIN);
	int count = fitHints(pairs, UI_HINTBAR_MAX, UI_HINTBAR_MAX, room, hints, &total_w);
	if (count == 0)
		return 0;

	// Full-width semi-transparent black bar (keep in step with UI_buttonHintIconTop): BAR_HEIGHT (the space every screen
	// reserves), the hints in it centred
	int btn_sz = SCALE1(BUTTON_SIZE);
	int bar_h = BAR_HEIGHT;
	int oy = dst->h - bar_h;

	// one cached scrim per alpha (the cache is keyed on size only)
	static SDL_Surface* bars[2] = {NULL, NULL};
	static Uint8 bar_alpha[2] = {0, 0};
	int slot = (bars[0] && bar_alpha[0] != scrim_alpha) ? 1 : 0;
	if (bars[slot] && bar_alpha[slot] != scrim_alpha) { // a third alpha: evict slot 1
		SDL_FreeSurface(bars[slot]);
		bars[slot] = NULL;
	}
	SDL_Surface* button_bar = UI_getScrimAlpha(&bars[slot], dst->w, bar_h, scrim_alpha);
	if (!button_bar)
		return 0;
	bar_alpha[slot] = scrim_alpha;
	SDL_BlitSurface(button_bar, NULL, dst, &(SDL_Rect){0, oy});

	// Render all buttons from the left, the first glyph's disc on `left`, else in line with the list rows' text
	// (UI_listTextX): the baked glyph sheets (and the drawn fallback) fill their whole box, no inset to pull in
	int by = oy + UI_hintBarIconOffset(bar_h, btn_sz);
	int ox = left >= 0 ? left : UI_listTextX();
	for (int i = 0; i < count; i++) {
		GFX_blitButton(hints[i].hint, hints[i].button, dst, &(SDL_Rect){ox, by});
		ox += hints[i].ow + SCALE1(BUTTON_MARGIN);
	}

	return total_w;
}

// The hints start their width left of `right`: a hint's width ends with its label's text, so the text ends on `right`.
int UI_renderButtonHintsEnd(SDL_Surface* dst, char** pairs, int right, int room, int max_hints) {
	struct Hint hints[HINT_CANDIDATES];
	int total_w;
	// fitHints counts a BUTTON_MARGIN on either side; only the gaps between the hints are drawn here
	int margins = 2 * SCALE1(BUTTON_MARGIN);
	int count = fitHints(pairs, HINT_CANDIDATES, max_hints, room + margins, hints, &total_w);
	if (count == 0)
		return 0;

	int w = total_w - margins;
	int btn_sz = SCALE1(BUTTON_SIZE);
	int by = dst->h - BAR_HEIGHT + UI_hintBarIconOffset(BAR_HEIGHT, btn_sz);
	int ox = right - w;
	for (int i = 0; i < count; i++) {
		GFX_blitButton(hints[i].hint, hints[i].button, dst, &(SDL_Rect){ox, by});
		ox += hints[i].ow + SCALE1(BUTTON_MARGIN);
	}
	return w;
}

int UI_buttonHintIconTop(int screen_h) {
	int btn_sz = SCALE1(BUTTON_SIZE);
	int bar_h = BAR_HEIGHT;
	return screen_h - bar_h + UI_hintBarIconOffset(bar_h, btn_sz);
}

int UI_buttonHintBarTop(int screen_h) {
	return screen_h - BAR_HEIGHT;
}
