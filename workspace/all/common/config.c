#include "config.h"
#include "config_io.h"
#include "config_schema.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "defines.h"
#include "rgba.h"
#include "utils.h"

// True while CFG_init is parsing the settings file; CFG_sync no-ops then.
static bool cfg_loading = false;

// Set when THIS process toggles a radio via CFG_setWifi/CFG_setBluetooth
// (outside of load); consumed by the next CFG_sync, where it makes our value
// win over the on-disk one.
static bool cfg_wifi_explicit = false;
static bool cfg_bt_explicit = false;

// Open CFG_beginBatch calls, and whether a sync was asked for meanwhile.
static __thread int cfg_batch_depth = 0;
static __thread bool cfg_batch_pending = false;

NextUISettings settings = {0};

uint32_t THEME_COLOR1_255 = 0;
uint32_t THEME_COLOR2_255 = 0;
uint32_t THEME_COLOR3_255 = 0;
uint32_t THEME_COLOR4_255 = 0;
uint32_t THEME_COLOR5_255 = 0;
uint32_t THEME_COLOR6_255 = 0;
uint32_t THEME_COLOR7_255 = 0;

static inline bool* cfg_bool_ptr(NextUISettings* s, size_t off) {
	return (bool*)((char*)s + off);
}
static inline int* cfg_int_ptr(NextUISettings* s, size_t off) {
	return (int*)((char*)s + off);
}
static inline uint32_t* cfg_u32_ptr(NextUISettings* s, size_t off) {
	return (uint32_t*)((char*)s + off);
}
static inline char* cfg_str_ptr(NextUISettings* s, size_t off) {
	return (char*)s + off;
}

static int cfg_validate_int(const CfgFieldDesc* f, int v) {
	switch (f->vmode) {
	case CFG_V_CLAMP:
		return clamp(v, f->min_val, f->max_val);
	case CFG_V_RANGE_DEF:
		return (v < f->min_val || v > f->max_val) ? f->def_int : v;
	case CFG_V_DEFAULT_VIEW:
		return (v == SCREEN_GAMELIST || v == SCREEN_GAMESWITCHER) ? v : SCREEN_GAMELIST;
	case CFG_V_FONT_ID:
		return 1;
	case CFG_V_MAIN_STYLE:
		return MenuStyle_storeMainMenu(v);
	case CFG_V_GAMELIST_STYLE:
		return MenuStyle_storeGameList(v);
	case CFG_V_ORIENT:
		return MenuStyle_storeOrient(v);
	case CFG_V_VALIGN:
		return MenuStyle_storeVAlign(v);
	case CFG_V_HOME_STYLE:
		return MenuStyle_storeHome(v);
	case CFG_V_CAROUSEL_ART:
		return MenuStyle_storeCarouselArt(v);
	case CFG_V_SWITCHER_LAYOUT:
		return (v == SWITCHER_LAYOUT_LIST) ? SWITCHER_LAYOUT_LIST : SWITCHER_LAYOUT_FULL;
	case CFG_V_BUTTON_LAYOUT:
		return (v == BUTTON_LAYOUT_XBOX) ? BUTTON_LAYOUT_XBOX : BUTTON_LAYOUT_NINTENDO;
	case CFG_V_NONE:
	default:
		return v;
	}
}

void CFG_defaults(NextUISettings* cfg) {
	if (!cfg)
		return;
	memset(cfg, 0, sizeof(*cfg));
	for (int i = 0; i < CFG_SCHEMA_COUNT; i++) {
		const CfgFieldDesc* f = &CFG_SCHEMA[i];
		switch (f->type) {
		case CFG_T_BOOL:
			*cfg_bool_ptr(cfg, f->offset) = (f->def_int != 0);
			break;
		case CFG_T_INT:
			*cfg_int_ptr(cfg, f->offset) = f->def_int;
			break;
		case CFG_T_UINT32:
		case CFG_T_COLOR:
			*cfg_u32_ptr(cfg, f->offset) = f->def_u32;
			break;
		case CFG_T_STR:
			cfg_str_ptr(cfg, f->offset)[0] = '\0';
			break;
		}
	}
}

