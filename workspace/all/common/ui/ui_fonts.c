#include "ui_fonts.h"
#include "ui_list.h"

SDL_Color Fonts_getListTextColor(bool selected) {
	return UI_getListTextColor(selected);
}

void Fonts_drawListItemBg(SDL_Surface* screen, SDL_Rect* rect, bool selected) {
	UI_drawListItemBg(screen, rect, selected);
}
