#ifndef UI_PINDIALOG_H
#define UI_PINDIALOG_H

#include "sdl.h"
#include <stdbool.h>

// Full-screen 4-digit PIN picker: up/down changes the focused digit,
// left/right moves focus, A confirms, B cancels. Unfocused slots render a
// dot so an onlooker can't read the whole code. UI_pinModal runs the loop;
// a caller with its own loop keeps a PinDialog and polls PAD, calls
// UI_pinDialogHandleInput, then renders and flips.

#define PINDIALOG_PIN_LEN 4

typedef enum {
	PINDIALOG_NONE,
	PINDIALOG_CONFIRMED,
	PINDIALOG_CANCEL,
} PinDialogAction;

typedef struct {
	PinDialogAction action;
	char pin[PINDIALOG_PIN_LEN + 1]; // filled when action == PINDIALOG_CONFIRMED
} PinDialogResult;

// One PIN picker's state; UI_pinDialogInit fills it.
typedef struct {
	char title[128];
	char error[128];
	int digits[PINDIALOG_PIN_LEN];
	int focus;
} PinDialog;

void UI_pinDialogInit(PinDialog* d, const char* title);
void UI_pinDialogSetError(PinDialog* d, const char* msg); // shown under the slots; NULL clears
PinDialogResult UI_pinDialogHandleInput(PinDialog* d);
void UI_pinDialogRender(const PinDialog* d, SDL_Surface* screen);

// Full-screen PIN-entry modal built on UI_modalLoop. Returns true and fills
// pin_out (at least PINDIALOG_PIN_LEN+1 bytes) on confirm, false on
// cancel/quit_flag/timeout.
bool UI_pinModal(SDL_Surface* screen, const char* title, const char* error, char* pin_out,
				 const volatile bool* quit_flag, bool clear_layers, bool reset_pad);

#endif // UI_PINDIALOG_H