void CFG_init(FontLoad_callback_t cb, ColorSet_callback_t ccb) {
	CFG_defaults(&settings);
	settings.onFontChange = cb;
	settings.onColorSet = ccb;
	cfg_loading = true;

	bool seen[CFG_SEEN_COUNT];
	memset(seen, 0, sizeof(seen));

	char settingsPath[MAX_PATH];
	CFG_settingsPath(settingsPath, sizeof(settingsPath));
	FILE* file = fopen(settingsPath, "r");
	if (file == NULL) {
		printf("[CFG] Unable to open settings file, loading defaults\n");
	} else {
		int storedGameListStyle = CFG_DEFAULT_GAMELISTSTYLE;
		int storedBackdropArt = CAROUSEL_ART_DEFAULT;
		char line[256];

		while (fgets(line, sizeof(line), file)) {
			int klen = CFG_lineKeyLen(line, strlen(line));
			if (klen <= 0)
				continue;
			char* val = line + klen + 1;

			// Legacy non-schema keys
			if (klen == 11 && strncmp(line, "backdropart", 11) == 0) {
				int tmp = 0;
				if (sscanf(val, "%i", &tmp) == 1)
					storedBackdropArt = tmp;
				continue;
			}
			if (klen == 8 && strncmp(line, "muteLeds", 8) == 0) {
				int tmp = 0;
				if (sscanf(val, "%i", &tmp) == 1)
					CFG_setFnLEDs(tmp != 0);
				continue;
			}

			for (int i = 0; i < CFG_SCHEMA_COUNT; i++) {
				const CfgFieldDesc* f = &CFG_SCHEMA[i];
				if ((int)strlen(f->key) != klen || strncmp(line, f->key, (size_t)klen) != 0)
					continue;

				switch (f->type) {
				case CFG_T_COLOR:
					CFG_setColor(f->color_id, RGBA_parseHex(val));
					break;
				case CFG_T_STR: {
					val[strcspn(val, "\r\n")] = '\0';
					char* dst = cfg_str_ptr(&settings, f->offset);
					snprintf(dst, f->str_cap, "%s", val);
					break;
				}
				case CFG_T_BOOL: {
					int tmp = 0;
					if (sscanf(val, "%i", &tmp) == 1) {
						*cfg_bool_ptr(&settings, f->offset) = (tmp != 0);
						if (f->seen_id != CFG_SEEN_NONE)
							seen[f->seen_id] = true;
					}
					break;
				}
				case CFG_T_UINT32: {
					int tmp = 0;
					if (sscanf(val, "%i", &tmp) == 1) {
						*cfg_u32_ptr(&settings, f->offset) = (uint32_t)tmp;
						if (f->seen_id != CFG_SEEN_NONE)
							seen[f->seen_id] = true;
					}
					break;
				}
				case CFG_T_INT: {
					int tmp = 0;
					if (sscanf(val, "%i", &tmp) == 1) {
						if (f->seen_id == CFG_SEEN_FONT) {
							CFG_setFontId(tmp);
						} else {
							if (f->seen_id == CFG_SEEN_GAMELIST_STYLE)
								storedGameListStyle = tmp;
							*cfg_int_ptr(&settings, f->offset) = cfg_validate_int(f, tmp);
						}
						if (f->seen_id != CFG_SEEN_NONE)
							seen[f->seen_id] = true;
					}
					break;
				}
				}
				break;
			}
		}
		fclose(file);

		// Post-parse legacy carry-over migrations
		static const CfgSeenId info_det_seen[INFO_PAGE_COUNT] = {
			CFG_SEEN_INFO_DETAILS_0, CFG_SEEN_INFO_DETAILS_1, CFG_SEEN_INFO_DETAILS_2};
		static const CfgSeenId info_ach_seen[INFO_PAGE_COUNT] = {
			CFG_SEEN_INFO_ACH_0, CFG_SEEN_INFO_ACH_1, CFG_SEEN_INFO_ACH_2};
		static const CfgSeenId info_time_seen[INFO_PAGE_COUNT] = {
			CFG_SEEN_INFO_TIME_0, CFG_SEEN_INFO_TIME_1, CFG_SEEN_INFO_TIME_2};
		for (int p = 0; p < INFO_PAGE_COUNT; p++) {
			if (!seen[info_det_seen[p]])
				settings.infoDetails[p] = settings.extraInfo;
			if (!seen[info_ach_seen[p]])
				settings.infoAch[p] = settings.extraInfo;
			if (!seen[info_time_seen[p]])
				settings.infoTime[p] = settings.extraInfo;
		}
		if (!seen[CFG_SEEN_TAB_NAME])
			settings.tabName = settings.pageTitle;
		static const CfgSeenId title_name_seen[TITLE_PAGE_COUNT] = {
			CFG_SEEN_TITLE_NAME_0, CFG_SEEN_TITLE_NAME_1, CFG_SEEN_TITLE_NAME_2,
			CFG_SEEN_TITLE_NAME_3, CFG_SEEN_TITLE_NAME_4};
		static const CfgSeenId title_count_seen[TITLE_PAGE_COUNT] = {
			CFG_SEEN_NONE, CFG_SEEN_TITLE_COUNT_1, CFG_SEEN_TITLE_COUNT_2,
			CFG_SEEN_TITLE_COUNT_3, CFG_SEEN_TITLE_COUNT_4};
		for (int p = TITLE_PAGE_GAMES; p < TITLE_PAGE_COUNT; p++) {
			if (!seen[title_name_seen[p]])
				settings.titlePageName[p] = settings.pageTitle;
			if (title_count_seen[p] != CFG_SEEN_NONE && !seen[title_count_seen[p]] &&
				(p == TITLE_PAGE_CONSOLES || p == TITLE_PAGE_COLLECTIONS))
				settings.titlePageCount[p] = settings.pageTitle;
		}
		if (!seen[CFG_SEEN_HOME_STATS])
			settings.homeStats = settings.pageTitle;
		if (!seen[CFG_SEEN_TABS_SHOW])
			settings.tabsShow = settings.buttonHints;
		if (!seen[CFG_SEEN_CAROUSEL_ART])
			settings.carouselArt =
				MenuStyle_carouselArtFor(seen[CFG_SEEN_GAMELIST_STYLE], storedGameListStyle, storedBackdropArt);
		if (!seen[CFG_SEEN_GAMELIST_BACKDROP])
			settings.gameListBackdrop =
				MenuStyle_backdropFor(seen[CFG_SEEN_GAMELIST_STYLE], storedGameListStyle);
	}

	// Populate THEME_COLOR1_255..7_255 globals and notify callback
	for (int id = 1; id <= 7; id++)
		CFG_setColor(id, CFG_getColor(id));
	if (!seen[CFG_SEEN_FONT])
		CFG_setFontId(CFG_getFontId());

	cfg_loading = false;
	CFG_sync();
}

