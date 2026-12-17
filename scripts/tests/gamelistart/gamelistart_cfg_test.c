// Host test for the Layouts > "List art" (gamelistart=) and the Carousel's "Art
// type" (carouselArt=) settings round-trip through workspace/all/common/config.c: a
// settings file WITHOUT the keys must load the defaults (Screenshot and 3D box
// art, so existing installs are unchanged), every value must parse,
// out-of-range values must fall back to the default like the other game list
// keys, and the setters must persist them. Also the Consoles art key
// (menucontrollerart=: Background / Controller / None).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "config.h"

// config.c reaches the settings file through SHARED_USERDATA_PATH; the test
// script compiles with -DHOSTTEST_SDCARD (scripts/tests/hostplat/platform.h)
// so that resolves under its scratch card, and passes that directory in.

static int failures = 0;
#define CHECK(cond, msg)                \
	do {                                \
		if (cond)                       \
			printf("ok   - %s\n", msg); \
		else {                          \
			printf("FAIL - %s\n", msg); \
			failures++;                 \
		}                               \
	} while (0)

static void write_settings(const char* dir, const char* body) {
	char path[512];
	snprintf(path, sizeof(path), "%s/minuisettings.txt", dir);
	FILE* f = fopen(path, "w");
	if (!f) {
		perror(path);
		exit(2);
	}
	fputs(body, f);
	fclose(f);
}

