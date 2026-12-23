#ifndef GAMEACTIONS_H
#define GAMEACTIONS_H

#include "types.h"
#include <stdbool.h>

// What the options menu (and Y, for netplay) does to a game. root_sel is the root list's selected row and sel the shown list's, kept across
// the reload that follows a change; from_home: the return from the launch opens Home.

void GameActions_delete(Entry* entry, int root_sel, int sel); // asks first
void GameActions_rename(Entry* entry, int root_sel, int sel); // the shown name only, never the file
void GameActions_netplay(Entry* entry, bool from_home);		  // launch with netplay, when its emulator can
void GameActions_emuOptions(Entry* entry, bool from_home);
void GameActions_launchOptions(Entry* entry, bool from_home);

#endif // GAMEACTIONS_H
