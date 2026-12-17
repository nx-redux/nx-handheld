// Home's title cleaning (nextui/home_strip.h).
#include "../../nextui/home_strip.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void clean(const char* in, const char* want) {
	char out[160];
	HomeStrip_cleanTitle(in, out, sizeof(out));
	assert(strcmp(out, want) == 0);
}

int main(void) {
	clean("Super Mario World (USA)", "Super Mario World");
	clean("Pokemon - Emerald Version (USA, Europe) [!] (Rev 1)", "Pokemon - Emerald Version");
	clean("  Tetris   [b1]  DX ", "Tetris DX");
	clean("Unclosed (paren", "Unclosed (paren");
	clean("", "");
	printf("test_home_strip: all passed\n");
	return 0;
}
