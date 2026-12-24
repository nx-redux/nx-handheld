#ifndef UI_WAITING_H
#define UI_WAITING_H

#include "sdl.h"

// A waiting / lobby / connection screen: three centred lines round the screen's middle - headline (font.large, what
// the other side needs to see or type), subline (font.medium, the instruction) and caption (font.small, the status) -
// over a hint bar. Clears the screen first and does not flip. title: the menu bar's (NULL: no bar). Any line may be
// NULL or "". hint_pairs: UI_renderButtonHintBar pairs (NULL: no bar).
void UI_renderWaitingScreen(SDL_Surface* screen, const char* title, const char* headline, const char* subline,
							const char* caption, char** hint_pairs);

#endif // UI_WAITING_H