// ---- Getters & Setters ------------------------------------------------------

#define CFG_BOOL_GS(Name, Field) \
	bool CFG_get##Name(void) {   \
		return settings.Field;   \
	}                            \
	void CFG_set##Name(bool v) { \
		settings.Field = v;      \
		CFG_sync();              \
	}

#define CFG_RAW_INT_GS(Name, Field) \
	int CFG_get##Name(void) {       \
		return settings.Field;      \
	}                               \
	void CFG_set##Name(int v) {     \
		settings.Field = v;         \
		CFG_sync();                 \
	}

#define CFG_CLAMP_INT_GS(Name, Field, Lo, Hi)  \
	int CFG_get##Name(void) {                  \
		return settings.Field;                 \
	}                                          \
	void CFG_set##Name(int v) {                \
		settings.Field = clamp(v, (Lo), (Hi)); \
		CFG_sync();                            \
	}

#define CFG_STR_GS(Name, Field)                                     \
	const char* CFG_get##Name(void) {                               \
		return settings.Field;                                      \
	}                                                               \
	void CFG_set##Name(const char* v) {                             \
		if (v) {                                                    \
			strncpy(settings.Field, v, sizeof(settings.Field) - 1); \
			settings.Field[sizeof(settings.Field) - 1] = '\0';      \
		} else {                                                    \
			settings.Field[0] = '\0';                               \
		}                                                           \
		CFG_sync();                                                 \
	}

int CFG_getFontId(void) {
	return settings.font;
}

void CFG_setFontId(int id) {
	(void)id;
	settings.font = 1;
	if (settings.onFontChange) {
		char font_path[MAX_PATH];
		snprintf(font_path, sizeof(font_path), "%s/font1.ttf", RES_PATH);
		settings.onFontChange(font_path);
	}
}

uint32_t CFG_getColor(int color_id) {
	switch (color_id) {
	case 1:
		return settings.color1_255;
	case 2:
		return settings.color2_255;
	case 3:
		return settings.color3_255;
	case 4:
		return settings.color4_255;
	case 5:
		return settings.color5_255;
	case 6:
		return settings.color6_255;
	case 7:
		return settings.color7_255;
	default:
		return 0;
	}
}

void CFG_setColor(int color_id, uint32_t color) {
	switch (color_id) {
	case 1:
		settings.color1_255 = color;
		THEME_COLOR1_255 = color;
		break;
	case 2:
		settings.color2_255 = color;
		THEME_COLOR2_255 = color;
		break;
	case 3:
		settings.color3_255 = color;
		THEME_COLOR3_255 = color;
		break;
	case 4:
		settings.color4_255 = color;
		THEME_COLOR4_255 = color;
		break;
	case 5:
		settings.color5_255 = color;
		THEME_COLOR5_255 = color;
		break;
	case 6:
		settings.color6_255 = color;
		THEME_COLOR6_255 = color;
		break;
	case 7:
		settings.color7_255 = color;
		THEME_COLOR7_255 = color;
		break;
	default:
		break;
	}
	if (settings.onColorSet)
		settings.onColorSet();
	CFG_sync();
}

