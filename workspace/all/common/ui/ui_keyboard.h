#ifndef UI_KEYBOARD_H
#define UI_KEYBOARD_H

// Show the modal in-process on-screen keyboard, blocking until the user
// confirms or cancels. Returns a malloc'd string with the input, or NULL
// if cancelled or empty. Caller must free() the result.
// `prompt` is the title over the input field. B cancels; START or the
// confirm key (bottom row, right end) confirms.
char* UIKeyboard_open(const char* prompt);

// UIKeyboard_open with the input field pre-filled with `initial` (NULL or ""
// for none; cut at a character boundary if longer than the input limit), for
// prompts that edit an existing value such as Rename.
char* UIKeyboard_openWith(const char* prompt, const char* initial);

// UIKeyboard_openWith with the confirm key's word (NULL for "OK"), as
// nx-mobile's prompts name it: "Search" for a search.
char* UIKeyboard_openEx(const char* prompt, const char* initial, const char* confirm);

#endif // UI_KEYBOARD_H
