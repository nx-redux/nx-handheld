#ifndef UI_LISTDIALOG_H
#define UI_LISTDIALOG_H

#include "sdl.h" // IWYU pragma: keep
#include <stdbool.h>

#define LISTDIALOG_MAX_ITEMS 128 // a size for a caller's own item array; UI_listDialogSetItems copies any count
#define LISTDIALOG_MAX_TEXT 128
#define LISTDIALOG_MAX_ICONS 4

typedef struct {
	char text[LISTDIALOG_MAX_TEXT];			 // title text
	char detail[LISTDIALOG_MAX_TEXT];		 // right-side text (when no append icons)
	int prepend_icons[LISTDIALOG_MAX_ICONS]; // icons before title, -1 terminated
	int append_icons[LISTDIALOG_MAX_ICONS];	 // icons after title (right-aligned), -1 terminated
} ListDialogItem;

typedef enum {
	LISTDIALOG_NONE,
	LISTDIALOG_SELECTED,
	LISTDIALOG_CANCEL,
} ListDialogAction;

typedef struct {
	ListDialogAction action;
	int index;
} ListDialogResult;

// One list dialog's state. Zero-initialise it (static or = {0}) before the first UI_listDialogInit;
// UI_listDialogQuit frees the copied rows.
typedef struct {
	char title[128];
	ListDialogItem* items; // a copy of the caller's rows, any number of them
	int count;
	int selected;
	int scroll;
} ListDialog;

void UI_listDialogInit(ListDialog* d, const char* title);
void UI_listDialogSetItems(ListDialog* d, const ListDialogItem* items, int count);
ListDialogResult UI_listDialogHandleInput(ListDialog* d);
void UI_listDialogRender(ListDialog* d, SDL_Surface* screen);
void UI_listDialogQuit(ListDialog* d);

// The dialog as a blocking modal on UI_modalLoop: returns the chosen row's index, or -1 on B, quit_flag or no rows
// chosen.
int UI_listDialogModal(SDL_Surface* screen, const char* title, const ListDialogItem* items, int count,
					   const volatile bool* quit_flag, bool clear_layers, bool reset_pad);

#endif // UI_LISTDIALOG_H