CFG_BOOL_GS(ShowFolderNamesAtRoot, showFolderNamesAtRoot)
CFG_BOOL_GS(PowerOffProtection, powerOffProtection)
CFG_BOOL_GS(ShowClock, showClock)
CFG_BOOL_GS(Clock24H, clock24h)
CFG_BOOL_GS(ShowBatteryPercent, showBatteryPercent)
CFG_BOOL_GS(ShowSearchHint, showSearchHint)
CFG_BOOL_GS(ShowRecentHint, showRecentHint)
CFG_BOOL_GS(ShowNetplayHint, showNetplayHint)
CFG_BOOL_GS(MenuAnimations, showMenuAnimations)
CFG_BOOL_GS(MenuTransitions, showMenuTransitions)
CFG_BOOL_GS(ShowRecents, showRecents)
CFG_BOOL_GS(ShowTools, showTools)
CFG_BOOL_GS(ShowHome, showHome)
CFG_BOOL_GS(GameListBackdrop, gameListBackdrop)
CFG_BOOL_GS(TitleConsole, titleConsole)
CFG_BOOL_GS(HomeCarouselBackdrop, homeCarouselBackdrop)
CFG_BOOL_GS(HomeTitleConsole, homeTitleConsole)
CFG_BOOL_GS(ButtonHints, buttonHints)
CFG_BOOL_GS(ExtraInfo, extraInfo)
CFG_BOOL_GS(ShowGames, showGames)
CFG_BOOL_GS(TabsShow, tabsShow)
CFG_BOOL_GS(TabName, tabName)
CFG_BOOL_GS(HomeStats, homeStats)
CFG_BOOL_GS(AResumes, aResumes)
CFG_BOOL_GS(GridRing, gridRing)
CFG_BOOL_GS(PageTitle, pageTitle)
CFG_BOOL_GS(ShowCollections, showCollections)
CFG_BOOL_GS(ShowEmulators, showEmulators)
CFG_BOOL_GS(GameSwitcherResumableOnly, gameSwitcherResumableOnly)
CFG_BOOL_GS(Haptics, haptics)
CFG_BOOL_GS(UseExtractedFileName, useExtractedFileName)
CFG_BOOL_GS(FnLEDs, fnLeds)
CFG_BOOL_GS(WifiDiagnostics, wifiDiagnostics)
CFG_BOOL_GS(BluetoothDiagnostics, bluetoothDiagnostics)
CFG_BOOL_GS(AudioRateNegotiation, audioRateNegotiation)
CFG_BOOL_GS(NTP, ntp)
CFG_BOOL_GS(NotifyManualSave, notifyManualSave)
CFG_BOOL_GS(NotifyLoad, notifyLoad)
CFG_BOOL_GS(NotifyScreenshot, notifyScreenshot)
CFG_BOOL_GS(NotifyAdjustments, notifyAdjustments)
CFG_BOOL_GS(RAEnable, raEnable)
CFG_BOOL_GS(RAHardcoreMode, raHardcoreMode)
CFG_BOOL_GS(RAAuthenticated, raAuthenticated)
CFG_BOOL_GS(RAShowNotifications, raShowNotifications)
CFG_BOOL_GS(KeepAwakeUSB, keepAwakeUSB)
CFG_BOOL_GS(DisableSleep, disableSleep)
CFG_BOOL_GS(SSHOnBoot, sshOnBoot)
CFG_BOOL_GS(DebugLogging, debugLogging)
CFG_BOOL_GS(HintLabels, hintLabels)

CFG_RAW_INT_GS(SaveFormat, saveFormat)
CFG_RAW_INT_GS(StateFormat, stateFormat)
CFG_RAW_INT_GS(BluetoothSamplingrateLimit, bluetoothSamplerateLimit)
CFG_RAW_INT_GS(CurrentTimezone, currentTimezone)

CFG_CLAMP_INT_GS(GameSwitcherScaling, gameSwitcherScaling, 0, GFX_SCALE_NUM_OPTIONS)
CFG_CLAMP_INT_GS(NotifyDuration, notifyDuration, 1, 3)
CFG_CLAMP_INT_GS(RANotificationDuration, raNotificationDuration, 1, 5)
CFG_CLAMP_INT_GS(RAProgressNotificationDuration, raProgressNotificationDuration, 0, 5)
CFG_CLAMP_INT_GS(RAAchievementSortOrder, raAchievementSortOrder, 0, RA_SORT_COUNT - 1)

CFG_STR_GS(Fn1Tool, fn1Tool)
CFG_STR_GS(Fn2Tool, fn2Tool)
CFG_STR_GS(RAUsername, raUsername)
CFG_STR_GS(RAPassword, raPassword)
CFG_STR_GS(RAToken, raToken)

uint32_t CFG_getScreenTimeoutSecs(void) {
	return settings.screenTimeoutSecs;
}
void CFG_setScreenTimeoutSecs(uint32_t secs) {
	settings.screenTimeoutSecs = secs;
	CFG_sync();
}

uint32_t CFG_getSuspendTimeoutSecs(void) {
	if (settings.disableSleep)
		return 0;
	return settings.suspendTimeoutSecs;
}
void CFG_setSuspendTimeoutSecs(uint32_t secs) {
	settings.suspendTimeoutSecs = secs;
	CFG_sync();
}

int CFG_getConsoleArt(void) {
	return settings.consoleArt;
}
void CFG_setConsoleArt(int art) {
	settings.consoleArt = (art < CONSOLE_ART_BACKGROUND || art >= CONSOLE_ART_COUNT) ? CFG_DEFAULT_CONSOLEART : art;
	CFG_sync();
}
bool CFG_getMenuControllerArt(void) {
	return settings.consoleArt == CONSOLE_ART_CONTROLLER;
}

