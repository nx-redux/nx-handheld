#pragma once

// The in-game menu's state, shared by ma_menu.c and ma_menu_states.c only.

#include <SDL2/SDL.h>
#include "defines.h"

#define MENU_ITEM_COUNT 5
#define MENU_SLOT_COUNT 8

#define MENU_MAX_DISCS 64 // floppy sets run past 10 disks

typedef struct {
	SDL_Surface* bitmap;
	char* items[MENU_ITEM_COUNT];
	char* disc_paths[MENU_MAX_DISCS];
	char minui_dir[MAX_PATH];
	char slot_path[MAX_PATH];
	char base_path[MAX_PATH];
	char bmp_path[MAX_PATH];
	char txt_path[MAX_PATH];
	int disc;
	int total_discs;
	int slot;
	int save_exists;
	int preview_exists;
} MenuState;

extern MenuState menu;

void Menu_syncDiscIndex(void);
