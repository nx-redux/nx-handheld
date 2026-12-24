#ifndef UI_NOTICE_H
#define UI_NOTICE_H

#include "sdl.h"
#include <stdbool.h>
#include <stdint.h>

// A notice or an error as a blocking modal on UI_modalLoop (power and sleep stay alive, unlike an SDL_Delay): the
// confirm dialog's layout (title, optional wrapped subtitle, a centred button row). hints: NULL-terminated
// "button","label" pairs, e.g. (char*[]){"A", "OKAY", NULL}; NULL draws no button row. A and B both dismiss it.
// timeout_ms > 0 closes it by itself after that long; 0 waits for a button. Returns 1 on A, 0 on B, -1 on the
// timeout or *quit_flag (NULL: none). The closing press does not reach the caller.
int UI_noticeModal(SDL_Surface* screen, const char* title, const char* subtitle, char** hints, uint32_t timeout_ms,
				   const volatile bool* quit_flag);

#endif // UI_NOTICE_H