int CFG_getGameListArt(void) {
	return settings.gameListArt;
}
void CFG_setGameListArt(int art) {
	settings.gameListArt = (art < GAME_LIST_ART_SCREENSHOT || art >= GAME_LIST_ART_COUNT) ? CFG_DEFAULT_GAMELISTART : art;
	CFG_sync();
}

int CFG_getCarouselArt(void) {
	return MenuStyle_storeCarouselArt(settings.carouselArt);
}
void CFG_setCarouselArt(int art) {
	settings.carouselArt = MenuStyle_storeCarouselArt(art);
	CFG_sync();
}

int CFG_getHomeCarouselArt(void) {
	return MenuStyle_storeCarouselArt(settings.homeCarouselArt);
}
void CFG_setHomeCarouselArt(int art) {
	settings.homeCarouselArt = MenuStyle_storeCarouselArt(art);
	CFG_sync();
}

int CFG_getHomeOrient3(void) {
	return MenuStyle_orient3(settings.homeCarouselOrient, settings.homeCarouselVAlign);
}
void CFG_setHomeOrient3(int v) {
	int orient = settings.homeCarouselOrient, valign = settings.homeCarouselVAlign;
	MenuStyle_fromOrient3(v, &orient, &valign);
	settings.homeCarouselOrient = MenuStyle_storeOrient(orient);
	settings.homeCarouselVAlign = MenuStyle_storeVAlign(valign);
	CFG_sync();
}

bool CFG_getTitlePageName(TitlePage page) {
	return (unsigned)page < TITLE_PAGE_COUNT ? settings.titlePageName[page] : CFG_DEFAULT_TITLENAME;
}
void CFG_setTitlePageName(TitlePage page, bool show) {
	if ((unsigned)page >= TITLE_PAGE_COUNT)
		return;
	settings.titlePageName[page] = show;
	CFG_sync();
}

bool CFG_getTitlePageCount(TitlePage page) {
	if ((unsigned)page <= TITLE_PAGE_HOME || (unsigned)page >= TITLE_PAGE_COUNT)
		return false;
	return settings.titlePageCount[page];
}
void CFG_setTitlePageCount(TitlePage page, bool show) {
	if ((unsigned)page <= TITLE_PAGE_HOME || (unsigned)page >= TITLE_PAGE_COUNT)
		return;
	settings.titlePageCount[page] = show;
	CFG_sync();
}

bool CFG_getTitleName(void) {
	return CFG_getTitlePageName(TITLE_PAGE_GAMES);
}
void CFG_setTitleName(bool show) {
	CFG_setTitlePageName(TITLE_PAGE_GAMES, show);
}
bool CFG_getTitleCount(void) {
	return CFG_getTitlePageCount(TITLE_PAGE_GAMES);
}
void CFG_setTitleCount(bool show) {
	CFG_setTitlePageCount(TITLE_PAGE_GAMES, show);
}

int CFG_getHomeGridArt(void) {
	int art = settings.homeGridArt;
	return (art < HOME_GRID_ART_SQUARE || art >= HOME_GRID_ART_COUNT) ? CFG_DEFAULT_HOMEGRIDART : art;
}
void CFG_setHomeGridArt(int art) {
	settings.homeGridArt = (art < HOME_GRID_ART_SQUARE || art >= HOME_GRID_ART_COUNT) ? CFG_DEFAULT_HOMEGRIDART : art;
	CFG_sync();
}

int CFG_getGameListGridArt(void) {
	int art = settings.gameListGridArt;
	return (art < HOME_GRID_ART_SQUARE || art >= HOME_GRID_ART_COUNT) ? CFG_DEFAULT_GAMELISTGRIDART : art;
}
void CFG_setGameListGridArt(int art) {
	settings.gameListGridArt =
		(art < HOME_GRID_ART_SQUARE || art >= HOME_GRID_ART_COUNT) ? CFG_DEFAULT_GAMELISTGRIDART : art;
	CFG_sync();
}

int CFG_getHomeListArt(void) {
	int art = settings.homeListArt;
	return (art < GAME_LIST_ART_SCREENSHOT || art >= GAME_LIST_ART_COUNT) ? CFG_DEFAULT_HOMELISTART : art;
}
void CFG_setHomeListArt(int art) {
	settings.homeListArt = (art < GAME_LIST_ART_SCREENSHOT || art >= GAME_LIST_ART_COUNT) ? CFG_DEFAULT_HOMELISTART : art;
	CFG_sync();
}

bool CFG_getHomeShelf(int shelf) {
	return (unsigned)shelf < HOME_SHELF_COUNT ? settings.homeShelf[shelf] : false;
}
void CFG_setHomeShelf(int shelf, bool show) {
	if ((unsigned)shelf >= HOME_SHELF_COUNT)
		return;
	settings.homeShelf[shelf] = show;
	CFG_sync();
}

