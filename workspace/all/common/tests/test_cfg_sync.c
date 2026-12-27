// Host test for config.c CFG_sync: the settings-file merge keeps every known key (no fixed line-table cap: one used to
// stop saving keys past line 96), keeps unknown lines verbatim and collapses duplicate known keys. Also CFG_init's
// carry-over of the per-page Layouts keys from extraInfo / pagetitle / buttonhints when the file lacks them (titleCount=
// has none: it reads hidden), and its reading of the Carousel's Art type and Backdrop from the stored layout when the
// file lacks those.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "config.h"
#include "config_io.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

static char dir[] = "/tmp/nx_test_cfg_sync_XXXXXX";
static char path[600];

static char* slurp(void) {
	FILE* f = fopen(path, "r");
	if (!f)
		return NULL;
	static char buf[65536];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	buf[n] = '\0';
	fclose(f);
	return buf;
}

// What CFG_print writes to stdout.
static char* printed(void) {
	static char buf[65536];
	FILE* out = tmpfile();
	fflush(stdout);
	int saved = dup(STDOUT_FILENO);
	dup2(fileno(out), STDOUT_FILENO);
	CFG_print();
	fflush(stdout);
	dup2(saved, STDOUT_FILENO);
	close(saved);
	rewind(out);
	size_t n = fread(buf, 1, sizeof(buf) - 1, out);
	buf[n] = '\0';
	fclose(out);
	return buf;
}

static int count_lines(const char* s) {
	int n = 0;
	for (; *s; s++)
		if (*s == '\n')
			n++;
	return n;
}

