// Desktop build: writes this platform's part of build/keymap.json from desktop_keys.h's
// NXD_KEYS table, one {"device", "button", "scancode", "label"} object per button the
// device has (its CODE_* is not CODE_NA). Built once per platform against that
// platform's wrapper platform.h; make joins the parts into one JSON array.
//
//   keymap_gen_tg5040 -> brick, brickpro      keymap_gen_tg5050 -> smartpros
#include <stdio.h>

#include "defines.h"

#if defined(KEYMAP_TG5040)
int is_brick = 0;
int is_brickpro = 0;
#endif

static int first = 1;

static void entry(const char* device, const char* button, int scancode, const char* label) {
	if (scancode == CODE_NA)
		return;
	printf("%s  {\"device\": \"%s\", \"button\": \"%s\", \"scancode\": %d, \"label\": \"%s\"}",
		   first ? "" : ",\n", device, button, scancode, label);
	first = 0;
}

static void device(void) {
#define NXD_ENTRY(button, scancode, label) entry(UI_DEVICE_NAME, #button, CODE_##button, label);
	NXD_KEYS(NXD_ENTRY)
#undef NXD_ENTRY
}

int main(void) {
#if defined(KEYMAP_TG5040)
	is_brick = 1;
	is_brickpro = 0;
	device();
	is_brick = 0;
	is_brickpro = 1;
	device();
#elif defined(KEYMAP_TG5050)
	device();
#else
#error "build with -DKEYMAP_TG5040 or -DKEYMAP_TG5050"
#endif
	printf("\n");
	return 0;
}