int CFG_getUnselectedArt(void) {
	int mode = settings.unselectedArt;
	return (mode < UNSELECTED_ART_ROW_FOCUS || mode >= UNSELECTED_ART_COUNT) ? CFG_DEFAULT_UNSELECTEDART : mode;
}
void CFG_setUnselectedArt(int mode) {
	settings.unselectedArt =
		(mode < UNSELECTED_ART_ROW_FOCUS || mode >= UNSELECTED_ART_COUNT) ? CFG_DEFAULT_UNSELECTEDART : mode;
	CFG_sync();
}

bool CFG_getInfoDetails(InfoPage page) {
	return (unsigned)page < INFO_PAGE_COUNT ? settings.infoDetails[page] : CFG_DEFAULT_INFODETAILS;
}
void CFG_setInfoDetails(InfoPage page, bool show) {
	if ((unsigned)page >= INFO_PAGE_COUNT)
		return;
	settings.infoDetails[page] = show;
	CFG_sync();
}

bool CFG_getInfoAch(InfoPage page) {
	return (unsigned)page < INFO_PAGE_COUNT ? settings.infoAch[page] : CFG_DEFAULT_INFOACH;
}
void CFG_setInfoAch(InfoPage page, bool show) {
	if ((unsigned)page >= INFO_PAGE_COUNT)
		return;
	settings.infoAch[page] = show;
	CFG_sync();
}

bool CFG_getInfoTime(InfoPage page) {
	return (unsigned)page < INFO_PAGE_COUNT ? settings.infoTime[page] : CFG_DEFAULT_INFOTIME;
}
void CFG_setInfoTime(InfoPage page, bool show) {
	if ((unsigned)page >= INFO_PAGE_COUNT)
		return;
	settings.infoTime[page] = show;
	CFG_sync();
}

int CFG_getSwitcherLayout(void) {
	return settings.switcherLayout == SWITCHER_LAYOUT_LIST ? SWITCHER_LAYOUT_LIST : SWITCHER_LAYOUT_FULL;
}
void CFG_setSwitcherLayout(int layout) {
	settings.switcherLayout = layout == SWITCHER_LAYOUT_LIST ? SWITCHER_LAYOUT_LIST : SWITCHER_LAYOUT_FULL;
	CFG_sync();
}

int CFG_getMenuStyle(int category) {
	if (category < 0 || category >= MENU_CAT_COUNT)
		return MENU_STYLE_LIST;
	return MenuStyle_mainMenu(settings.menuStyle[category]);
}
void CFG_setMenuStyle(int category, int style) {
	if (category < 0 || category >= MENU_CAT_COUNT)
		return;
	settings.menuStyle[category] = MenuStyle_storeMainMenu(style);
	CFG_sync();
}

int CFG_getGameListStyle(void) {
	return MenuStyle_gameList(settings.gameListStyle);
}
void CFG_setGameListStyle(int style) {
	settings.gameListStyle = MenuStyle_storeGameList(style);
	CFG_sync();
}

int CFG_getMenuOrient(int category) {
	if (category < 0 || category >= MENU_CAT_COUNT)
		return MENU_ORIENT_HORIZONTAL;
	return MenuStyle_storeOrient(settings.menuOrient[category]);
}
void CFG_setMenuOrient(int category, int orient) {
	if (category < 0 || category >= MENU_CAT_COUNT)
		return;
	settings.menuOrient[category] = MenuStyle_storeOrient(orient);
	CFG_sync();
}

int CFG_getGameListOrient(void) {
	return MenuStyle_storeOrient(settings.gameListOrient);
}
void CFG_setGameListOrient(int orient) {
	settings.gameListOrient = MenuStyle_storeOrient(orient);
	CFG_sync();
}

int CFG_getGameListVAlign(void) {
	return MenuStyle_storeVAlign(settings.gameListVAlign);
}
void CFG_setGameListVAlign(int valign) {
	settings.gameListVAlign = MenuStyle_storeVAlign(valign);
	CFG_sync();
}

void CFG_setGameListOrient3(int v) {
	int orient = settings.gameListOrient, valign = settings.gameListVAlign;
	MenuStyle_fromOrient3(v, &orient, &valign);
	CFG_beginBatch();
	CFG_setGameListOrient(orient);
	if (orient == MENU_ORIENT_VERTICAL)
		CFG_setGameListVAlign(valign);
	CFG_endBatch();
}

int CFG_getHomeStyle(void) {
	return MenuStyle_storeHome(settings.homeStyle);
}
void CFG_setHomeStyle(int style) {
	settings.homeStyle = MenuStyle_storeHome(style);
	CFG_sync();
}

int CFG_getMenuOrientEffective(int category) {
	if (category != MENU_CAT_CONSOLES)
		return MENU_ORIENT_HORIZONTAL;
	return MenuStyle_mainMenuOrient(settings.menuStyle[category], settings.menuOrient[category]);
}

int CFG_getGameListOrientEffective(void) {
	return MenuStyle_gameListOrient(settings.gameListStyle, settings.gameListOrient);
}

