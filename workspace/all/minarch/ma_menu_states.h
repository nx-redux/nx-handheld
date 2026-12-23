#pragma once

#include <stdbool.h>

// The other save-state calls are declared in ma_menu.h.
void Menu_updateState(void);
bool Menu_canAutosaveQuit(void);
void Menu_autosaveQuit(void);