static int count_key(const char* s, const char* key) {
	int n = 0;
	size_t kl = strlen(key);
	for (const char* p = s; p && *p;) {
		if (strncmp(p, key, kl) == 0)
			n++;
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return n;
}

static void write_settings(const char* body) {
	FILE* f = fopen(path, "w");
	fputs(body, f);
	fclose(f);
}

static const char* new_keys[] = {"games=", "tabsShow=", "tabName=", "homeTitleName=", "titleName=", "titleCount=",
								 "consolesTitleName=", "consolesTitleCount=", "collectionsTitleName=",
								 "collectionsTitleCount=", "toolsTitleName=", "toolsTitleCount=",
								 "homeInfoDetails=", "homeInfoAch=", "homeInfoTime=", "homeStats=",
								 "gamesInfoDetails=", "gamesInfoAch=", "gamesInfoTime=", "switcherInfoDetails=",
								 "switcherInfoAch=", "switcherInfoTime=", "aResumes=", "gameListBackdrop=",
								 "gameListTitleConsole=", "homeCarouselBackdrop=", "homeTitleConsole="};
#define NEW_KEY_COUNT ((int)(sizeof(new_keys) / sizeof(new_keys[0])))

// Every INFO toggle (Details, Achievements, Play time) on every page reads `want`.
static bool all_info(bool want) {
	for (int p = 0; p < INFO_PAGE_COUNT; p++)
		if (CFG_getInfoDetails((InfoPage)p) != want || CFG_getInfoAch((InfoPage)p) != want ||
			CFG_getInfoTime((InfoPage)p) != want)
			return false;
	return true;
}

int main(void) {
	if (!mkdtemp(dir)) {
		printf("FAIL: mkdtemp\n");
		return 1;
	}
	setenv("SHARED_USERDATA_PATH", dir, 1);
	snprintf(path, sizeof(path), "%s/minuisettings.txt", dir);

	// fresh file: the canonical serialization, one key per line
	CFG_setShowClock(true);
	char* fresh = slurp();
	CHECK(fresh != NULL, "fresh settings file written");
	if (!fresh)
		return 1;
	char* canon = strdup(fresh);
	int keys = count_lines(canon);
	printf("serialized keys: %d\n", keys);
	CHECK(keys > 50, "serialization emits every setting");
	CHECK(count_key(canon, "showclock=1") == 1, "changed value written");
	CHECK(count_key(canon, "hintlabels=") == 1, "last serialized key present");

	// a file with many foreign keys around ours (other tools park keys here)
	// and a duplicate of a known key
	FILE* f = fopen(path, "w");
	for (int i = 0; i < 150; i++)
		fprintf(f, "foreign_key_%d=%d\n", i, i);
	fputs("showclock=0\n", f);
	fputs("showclock=0\n", f);
	fclose(f);
	CFG_setShowClock(false);
	CFG_setShowClock(true); // sync with a real change
	char* merged = slurp();
	CHECK(count_key(merged, "foreign_key_") == 150, "unknown lines kept");
	CHECK(count_key(merged, "foreign_key_149=149") == 1, "unknown values kept verbatim");
	CHECK(count_key(merged, "showclock=") == 1 && count_key(merged, "showclock=1") == 1,
		  "duplicate known key collapsed to the current value");
	CHECK(count_lines(merged) == 150 + keys, "every known key merged in, none dropped");
	// every canonical line is present in the merge
	int missing = 0;
	for (char* line = canon; *line;) {
		char* nl = strchr(line, '\n');
		size_t len = nl ? (size_t)(nl - line) + 1 : strlen(line);
		char want[256];
		snprintf(want, sizeof(want), "%.*s", (int)len, line);
		if (!strstr(merged, want))
			missing++;
		line += len;
	}
	CHECK(missing == 0, "all canonical lines in the merged file");

	// the radios: the OSD widgets sed wifi=/bluetooth= into the file themselves, so the file's values win a sync
	// unless this process toggled the radio (then ours does, once)
	f = fopen(path, "w");
	fputs("wifi=0\nbluetooth=1\nonly_foreign=1\n", f);
	fclose(f);
	CFG_setShowClock(false);
	merged = slurp();
	CHECK(!CFG_getWifi() && CFG_getBluetooth(), "the file's radio values are adopted");
	CHECK(count_key(merged, "wifi=0") == 1 && count_key(merged, "bluetooth=1") == 1, "the file's radio values kept");
	CHECK(count_key(merged, "only_foreign=1") == 1, "a lone unknown key kept");
	CHECK(count_lines(merged) == 1 + keys, "every missing known key appended");
	CFG_setWifi(true);
	merged = slurp();
	CHECK(CFG_getWifi() && count_key(merged, "wifi=1") == 1, "an explicit toggle wins over the file");
	f = fopen(path, "w");
	fputs("wifi=0\nbluetooth=0\n", f);
	fclose(f);
	CFG_setShowClock(true); // the explicit flag was consumed: the file's wifi=0 wins again
	merged = slurp();
	CHECK(!CFG_getWifi() && !CFG_getBluetooth(), "the explicit flag is used once");
	CHECK(count_key(merged, "wifi=0") == 1 && count_key(merged, "bluetooth=0") == 1, "the radios follow the file");

	// carry-over: a v2.5 file (no new keys) keeps its look through the old keys it holds
	write_settings("extraInfo=0\npagetitle=0\nbuttonhints=0\n");
	CFG_init(NULL, NULL);
	CHECK(all_info(false), "extraInfo=0: every INFO toggle hidden");
	CHECK(!CFG_getHomeStats(), "pagetitle=0: Home stats hidden");
	CHECK(!CFG_getTabName(), "pagetitle=0: Top row tab name hidden");
	CHECK(CFG_getTitlePageName(TITLE_PAGE_HOME), "pagetitle=0: Home name stays shown");
	CHECK(!CFG_getTitleName(), "pagetitle=0: Games name hidden");
	CHECK(!CFG_getTitleCount(), "no titleCount=: the place hidden");
	CHECK(!CFG_getTitlePageName(TITLE_PAGE_CONSOLES) && !CFG_getTitlePageCount(TITLE_PAGE_CONSOLES),
		  "pagetitle=0: Consoles name and count hidden");
	CHECK(!CFG_getTitlePageName(TITLE_PAGE_COLLECTIONS) && !CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS),
		  "pagetitle=0: Collections name and count hidden");
	CHECK(!CFG_getTitlePageName(TITLE_PAGE_TOOLS) && !CFG_getTitlePageCount(TITLE_PAGE_TOOLS),
		  "pagetitle=0: Tools name hidden and count off by default");
	CHECK(!CFG_getPageTitle(), "pagetitle keeps its stored value for round-trip");
	CHECK(!CFG_getTabsShow(), "buttonhints=0: Top row tabs hidden");
	CHECK(!CFG_getButtonHints(), "buttonhints=0: button hints hidden");
	CHECK(CFG_getShowGames() && CFG_getAResumes(), "keys with no old key start on");
	merged = slurp();
	CHECK(count_key(merged, "homeInfoAch=0") == 1 && count_key(merged, "tabsShow=0") == 1 &&
			  count_key(merged, "titleName=0") == 1 && count_key(merged, "homeStats=0") == 1,
		  "the carried-over values are written");

	// a written new key wins over the old one
	write_settings("extraInfo=0\npagetitle=0\nbuttonhints=0\nhomeInfoTime=1\ntabsShow=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getInfoTime(INFO_PAGE_HOME) && CFG_getTabsShow(), "written new keys win");
	CHECK(!CFG_getInfoDetails(INFO_PAGE_HOME) && !CFG_getInfoAch(INFO_PAGE_HOME) &&
			  !CFG_getInfoDetails(INFO_PAGE_GAMES) && !CFG_getInfoAch(INFO_PAGE_GAMES) &&
			  !CFG_getInfoTime(INFO_PAGE_GAMES) && !CFG_getInfoDetails(INFO_PAGE_SWITCHER) &&
			  !CFG_getInfoAch(INFO_PAGE_SWITCHER) && !CFG_getInfoTime(INFO_PAGE_SWITCHER),
		  "the other INFO toggles still follow extraInfo=0");
	CHECK(!CFG_getHomeStats() && !CFG_getTitleName(), "Home stats and Games name still follow pagetitle=0");
	CHECK(!CFG_getTitleCount(), "titleCount stays off by default");
	CHECK(!CFG_getButtonHints() && CFG_getShowGames() && CFG_getAResumes(), "the rest as before");

	// a written new key is not overridden by a later change of the old one
	write_settings("extraInfo=1\npagetitle=1\nbuttonhints=1\ngamesInfoAch=0\ntitleCount=0\ntabsShow=0\n");
	CFG_init(NULL, NULL);
	CHECK(!CFG_getInfoAch(INFO_PAGE_GAMES) && !CFG_getTitleCount() && !CFG_getTabsShow(),
		  "written new keys win over old keys that are on");
	CHECK(CFG_getInfoTime(INFO_PAGE_GAMES) && CFG_getTitleName() && CFG_getHomeStats(), "unwritten ones follow on");

	// the place: a file without titleCount= reads it hidden, even with pagetitle=1; a written titleCount=1 shows it
	write_settings("pagetitle=1\ntitleName=1\n");
	CFG_init(NULL, NULL);
	CHECK(!CFG_getTitleCount() && CFG_getPageTitle() && CFG_getTitleName(),
		  "no titleCount=: the place hidden, pagetitle=1 notwithstanding");
	write_settings("pagetitle=0\ntitleCount=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getTitleCount(), "titleCount=1: the place shown");

	// a file saved with CRLF line ends: string values carry no '\r', read or written back
	write_settings("fn1Tool=/Tools/A.pak\r\nraUsername=player\r\n");
	CFG_init(NULL, NULL);
	CHECK(strcmp(CFG_getFn1Tool(), "/Tools/A.pak") == 0 && strcmp(CFG_getRAUsername(), "player") == 0,
		  "CRLF file: string values read without the CR");
	CFG_setShowClock(false);
	CFG_setShowClock(true);
	merged = slurp();
	CHECK(strstr(merged, "fn1Tool=/Tools/A.pak\n") && strstr(merged, "raUsername=player\n"),
		  "CRLF file: string values written without the CR");

	// an empty file: every new setting on but the place
	write_settings("");
	CFG_init(NULL, NULL);
	CHECK(all_info(true) && CFG_getHomeStats() && CFG_getTitleName() && CFG_getTabsShow() && CFG_getTabName() &&
			  CFG_getTitlePageName(TITLE_PAGE_HOME) && CFG_getTitlePageName(TITLE_PAGE_CONSOLES) &&
			  CFG_getTitlePageCount(TITLE_PAGE_CONSOLES) && CFG_getTitlePageName(TITLE_PAGE_COLLECTIONS) &&
			  CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS) && CFG_getTitlePageName(TITLE_PAGE_TOOLS) &&
			  CFG_getShowGames() && CFG_getAResumes(),
		  "empty file: every new getter on");
	CHECK(!CFG_getTitleCount() && !CFG_getTitlePageCount(TITLE_PAGE_TOOLS),
		  "empty file: Games and Tools place hidden (their default)");

	// the setters store and read back, and the file holds each new key once
	CFG_setShowGames(false);
	CFG_setTabsShow(false);
	CFG_setTabName(false);
	for (int p = 0; p < TITLE_PAGE_COUNT; p++) {
		CFG_setTitlePageName((TitlePage)p, false);
		if (p > TITLE_PAGE_HOME)
			CFG_setTitlePageCount((TitlePage)p, false);
	}
	CFG_setHomeStats(false);
	CFG_setAResumes(false);
	CFG_setGameListBackdrop(false);
	CFG_setTitleConsole(false);
	CFG_setHomeCarouselBackdrop(false);
	CFG_setHomeTitleConsole(false);
	for (int p = 0; p < INFO_PAGE_COUNT; p++) {
		CFG_setInfoDetails((InfoPage)p, false);
		CFG_setInfoAch((InfoPage)p, false);
		CFG_setInfoTime((InfoPage)p, false);
	}
	CHECK(!CFG_getShowGames() && !CFG_getTabsShow() && !CFG_getTabName() && !CFG_getTitlePageName(TITLE_PAGE_HOME) &&
			  !CFG_getTitleName() && !CFG_getTitleCount() && !CFG_getTitlePageName(TITLE_PAGE_CONSOLES) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_CONSOLES) && !CFG_getTitlePageName(TITLE_PAGE_COLLECTIONS) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS) && !CFG_getTitlePageName(TITLE_PAGE_TOOLS) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_TOOLS) && !CFG_getHomeStats() && !CFG_getAResumes() &&
			  !CFG_getGameListBackdrop() && !CFG_getTitleConsole() && !CFG_getHomeCarouselBackdrop() &&
			  !CFG_getHomeTitleConsole() && all_info(false),
		  "every new setter reads back");
	merged = slurp();
	int once = 0;
	for (int i = 0; i < NEW_KEY_COUNT; i++) {
		char want[64];
		snprintf(want, sizeof(want), "%s0", new_keys[i]);
		if (count_key(merged, new_keys[i]) == 1 && count_key(merged, want) == 1)
			once++;
		else
			printf("  key %s not written once as 0\n", new_keys[i]);
	}
	CHECK(once == NEW_KEY_COUNT, "the written file holds each new key once");
	CFG_init(NULL, NULL);
	CHECK(!CFG_getShowGames() && !CFG_getTabsShow() && !CFG_getTabName() && !CFG_getTitlePageName(TITLE_PAGE_HOME) &&
			  !CFG_getTitleName() && !CFG_getTitleCount() && !CFG_getTitlePageName(TITLE_PAGE_CONSOLES) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_CONSOLES) && !CFG_getTitlePageName(TITLE_PAGE_COLLECTIONS) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS) && !CFG_getTitlePageName(TITLE_PAGE_TOOLS) &&
			  !CFG_getTitlePageCount(TITLE_PAGE_TOOLS) && !CFG_getHomeStats() && !CFG_getAResumes() &&
			  !CFG_getGameListBackdrop() && !CFG_getTitleConsole() && !CFG_getHomeCarouselBackdrop() &&
			  !CFG_getHomeTitleConsole() && all_info(false),
		  "every new key reads back from the file");
	// the old keys keep their own values (on) and do not undo the new ones
	CHECK(CFG_getExtraInfo() && CFG_getPageTitle() && CFG_getButtonHints(), "the old keys stay as written");

	// Home Grid's keys: defaults without them, read back, out-of-range values read as the defaults
	write_settings("");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeGridArt() == HOME_GRID_ART_SQUARE && CFG_getUnselectedArt() == UNSELECTED_ART_ROW_FOCUS &&
			  CFG_getHomeShelf(HOME_SHELF_MOST_PLAYED) && CFG_getHomeShelf(HOME_SHELF_NOT_STARTED) &&
			  CFG_getHomeShelf(HOME_SHELF_PICK_UP) && !CFG_getHomeShelf(HOME_SHELF_COUNT) && !CFG_getHomeShelf(-1),
		  "Home Grid keys: defaults");
	write_settings("homeGridArt=1\nunselectedArt=2\nhomeShelfNotStarted=0\nhomeShelfPickUp=0\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeGridArt() == HOME_GRID_ART_LANDSCAPE && CFG_getUnselectedArt() == UNSELECTED_ART_GREYSCALE &&
			  CFG_getHomeShelf(HOME_SHELF_MOST_PLAYED) && !CFG_getHomeShelf(HOME_SHELF_NOT_STARTED) &&
			  !CFG_getHomeShelf(HOME_SHELF_PICK_UP),
		  "Home Grid keys: read from the file");
	CFG_setShowClock(false);
	merged = slurp();
	CHECK(count_key(merged, "homeGridArt=1") == 1 && count_key(merged, "unselectedArt=2") == 1 &&
			  count_key(merged, "homeShelfMostPlayed=1") == 1 && count_key(merged, "homeShelfNotStarted=0") == 1 &&
			  count_key(merged, "homeShelfPickUp=0") == 1,
		  "Home Grid keys: written back once");
	write_settings("homeGridArt=7\nunselectedArt=-1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeGridArt() == HOME_GRID_ART_SQUARE && CFG_getUnselectedArt() == UNSELECTED_ART_ROW_FOCUS,
		  "Home Grid keys: out of range reads as the default");

	// Home List's art: Screenshot without it, apart from the game lists', an out-of-range value reads as Screenshot
	write_settings("");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeListArt() == GAME_LIST_ART_SCREENSHOT, "Home List art: default");
	write_settings("gamelistart=2\nhomeListArt=5\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListArt() == GAME_LIST_ART_BOXART2D && CFG_getHomeListArt() == GAME_LIST_ART_NONE,
		  "Home List art: apart from the game lists'");
	CFG_setShowClock(false);
	merged = slurp();
	CHECK(count_key(merged, "homeListArt=5") == 1, "Home List art: written back once");
	write_settings("homeListArt=9\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeListArt() == GAME_LIST_ART_SCREENSHOT, "Home List art: out of range reads as Screenshot");

	// The game lists' Grid art: Square without it, apart from Home's, an out-of-range value reads as Square
	write_settings("");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListGridArt() == HOME_GRID_ART_SQUARE, "Game list Grid art: default");
	write_settings("homeGridArt=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeGridArt() == HOME_GRID_ART_LANDSCAPE && CFG_getGameListGridArt() == HOME_GRID_ART_SQUARE,
		  "Game list Grid art: apart from Home's");
	write_settings("gameListGridArt=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListGridArt() == HOME_GRID_ART_LANDSCAPE && CFG_getHomeGridArt() == HOME_GRID_ART_SQUARE,
		  "Game list Grid art: read from the file");
	CFG_setShowClock(false);
	merged = slurp();
	CHECK(count_key(merged, "gameListGridArt=1") == 1 && count_key(merged, "gameListGridArt=") == 1,
		  "Game list Grid art: written back once");
	write_settings("gameListGridArt=5\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListGridArt() == HOME_GRID_ART_SQUARE, "Game list Grid art: out of range reads as Square");

	// One Carousel: a file without the Art type / Backdrop keys reads them from the layout it stored, nothing migrated.
	CHECK(count_key(canon, "backdropart=") == 0, "Carousel: backdropart= is no longer written");
	write_settings("gameListStyle=3\nbackdropart=2\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getGameListStyle() == MENU_STYLE_CAROUSEL && CFG_getCarouselArt() == CAROUSEL_ART_WHEEL &&
			  CFG_getGameListBackdrop(),
		  "Carousel: a stored Backdrop reads as Carousel, its art, Backdrop On");
	CFG_setShowClock(true);
	merged = slurp();
	CHECK(count_key(merged, "gameListStyle=3") == 1, "Carousel: the stored Backdrop layout is left as written");
	CHECK(count_key(merged, "backdropart=2") == 1 && count_key(merged, "backdropart=") == 1,
		  "Carousel: the old backdropart= line is only kept, not rewritten");
	CHECK(count_key(merged, "carouselArt=2") == 1 && count_key(merged, "gameListBackdrop=1") == 1,
		  "Carousel: the read values are written under their own keys");
	write_settings("gameListStyle=2\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_LANDSCAPE && !CFG_getGameListBackdrop(),
		  "Carousel: a stored Carousel keeps its screenshot tiles on black");
	write_settings("");
	CFG_init(NULL, NULL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D && CFG_getGameListBackdrop(), "Carousel: empty file 3D box, On");
	CHECK(CFG_getTitleConsole() && CFG_getHomeTitleConsole() && CFG_getHomeCarouselBackdrop() &&
			  CFG_getHomeCarouselArt() == CAROUSEL_ART_BOX3D && CFG_getHomeOrient3() == MENU_ORIENT3_HORIZONTAL,
		  "Carousel: empty file, the Console titles On, Home's Carousel 3D box, On, Horizontal");
	write_settings("gameListStyle=0\nbackdropart=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D && CFG_getGameListBackdrop(),
		  "Carousel: a stored List takes the defaults");
	write_settings("gameListStyle=2\ncarouselArt=6\ngameListBackdrop=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_PORTRAIT && CFG_getGameListBackdrop(), "Carousel: written keys win");
	write_settings("gameListStyle=3\nbackdropart=1\ncarouselArt=5\ngameListBackdrop=0\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_LANDSCAPE && !CFG_getGameListBackdrop(),
		  "Carousel: written keys win over a stored Backdrop");
	write_settings("homeCarouselOrient=1\nhomeCarouselVerticalAlign=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeOrient3() == MENU_ORIENT3_VRIGHT, "Carousel: Home's Orientation from its stored pair");
	write_settings("homeCarouselArt=4\nhomeCarouselBackdrop=0\nhomeTitleConsole=0\ngameListTitleConsole=0\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeCarouselArt() == CAROUSEL_ART_SQUARE && !CFG_getHomeCarouselBackdrop() &&
			  !CFG_getHomeTitleConsole() && !CFG_getTitleConsole(),
		  "Carousel: Home's keys and the Console titles read from the file");
	CFG_setCarouselArt(9);
	CFG_setHomeCarouselArt(-1);
	CHECK(CFG_getCarouselArt() == CAROUSEL_ART_BOX3D && CFG_getHomeCarouselArt() == CAROUSEL_ART_BOX3D,
		  "Carousel: out-of-range arts are stored as the 3D box art");
	CFG_setHomeOrient3(MENU_ORIENT3_VLEFT);
	CFG_setHomeOrient3(MENU_ORIENT3_HORIZONTAL);
	merged = slurp();
	CHECK(CFG_getHomeOrient3() == MENU_ORIENT3_HORIZONTAL && count_key(merged, "homeCarouselOrient=0") == 1 &&
			  count_key(merged, "homeCarouselVerticalAlign=0") == 1,
		  "Carousel: Home's Orientation written as the pair, Horizontal keeping the side");
	CFG_setHomeOrient3(MENU_ORIENT3_VRIGHT);
	CFG_init(NULL, NULL);
	CHECK(CFG_getHomeOrient3() == MENU_ORIENT3_VRIGHT, "Carousel: Home's Orientation reads back");

	write_settings("menuStyleConsoles=2\nmenuOrientConsoles=1\nmenuStyleCollections=2\nmenuOrientCollections=1\n"
				   "menuStyleTools=2\nmenuOrientTools=1\n");
	CFG_init(NULL, NULL);
	CHECK(CFG_getMenuOrientEffective(MENU_CAT_CONSOLES) == MENU_ORIENT_VERTICAL,
		  "Orientation: a Vertical Consoles Carousel stands on end");
	CHECK(CFG_getMenuOrientEffective(MENU_CAT_COLLECTIONS) == MENU_ORIENT_HORIZONTAL &&
			  CFG_getMenuOrientEffective(MENU_CAT_TOOLS) == MENU_ORIENT_HORIZONTAL,
		  "Orientation: a stored Vertical on Collections and Tools reads as Horizontal");
	CHECK(CFG_getMenuOrient(MENU_CAT_COLLECTIONS) == MENU_ORIENT_VERTICAL,
		  "Orientation: Collections' stored Vertical is still read as stored");
	CFG_sync();
	merged = slurp();
	CHECK(count_key(merged, "menuOrientCollections=1") == 1 && count_key(merged, "menuOrientTools=1") == 1,
		  "Orientation: Collections' and Tools' stored Vertical is not rewritten");

	write_settings("");
	CFG_init(NULL, NULL);
	CFG_setHaptics(false);
	CFG_beginBatch();
	CFG_setHaptics(true);
	CFG_beginBatch();
	CFG_setShowClock(true);
	CFG_endBatch();
	merged = slurp();
	CHECK(count_key(merged, "haptics=0") == 1, "Batch: nothing is written until the outermost end");
	CFG_endBatch();
	merged = slurp();
	CHECK(count_key(merged, "haptics=1") == 1 && count_key(merged, "showclock=1") == 1,
		  "Batch: the outermost end writes every change");
	CFG_setHaptics(false);
	merged = slurp();
	CHECK(count_key(merged, "haptics=0") == 1, "Batch: a setter after it writes at once");
	CFG_endBatch();
	CFG_setHaptics(true);
	merged = slurp();
	CHECK(count_key(merged, "haptics=1") == 1, "Batch: an end without a begin is ignored");
	CFG_beginBatch();
	CFG_setWifi(true);
	write_settings("wifi=0\nbluetooth=1\n");
	CFG_endBatch();
	merged = slurp();
	CHECK(count_key(merged, "wifi=1") == 1 && count_key(merged, "bluetooth=1") == 1,
		  "Batch: our radio toggle wins, one made outside meanwhile is kept");

	CFG_setHaptics(false);
	CFG_beginBatch();
	CFG_setHaptics(true);
	CFG_flushPending();
	merged = slurp();
	CHECK(count_key(merged, "haptics=1") == 1, "Batch: a flush writes what is pending");
	CFG_setHaptics(false);
	merged = slurp();
	CHECK(count_key(merged, "haptics=1") == 1, "Batch: a flush leaves the batch open");
	CFG_endBatch();
	merged = slurp();
	CHECK(count_key(merged, "haptics=0") == 1, "Batch: the end after a flush writes the later change");
	write_settings("untouched=1\n");
	CFG_flushPending();
	CHECK(strcmp(slurp(), "untouched=1\n") == 0, "Batch: a flush with nothing pending writes nothing");

	write_settings("raUsername=player\nraPassword=hunter2\nraToken=tok123\n");
	CFG_init(NULL, NULL);
	const char* print = printed();
	CHECK(strstr(print, "\"haptics\": "), "CFG_print shows the other settings");
	CHECK(!strstr(print, "raUsername") && !strstr(print, "player"), "CFG_print leaves out raUsername");
	CHECK(!strstr(print, "raPassword") && !strstr(print, "hunter2"), "CFG_print leaves out raPassword");
	CHECK(!strstr(print, "raToken") && !strstr(print, "tok123"), "CFG_print leaves out raToken");
	CHECK(strcmp(CFG_getRAUsername(), "player") == 0, "CFG_getRAUsername still gives the username");

	// CFG_get: plain keys, JSON escaping, and the disableSleep override
	write_settings("haptics=0\nemulators=1\nnotifyManualSave=0\nraUsername=player\nfn1Tool=a\"b\\c\nsuspendTimeout=120\ndisableSleep=1\n");
	CFG_init(NULL, NULL);
	char val[256];
	CFG_get("haptics", val);
	CHECK(strcmp(val, "0") == 0, "CFG_get exposes haptics");
	CFG_get("emulators", val);
	CHECK(strcmp(val, "1") == 0, "CFG_get exposes emulators");
	CFG_get("notifyManualSave", val);
	CHECK(strcmp(val, "0") == 0, "CFG_get exposes notifyManualSave");
	CFG_get("fn1Tool", val);
	CHECK(strcmp(val, "\"a\\\"b\\\\c\"") == 0, "CFG_get JSON-escapes string keys");
	strcpy(val, "x");
	CFG_get("raUsername", val);
	CHECK(val[0] == '\0', "CFG_get(raUsername) gives nothing");
	strcpy(val, "x");
	CFG_get("raPassword", val);
	CHECK(val[0] == '\0', "CFG_get(raPassword) gives nothing");
	strcpy(val, "x");
	CFG_get("raToken", val);
	CHECK(val[0] == '\0', "CFG_get(raToken) gives nothing");
	CFG_get("suspendTimeout", val);
	CHECK(strcmp(val, "0") == 0, "CFG_get(suspendTimeout) returns 0 when disableSleep=1");
	CFG_sync();
	merged = slurp();
	CHECK(count_key(merged, "suspendTimeout=120") == 1,
		  "CFG_sync preserves stored suspendTimeout when disableSleep=1");

	// Direct CFG_mergeSerialized check: preserves unknown keys, replaces known keys in place, appends new keys
	const char* old_txt = "customKey=keep\nfoo=1\nfoo=2\n";
	char merge_out[256];
	size_t out_len = 0;
	bool mok = CFG_mergeSerialized(old_txt, strlen(old_txt), "foo=9\nbar=3\n", merge_out, sizeof(merge_out), &out_len);
	CHECK(mok && out_len == strlen("customKey=keep\nfoo=9\nbar=3\n") &&
			  strcmp(merge_out, "customKey=keep\nfoo=9\nbar=3\n") == 0,
		  "CFG_mergeSerialized keeps unknown keys, deduplicates known keys, and appends new keys");

	free(canon);
	unlink(path);
	rmdir(dir);
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
