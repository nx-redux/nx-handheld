#include "ui_waiting.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "api.h"
#include "defines.h"

// GFX_blitText centres inside its rect, so a full-width rect at y is a centred line at y.
static void waiting_line(SDL_Surface* screen, TTF_Font* f, const char* text, int y) {
	if (!text || !text[0])
		return;
	GFX_blitText(f, (char*)text, 0, COLOR_WHITE, screen, &(SDL_Rect){0, y, screen->w, SCALE1(FONT_LARGE)});
}

void UI_renderWaitingScreen(SDL_Surface* screen, const char* title, const char* headline, const char* subline,
							const char* caption, char** hint_pairs) {
	int center_y = screen->h / 2;

	GFX_clear(screen);
	if (title)
		UI_renderMenuBar(screen, title);
	waiting_line(screen, font.large, headline, center_y - SCALE1(FONT_LARGE + PADDING));
	waiting_line(screen, font.medium, subline, center_y + SCALE1(5));
	waiting_line(screen, font.small, caption, center_y + SCALE1(28));
	if (hint_pairs)
		UI_renderButtonHintBar(screen, hint_pairs);
}
