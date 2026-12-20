#ifndef IV_PICKER_H
#define IV_PICKER_H
#include <stdbool.h>
#include "sdl.h"

// The "Use as Game Art" screen: consoles, then a console's games (subfolders
// open, folder games are one row). A on a game writes the picture as its
// screenshot art (iv_gameart.h); B steps back, and leaves from the console list.

typedef enum { IV_PICKER_CONTINUE,
			   IV_PICKER_DONE } IvPickerStatus;

// Start picking for the picture at img_path. When the picture is a screenshot
// that remembers its game (shot_link.h), opens on that game. false (with
// *message set for a toast) when the picture can't be used.
bool IvPicker_open(const char* img_path, const char** message);
// The folder icon pair the browser loaded (either may be NULL: no icon), for folder rows.
void IvPicker_setFolderIcons(SDL_Surface* icon, SDL_Surface* icon_inv);
// Input; DONE once the user leaves or art was written. *message then holds the
// toast to show ("" for none).
IvPickerStatus IvPicker_update(SDL_Surface* screen, bool* dirty, const char** message);
void IvPicker_render(SDL_Surface* screen);
bool IvPicker_busy(void);
void IvPicker_tickIdle(void);
void IvPicker_close(void);
#endif