bool CFG_getWifi(void) {
	return settings.wifi;
}
void CFG_setWifi(bool on) {
	settings.wifi = on;
	if (!cfg_loading)
		cfg_wifi_explicit = true;
	CFG_sync();
}

bool CFG_getBluetooth(void) {
	return settings.bluetooth;
}
void CFG_setBluetooth(bool on) {
	settings.bluetooth = on;
	if (!cfg_loading)
		cfg_bt_explicit = true;
	CFG_sync();
}

int CFG_getDefaultView(void) {
	return settings.defaultView;
}
void CFG_setDefaultView(int view) {
	if (view != SCREEN_GAMELIST && view != SCREEN_GAMESWITCHER)
		view = SCREEN_GAMELIST;
	settings.defaultView = view;
	CFG_sync();
}

int CFG_getButtonLayout(void) {
	return settings.buttonLayout;
}
void CFG_setButtonLayout(int layout) {
	settings.buttonLayout = (layout == BUTTON_LAYOUT_XBOX) ? BUTTON_LAYOUT_XBOX : BUTTON_LAYOUT_NINTENDO;
	CFG_sync();
}

// ---- Query, Serialization, Sync, Print --------------------------------------

// The RetroAchievements user name, password and token: never handed out by key or printed (nextval's output gets
// pasted into bug reports).
static bool cfg_key_is_secret(const char* key) {
	return strcmp(key, "raUsername") == 0 || strcmp(key, "raPassword") == 0 || strcmp(key, "raToken") == 0;
}

void CFG_get(const char* key, char* value) {
	if (!key || !value)
		return;
	if (cfg_key_is_secret(key)) {
		value[0] = '\0';
		return;
	}

	// Meta & legacy alias keys
	if (strcmp(key, "fontpath") == 0) {
		snprintf(value, MAX_PATH, "\"%s/font1.ttf\"", RES_PATH);
		return;
	}
	if (strcmp(key, "muteLeds") == 0) {
		snprintf(value, MAX_PATH, "%i", CFG_getFnLEDs());
		return;
	}
	// Keys whose runtime getter differs from raw stored settings.*
	if (strcmp(key, "suspendTimeout") == 0) {
		snprintf(value, MAX_PATH, "%i", (int)CFG_getSuspendTimeoutSecs());
		return;
	}
	if (strcmp(key, "gameListStyle") == 0) {
		snprintf(value, MAX_PATH, "%i", CFG_getGameListStyle());
		return;
	}
	if (strcmp(key, "menuStyleConsoles") == 0) {
		snprintf(value, MAX_PATH, "%i", CFG_getMenuStyle(MENU_CAT_CONSOLES));
		return;
	}
	if (strcmp(key, "menuStyleCollections") == 0) {
		snprintf(value, MAX_PATH, "%i", CFG_getMenuStyle(MENU_CAT_COLLECTIONS));
		return;
	}
	if (strcmp(key, "menuStyleTools") == 0) {
		snprintf(value, MAX_PATH, "%i", CFG_getMenuStyle(MENU_CAT_TOOLS));
		return;
	}

	for (int i = 0; i < CFG_SCHEMA_COUNT; i++) {
		const CfgFieldDesc* f = &CFG_SCHEMA[i];
		if (strcmp(key, f->key) != 0)
			continue;
		switch (f->type) {
		case CFG_T_BOOL:
			snprintf(value, MAX_PATH, "%i", *cfg_bool_ptr(&settings, f->offset) ? 1 : 0);
			return;
		case CFG_T_UINT32:
			snprintf(value, MAX_PATH, "%i", (int)*cfg_u32_ptr(&settings, f->offset));
			return;
		case CFG_T_COLOR:
			snprintf(value, MAX_PATH, "\"0x%08X\"", *cfg_u32_ptr(&settings, f->offset));
			return;
		case CFG_T_STR:
			CFG_formatJsonString(cfg_str_ptr(&settings, f->offset), value, MAX_PATH);
			return;
		case CFG_T_INT: {
			int v = *cfg_int_ptr(&settings, f->offset);
			if (f->vmode == CFG_V_ORIENT || f->vmode == CFG_V_VALIGN || f->vmode == CFG_V_HOME_STYLE ||
				f->vmode == CFG_V_CAROUSEL_ART || f->vmode == CFG_V_SWITCHER_LAYOUT ||
				(f->vmode == CFG_V_RANGE_DEF &&
				 (strcmp(key, "homeGridArt") == 0 || strcmp(key, "gameListGridArt") == 0 ||
				  strcmp(key, "homeListArt") == 0 || strcmp(key, "unselectedArt") == 0)))
				v = cfg_validate_int(f, v);
			snprintf(value, MAX_PATH, "%i", v);
			return;
		}
		}
	}

	value[0] = '\0';
}

