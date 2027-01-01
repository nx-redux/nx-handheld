#pragma once

#include <stdbool.h>
#include <SDL2/SDL_ttf.h>
#include "ma_save_paths.h"
#include "map_alias.h"

// Forward declaration (full def in ma_frontend_opts.h); guarded because C99
// forbids repeating a typedef and both headers may land in the same TU.
#ifndef MENULIST_TYPEDEF_DEFINED
#define MENULIST_TYPEDEF_DEFINED
typedef struct MenuList MenuList;
#endif

void Menu_init(void);
void Menu_quit(void);
void Menu_beforeSleep(void);
void Menu_afterSleep(void);
// Which save data this launch plays on (netplay env; see ma_save_paths.h).
NetplaySavesMode Menu_netplaySavesMode(void);
// At the start of a netplay session on the device's own save: delete this
// game's auto-resume state and its markers (after Menu_init).
void Menu_dropAutoResumeForSession(void);
int Menu_options(MenuList* list);
void Menu_screenshot(void);
void Menu_saveState(void); // to the menu's current slot
// The shortcuts that leave the game: saves to the auto-resume slot as Quit in
// the menu does. Call before the link is closed: a session is never saved.
// 1 when the slot's picture was written with its markers.
int Menu_autosaveShortcut(void);
const char* Menu_autoSlotPreviewPath(void); // the auto-resume slot's screenshot
void Menu_loadState(void);
void Menu_undoLoadState(void);
void Menu_initState(void);
void Menu_loop(void);
// A notice in the leave dialog's style, without buttons ("Connecting...",
// "Netplay ended", a core's progress before its first real frame); shown for
// hold_ms (0 = just drawn).
void Menu_notice(const char* title, const char* subtitle, int hold_ms);
// The Vulkan bridge could not start or could not show a frame: tell the player
// the way out (each Vulkan core also offers OpenGL), then the caller leaves.
void Menu_noticeVulkanFailed(void);
// Menu_notice over a running game, until Menu_endNotice puts the game's screen back.
void Menu_beginNotice(const char* title, const char* subtitle);
void Menu_endNotice(void);
// Before the first frame, when the resumed state holds another cartridge save
// than the card (State_resumeReplacesSave): true = resume anyway.
bool Menu_askOlderSave(void);
// The same with the game running (State_isOlderSaveFound): its picture comes back after.
bool Menu_askOlderSaveInGame(void);
void Options_updateVisibility(void);
void OptionSaveChanges_updateDesc(void);
void OptionAchievements_updateDesc(void);
SDL_Surface* Menu_captureScreenSurface(Uint32 pixel_format);
void Menu_waitScreenshotSave(void);