static bool settings_contain(const char* dir, const char* needle) {
	char path[512];
	snprintf(path, sizeof(path), "%s/minuisettings.txt", dir);
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	static char buf[65536];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	return strstr(buf, needle) != NULL;
}

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <tmpdir>\n", argv[0]);
		return 2;
	}
	const char* dir = argv[1];
	setenv("SHARED_USERDATA_PATH", dir, 1);

	// 1. Existing install: file predates the keys -> defaults.
	write_settings(dir, "menuanim=1\nshowhome=1\n");
	CFG_init(NULL, NULL);
	CHECK(GAME_LIST_ART_SCREENSHOT == 0 && GAME_LIST_ART_MIX == 1 && GAME_LIST_ART_BOXART2D == 2 &&
			  GAME_LIST_ART_WHEEL == 3 && GAME_LIST_ART_BOXART3D == 4 && GAME_LIST_ART_NONE == 5 &&
			  GAME_LIST_ART_COUNT == 6,
		  "List art: Screenshot 0, Mix 1, 2D box art 2, Wheel 3, 3D box art 4, None 5, count 6");
	CHECK(CAROUSEL_ART_BOX3D == 0 && CAROUSEL_ART_BOX2D == 1 && CAROUSEL_ART_WHEEL == 2 && CAROUSEL_ART_MIX == 3 &&
			  CAROUSEL_ART_SQUARE == 4 && CAROUSEL_ART_LANDSCAPE == 5 && CAROUSEL_ART_PORTRAIT == 6 &&
			  CAROUSEL_ART_COUNT == 7,
		  "Art type: 3D box 0, 2D box 1, Wheel 2, Mix 3, Square 4, Landscape 5, Portrait 6, count 7");
	CHECK(CFG_DEFAULT_GAMELISTART == GAME_LIST_ART_SCREENSHOT, "List art default is Screenshot");
	CHECK(CFG_DEFAULT_CAROUSELART == CAROUSEL_ART_BOX3D, "Art type default is 3D box art");
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_SCREENSHOT, "missing gamelistart loads as Screenshot");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "missing carouselArt loads as 3D box art");
	CHECK(settings_contain(dir, "gamelistart=0\n"), "first sync writes gamelistart=0");
	CHECK(settings_contain(dir, "carouselArt=0\n"), "first sync writes carouselArt=0");

	// 2. Every in-range value parses, and the two keys are independent.
	char body[128];
	char msg[128];
	for (int v = 0; v < GAME_LIST_ART_COUNT; v++) {
		snprintf(body, sizeof(body), "gamelistart=%i\ncarouselArt=%i\n", v, (v + 1) % CAROUSEL_ART_COUNT);
		write_settings(dir, body);
		CFG_init(NULL, NULL);
		snprintf(msg, sizeof(msg), "gamelistart=%i loads as %i", v, v);
		CHECK(CFG_getGameListArt() == v, msg);
		snprintf(msg, sizeof(msg), "carouselArt=%i loads as %i", (v + 1) % CAROUSEL_ART_COUNT,
				 (v + 1) % CAROUSEL_ART_COUNT);
		CHECK(CFG_getCarouselArt() == (v + 1) % CAROUSEL_ART_COUNT, msg);
	}

	// 3. Out-of-range values fall back to the defaults.
	write_settings(dir, "gamelistart=6\ncarouselArt=7\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_SCREENSHOT, "gamelistart=6 loads as Screenshot");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "carouselArt=7 loads as 3D box art");
	write_settings(dir, "gamelistart=-1\ncarouselArt=-1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_SCREENSHOT, "gamelistart=-1 loads as Screenshot");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "carouselArt=-1 loads as 3D box art");

	// 4. Setters persist, and the key lookup reports the live values.
	char value[64] = {0};
	CFG_setGameListArt(GAME_LIST_ART_WHEEL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_WHEEL, "setter sets Wheel in memory");
	CHECK(settings_contain(dir, "gamelistart=3\n"), "setter writes gamelistart=3");
	CFG_get("gamelistart", value);
	CHECK(strcmp(value, "3") == 0, "CFG_get(\"gamelistart\") reports 3");
	CFG_setCarouselArt(CAROUSEL_ART_WHEEL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_WHEEL, "setter sets Art type Wheel in memory");
	CHECK(settings_contain(dir, "carouselArt=2\n"), "setter writes carouselArt=2");
	CFG_get("carouselArt", value);
	CHECK(strcmp(value, "2") == 0, "CFG_get(\"carouselArt\") reports 2");

	// 5. Reload from what was written.
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_WHEEL, "round-trip reload is Wheel");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_WHEEL, "round-trip reload is Art type Wheel");
	CFG_setGameListArt(GAME_LIST_ART_BOXART2D);
	CFG_setCarouselArt(CAROUSEL_ART_PORTRAIT);
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_BOXART2D, "round-trip reload is 2D box art");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_PORTRAIT, "round-trip reload is Art type Portrait");
	CFG_setGameListArt(GAME_LIST_ART_BOXART3D);
	CHECK(settings_contain(dir, "gamelistart=4\n"), "setter writes gamelistart=4");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_BOXART3D, "round-trip reload is 3D box art");

	// 6. The setters guard their input too, and that persists.
	CFG_setGameListArt(GAME_LIST_ART_NONE);
	CHECK(settings_contain(dir, "gamelistart=5\n"), "setter writes gamelistart=5 (None)");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_NONE, "round-trip reload is None");
	CFG_setGameListArt(6);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_SCREENSHOT, "setter stores 6 as Screenshot");
	CHECK(settings_contain(dir, "gamelistart=0\n"), "setter writes gamelistart=0");
	CFG_setCarouselArt(7);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "setter stores 7 as 3D box art");
	CHECK(settings_contain(dir, "carouselArt=0\n"), "setter writes carouselArt=0");
	CFG_setCarouselArt(-1);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "setter stores -1 as 3D box art");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_SCREENSHOT, "round-trip reload is Screenshot");
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D, "round-trip reload is 3D box art");

	// 7. Consoles art (menucontrollerart=): 0 Background, 1 Controller (default), 2 None; out of range ->
	// Controller. CFG_getMenuControllerArt() is true only for Controller.
	CHECK(CONSOLE_ART_BACKGROUND == 0 && CONSOLE_ART_CONTROLLER == 1 && CONSOLE_ART_NONE == 2 &&
			  CONSOLE_ART_COUNT == 3,
		  "Consoles art: Background 0, Controller 1, None 2, count 3");
	write_settings(dir, "menuanim=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_CONTROLLER, "missing menucontrollerart loads as Controller");
	for (int v = 0; v < CONSOLE_ART_COUNT; v++) {
		snprintf(body, sizeof(body), "menucontrollerart=%i\n", v);
		write_settings(dir, body);
		CFG_init(NULL, NULL);
		snprintf(msg, sizeof(msg), "menucontrollerart=%i loads as %i", v, v);
		CHECK(CFG_getConsoleArt() == v, msg);
		snprintf(msg, sizeof(msg), "menucontrollerart=%i: controller shown only for Controller", v);
		CHECK(CFG_getMenuControllerArt() == (v == CONSOLE_ART_CONTROLLER), msg);
		CFG_get("menucontrollerart", value);
		snprintf(body, sizeof(body), "%i", v);
		snprintf(msg, sizeof(msg), "CFG_get(\"menucontrollerart\") reports %i", v);
		CHECK(strcmp(value, body) == 0, msg);
	}
	write_settings(dir, "menucontrollerart=3\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_CONTROLLER, "menucontrollerart=3 loads as Controller");
	write_settings(dir, "menucontrollerart=-1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_CONTROLLER, "menucontrollerart=-1 loads as Controller");
	CFG_setConsoleArt(CONSOLE_ART_NONE);
	CHECK(settings_contain(dir, "menucontrollerart=2\n"), "setter writes menucontrollerart=2");
	CFG_init(NULL, NULL);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_NONE, "round-trip reload is None");
	CHECK(!CFG_getMenuControllerArt(), "None shows no controller");
	CFG_setConsoleArt(CONSOLE_ART_BACKGROUND);
	CFG_init(NULL, NULL);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_BACKGROUND, "round-trip reload is Background");
	CFG_setConsoleArt(7);
	CHECK(CFG_getConsoleArt() == CONSOLE_ART_CONTROLLER, "setter stores 7 as Controller");
	CHECK(settings_contain(dir, "menucontrollerart=1\n"), "setter writes menucontrollerart=1");

	printf("%s\n", failures ? "FAILED" : "ALL PASSED");
	return failures ? 1 : 0;
}