static int CFG_serialize(char* buf, size_t cap) {
	size_t off = 0;
	for (int i = 0; i < CFG_SCHEMA_COUNT; i++) {
		const CfgFieldDesc* f = &CFG_SCHEMA[i];
		int n = -1;
		switch (f->type) {
		case CFG_T_BOOL:
			n = snprintf(buf + off, cap - off, "%s=%i\n", f->key, *cfg_bool_ptr(&settings, f->offset) ? 1 : 0);
			break;
		case CFG_T_INT:
			n = snprintf(buf + off, cap - off, "%s=%i\n", f->key, *cfg_int_ptr(&settings, f->offset));
			break;
		case CFG_T_UINT32:
			n = snprintf(buf + off, cap - off, "%s=%i\n", f->key, (int)*cfg_u32_ptr(&settings, f->offset));
			break;
		case CFG_T_COLOR:
			n = snprintf(buf + off, cap - off, "%s=0x%08X\n", f->key, *cfg_u32_ptr(&settings, f->offset));
			break;
		case CFG_T_STR:
			n = snprintf(buf + off, cap - off, "%s=%s\n", f->key, cfg_str_ptr(&settings, f->offset));
			break;
		}
		if (n < 0 || (size_t)n >= cap - off)
			return -1;
		off += (size_t)n;
	}
	return (int)off;
}

void CFG_sync(void) {
	if (cfg_loading)
		return;
	if (cfg_batch_depth > 0) {
		cfg_batch_pending = true;
		return;
	}

	char settingsPath[MAX_PATH];
	CFG_settingsPath(settingsPath, sizeof(settingsPath));

	static char old_buf[CFG_FILE_MAX];
	size_t old_len = 0;
	FILE* rf = fopen(settingsPath, "r");
	if (rf) {
		old_len = fread(old_buf, 1, sizeof(old_buf) - 1, rf);
		fclose(rf);
	}
	old_buf[old_len] = '\0';

	// Radio authority: on-disk wifi=/bluetooth= wins unless explicitly toggled here.
	int disk_val = 0;
	if (cfg_wifi_explicit)
		cfg_wifi_explicit = false;
	else if (CFG_fileKeyInt(old_buf, "wifi=", &disk_val))
		settings.wifi = disk_val != 0;
	if (cfg_bt_explicit)
		cfg_bt_explicit = false;
	else if (CFG_fileKeyInt(old_buf, "bluetooth=", &disk_val))
		settings.bluetooth = disk_val != 0;

	static char ours[CFG_FILE_MAX];
	if (CFG_serialize(ours, sizeof(ours)) < 0) {
		printf("[CFG] settings serialization overflow, not writing\n");
		return;
	}

	static char merged[CFG_FILE_MAX];
	const char* out = ours;
	size_t out_len = strlen(ours);
	size_t merged_len = 0;
	if (CFG_mergeSerialized(old_buf, old_len, ours, merged, sizeof(merged), &merged_len)) {
		out = merged;
		out_len = merged_len;
	}

	if (out_len == old_len && memcmp(out, old_buf, old_len) == 0)
		return;

	if (!writeFileAtomic(settingsPath, out, out_len))
		printf("[CFG] Unable to write settings file\n");
}

void CFG_flushPending(void) {
	if (!cfg_batch_pending)
		return;
	int depth = cfg_batch_depth;
	cfg_batch_depth = 0;
	cfg_batch_pending = false;
	CFG_sync();
	cfg_batch_depth = depth;
}

void CFG_beginBatch(void) {
	cfg_batch_depth++;
}

void CFG_endBatch(void) {
	if (cfg_batch_depth <= 0 || --cfg_batch_depth > 0 || !cfg_batch_pending)
		return;
	cfg_batch_pending = false;
	CFG_sync();
}

void CFG_print(void) {
	printf("{\n");
	for (int i = 0; i < CFG_SCHEMA_COUNT; i++) {
		const CfgFieldDesc* f = &CFG_SCHEMA[i];
		if (cfg_key_is_secret(f->key))
			continue;
		switch (f->type) {
		case CFG_T_BOOL:
			printf("\t\"%s\": %i,\n", f->key, *cfg_bool_ptr(&settings, f->offset) ? 1 : 0);
			break;
		case CFG_T_INT:
			printf("\t\"%s\": %i,\n", f->key, *cfg_int_ptr(&settings, f->offset));
			break;
		case CFG_T_UINT32:
			printf("\t\"%s\": %i,\n", f->key, (int)*cfg_u32_ptr(&settings, f->offset));
			break;
		case CFG_T_COLOR:
			printf("\t\"%s\": \"0x%08X\",\n", f->key, *cfg_u32_ptr(&settings, f->offset));
			break;
		case CFG_T_STR: {
			char jbuf[MAX_PATH];
			CFG_formatJsonString(cfg_str_ptr(&settings, f->offset), jbuf, sizeof(jbuf));
			printf("\t\"%s\": %s,\n", f->key, jbuf);
			break;
		}
		}
	}
	printf("\t\"fontpath\": \"%s/font1.ttf\"\n", RES_PATH);
	printf("}\n");
}

void CFG_quit(void) {
	CFG_sync();
}
