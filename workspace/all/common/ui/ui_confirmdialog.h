#ifndef UI_CONFIRMDIALOG_H
#define UI_CONFIRMDIALOG_H

#include "sdl.h"
#include "ui_modal.h"
#include "ui_pindialog.h"
#include <stdbool.h>
#include <stdint.h>

// Full-screen confirmation dialog: centered title, optional subtitle,
// CANCEL (B) / CONFIRM (A) button hints.
void UI_renderConfirmDialog(SDL_Surface* dst, const char* title,
							const char* subtitle);
// Same dialog with caller-supplied button hints: NULL-terminated
// "button","label" pairs, e.g. (char*[]){"B", "BACK", "A", "RETRY", NULL}.
// NULL hints = the default CANCEL/CONFIRM pair; an empty list ((char*[]){NULL})
// = no button row (a notice).
void UI_renderConfirmDialogHints(SDL_Surface* dst, const char* title,
								 const char* subtitle, char** hints);
// The same with an optional third block under the subtitle: detail, drawn
// gray in font.tiny and wrapped the same way (NULL or "" for none). The
// subtitle and the detail both break at '\n' and wrap to at most
// CONFIRM_MAX_SUB_LINES lines each.
#define CONFIRM_MAX_SUB_LINES 8
void UI_renderConfirmDialogDetail(SDL_Surface* dst, const char* title, const char* subtitle,
								  const char* detail, char** hints);

// Full-screen confirm/cancel modal built on UI_modalLoop. Returns true on A
// (confirm), false on B (cancel) or on quit_flag/timeout abort.
bool UI_confirmModal(SDL_Surface* screen, const char* title, const char* subtitle,
					 const volatile bool* quit_flag, bool clear_layers, bool reset_pad);
// UI_confirmModal with caller-supplied button hints (see
// UI_renderConfirmDialogHints). A still confirms (true), B still cancels.
bool UI_confirmModalHints(SDL_Surface* screen, const char* title, const char* subtitle,
						  char** hints, const volatile bool* quit_flag, bool clear_layers,
						  bool reset_pad);

// Full-screen three-choice modal. A returns UI_CHOICE_YES, X returns
// UI_CHOICE_NO, and B returns UI_CHOICE_CANCEL.
enum {
	UI_CHOICE_YES = 1,
	UI_CHOICE_NO = 0,
	UI_CHOICE_CANCEL = 2
};
int UI_choiceModal(SDL_Surface* screen, const char* title, const char* subtitle,
				   const volatile bool* quit_flag, bool clear_layers, bool reset_pad);

// UI_confirmModalHints with a detail block (see UI_renderConfirmDialogDetail).
bool UI_confirmModalDetail(SDL_Surface* screen, const char* title, const char* subtitle,
						   const char* detail, char** hints, const volatile bool* quit_flag,
						   bool clear_layers, bool reset_pad);

#endif // UI_CONFIRMDIALOG_H
