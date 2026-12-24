#ifndef UI_SETTINGS_ROWS_H
#define UI_SETTINGS_ROWS_H

// The Settings rows: every Settings page (the category list included) and the tools' settings pages (RetroAchievements,
// Artwork Manager, Emulator Settings, Music Player, minarch's options) draw these. A row spans the list's width with
// its description under its label; the selected one sits on a soft accent plate; the control on the right comes from
// ui_settings_rows_model.h (SR_controlFor). The page scrolls by pixels (page->scroll is a pixel offset here) with the 20
// dp scroll fades. The picker is the modal list a picker row's A opens.

#include <stdbool.h>

#include "sdl.h"
#include "ui_settings_page.h"
#include "ui_settings_rows_model.h"

// A row's label starts this far in from the row's start and its control ends this far in from its end: the plate's
// room round the text (a list pill's padding), so the labels and controls sit on the screen's side margin (nx_edge.h)
// and only the plate reaches outside it. A custom-drawn row (Wi-Fi networks, Bluetooth devices) uses it as well, so
// its text lines up with the others.
#define SETTINGS_ROW_INSET_DP 14

// The control the rows draw for item on screen: SR_controlFor with the segments' pixel check (the labels, their
// padding and the row's label fit the row's width). screen NULL: the device's width.
SRControl SettingsRows_control(SDL_Surface* screen, const SettingItem* item);

// The rows' top on screen: a title gap (UI_optionsTitleGap) under a titled page's title, the pill list's first row on
// an untitled one.
int SettingsRows_listTop(SDL_Surface* screen, bool titled);

// Draw the page's visible rows into [top, bottom) (the list area: under the title, over the hint bar), the scroll fades
// and the page's status message. page->scroll (pixels) is updated to keep the selected row in view (SR_keepInView).
// editing_vis_idx: the visible index of the row being edited (-1 none): an accent ring round its plate and "<" ">"
// either side of its control. sel_rect_out (may be NULL): the selected row's plate on the screen (w 0 without one);
// info_cut_out (may be NULL): its description is the help card's (it doesn't fit two lines, or desc_in_help). Call with
// the page's lock held on a scanner page.
void SettingsRows_render(SDL_Surface* screen, SettingsPage* page, int top, int bottom, int editing_vis_idx,
						 SDL_Rect* sel_rect_out, bool* info_cut_out);

// The sleep hooks the picker and the help card pass to PWR_update (NULL, NULL by default): a game's menu sets its
// own, so a sleep or power-off from a modal saves the game as the menu's own loop does.
void SettingsRows_setSleepHooks(void (*before_sleep)(void), void (*after_sleep)(void));

// Draws the page under a modal (the caller's page without its hint bar) into screen. A modal draws it when it opens and
// again when the status bar changes (clock, battery) or the device wakes, and keeps it as an opaque snapshot.
typedef void (*SRDrawUnder)(SDL_Surface* screen, void* ctx);

// The picker: over the page (draw_under; NULL: what the screen holds now), a 70 % scrim and a panel
// listing labels with the cursor on current; UP/DOWN move (wrap), L1/R1 a page, A chooses, B cancels. Its own loop
// (sleep / power / display re-init handled as the Settings main loop does); returns the chosen index, or -1 on B. The
// closing press doesn't reach the caller.
int SettingsRows_pick(SDL_Surface* screen, SRDrawUnder draw_under, void* ctx, const char* title,
					  const char* const* labels, int count, int current);

// The help card: over the page (draw_under), an 80 % scrim except the row's plate (*row, read again after
// each draw_under), and a note with title (at most 2 lines) and text (already flowed, SR_helpFlow) placed by
// SR_helpPlace / SR_helpClamp. UP/DOWN scroll a card taller than its room by 72 dp (fades inside the card, DOWN SCROLL
// under it while it can scroll); A, B, X or MENU close. Its own loop; the closing press doesn't reach the caller.
void SettingsRows_help(SDL_Surface* screen, SRDrawUnder draw_under, void* ctx, const SDL_Rect* row, const char* title,
					   const char* text);

#endif // UI_SETTINGS_ROWS_H
