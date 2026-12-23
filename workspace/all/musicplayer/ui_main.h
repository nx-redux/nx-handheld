#ifndef __UI_MAIN_H__
#define __UI_MAIN_H__

#include "api.h"
#include "ui_listview.h"
#include <stdbool.h>
#include <stdint.h>
#include <SDL2/SDL.h>

// Main menu ListView (full mode). MenuModule_run feeds it input and reads
// actions; render_menu fills its per-frame config and renders it.
ListView* MusicMainMenu_view(void);

// Render the main menu (first_item_mode: 0=none, 1=Resume, 2=Now Playing)
void render_menu(SDL_Surface* screen, int first_item_mode);

// Render controls help dialog overlay
void render_controls_help(SDL_Surface* screen, int app_state);

// Render screen off hint message
void render_screen_off_hint(SDL_Surface* screen);

#endif
