#ifndef UI_SETTINGS_ROWS_INTERNAL_H
#define UI_SETTINGS_ROWS_INTERNAL_H

// The drawing helpers ui_settings_rows.c (which defines them) and ui_settings_rows_modals.c share.

#include <stdbool.h>

#include "sdl.h"
#include "api.h" // FIXED_SCALE

#define SR_PLATE_RADIUS_DP 14 // the selected row's plate

// dp as a float (NX_DP rounds): ring widths of 1.5 dp
#define SR_DPF(x) ((float)(x) * FIXED_SCALE * 30.0f / 42.0f)

#define SR_LINE_MAX 256

float sr_box_d(int x, int y, int w, int h, float r);
float sr_clamp01(float v);
void sr_shape(SDL_Surface* dst, int x, int y, int w, int h, float radius, float ring, SDL_Color c);

int sr_text(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int y);
int sr_wrap(TTF_Font* f, const char* text, int w, char (*lines)[SR_LINE_MAX], int max, bool* more);

#endif // UI_SETTINGS_ROWS_INTERNAL_H
