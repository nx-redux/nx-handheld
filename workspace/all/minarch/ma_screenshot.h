#pragma once

#include <SDL2/SDL.h>

// The other captures and saves are declared in ma_menu.h.
void Menu_queueSurfaceSave(SDL_Surface* surface, const char* png_path);
