#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include "defines.h"
#include "utils.h"
#include "rgba.h"

// True while CFG_init is parsing the settings file; CFG_sync no-ops then,
// because init loads values through the public setters and every setter syncs.
static bool cfg_loading = false;

// Set when THIS process toggles a radio via CFG_setWifi/CFG_setBluetooth
// (outside of load); consumed by the next CFG_sync, where it makes our value
// win over the on-disk one. See the radio-key handling in CFG_sync.
static bool cfg_wifi_explicit = false;
static bool cfg_bt_explicit = false;

NextUISettings settings = {0};

// minuisettings.txt keys for the per-tab main menu styles, indexed by MENU_CAT_*.
static const char* menu_style_keys[MENU_CAT_COUNT] = {
	"menuStyleConsoles", "menuStyleCollections", "menuStyleTools"};
// minuisettings.txt keys for the per-tab main menu orientations, indexed by MENU_CAT_*.
static const char* menu_orient_keys[MENU_CAT_COUNT] = {
	"menuOrientConsoles", "menuOrientCollections", "menuOrientTools"};

// minuisettings.txt keys for the per-page INFO toggles, indexed by INFO_PAGE_*.
static const char* info_details_keys[INFO_PAGE_COUNT] = {"homeInfoDetails", "gamesInfoDetails", "switcherInfoDetails"};
static const char* info_ach_keys[INFO_PAGE_COUNT] = {"homeInfoAch", "gamesInfoAch", "switcherInfoAch"};
static const char* info_time_keys[INFO_PAGE_COUNT] = {"homeInfoTime", "gamesInfoTime", "switcherInfoTime"};
// minuisettings.txt keys for the per-page PAGE TITLE toggles, indexed by TITLE_PAGE_*.
static const char* title_page_name_keys[TITLE_PAGE_COUNT] = {
	"homeTitleName", "titleName", "consolesTitleName", "collectionsTitleName", "toolsTitleName"};
static const char* title_page_count_keys[TITLE_PAGE_COUNT] = {
	NULL, "titleCount", "consolesTitleCount", "collectionsTitleCount", "toolsTitleCount"};
// minuisettings.txt keys for Home's shelf toggles, indexed by HOME_SHELF_*.
static const char* home_shelf_keys[HOME_SHELF_COUNT] = {"homeShelfMostPlayed", "homeShelfNotStarted",
														"homeShelfPickUp"};

// The settings file: $SHARED_USERDATA_PATH (what launch.sh exports), else the compile-time path. Read and written
// at the same place.
static void CFG_settingsPath(char* out, size_t cap) {
	const char* shared_userdata = getenv("SHARED_USERDATA_PATH");
	if (!shared_userdata || !shared_userdata[0])
		shared_userdata = SHARED_USERDATA_PATH;
	snprintf(out, cap, "%s/minuisettings.txt", shared_userdata);
}

// deprecated
uint32_t THEME_COLOR1_255;
uint32_t THEME_COLOR2_255;
uint32_t THEME_COLOR3_255;
uint32_t THEME_COLOR4_255;
uint32_t THEME_COLOR5_255;
uint32_t THEME_COLOR6_255;
uint32_t THEME_COLOR7_255;

void CFG_defaults(NextUISettings* cfg) {
	if (!cfg)
		return;

	NextUISettings defaults = {
		.font = CFG_DEFAULT_FONT_ID,
		.color1_255 = CFG_DEFAULT_COLOR1,
		.color2_255 = CFG_DEFAULT_COLOR2,
		.color3_255 = CFG_DEFAULT_COLOR3,
		.color4_255 = CFG_DEFAULT_COLOR4,
		.color5_255 = CFG_DEFAULT_COLOR5,
		.color6_255 = CFG_DEFAULT_COLOR6,
		.color7_255 = CFG_DEFAULT_COLOR7,
		.menuStyle = {CFG_DEFAULT_MENUSTYLE_FOR(MENU_CAT_CONSOLES), CFG_DEFAULT_MENUSTYLE_FOR(MENU_CAT_COLLECTIONS),
					  CFG_DEFAULT_MENUSTYLE_FOR(MENU_CAT_TOOLS)},
		.gameListStyle = CFG_DEFAULT_GAMELISTSTYLE,
		.menuOrient = {CFG_DEFAULT_MENUORIENT, CFG_DEFAULT_MENUORIENT, CFG_DEFAULT_MENUORIENT},
		.gameListOrient = CFG_DEFAULT_GAMELISTORIENT,
		.gameListVAlign = CFG_DEFAULT_GAMELISTVALIGN,
		.homeStyle = CFG_DEFAULT_HOMESTYLE,
		.homeCarouselOrient = CFG_DEFAULT_HOMECAROUSELORIENT,
		.homeCarouselVAlign = CFG_DEFAULT_HOMECAROUSELVALIGN,
		.showFolderNamesAtRoot = CFG_DEFAULT_SHOWFOLDERNAMESATROOT,

		.showClock = CFG_DEFAULT_SHOWCLOCK,
		.clock24h = CFG_DEFAULT_CLOCK24H,
		.showBatteryPercent = CFG_DEFAULT_SHOWBATTERYPERCENT,
		.showSearchHint = CFG_DEFAULT_SHOWSEARCHHINT,
		.showRecentHint = CFG_DEFAULT_SHOWRECENTHINT,
		.showNetplayHint = CFG_DEFAULT_SHOWNETPLAYHINT,
		.showMenuAnimations = CFG_DEFAULT_SHOWMENUANIMATIONS,
		.showMenuTransitions = CFG_DEFAULT_SHOWMENUTRANSITIONS,
		.showRecents = CFG_DEFAULT_SHOWRECENTS,
		.showTools = CFG_DEFAULT_SHOWTOOLS,
		.showHome = CFG_DEFAULT_SHOWHOME,
		.consoleArt = CFG_DEFAULT_CONSOLEART,
		.gameListArt = CFG_DEFAULT_GAMELISTART,
		.buttonHints = CFG_DEFAULT_BUTTONHINTS,
		.extraInfo = CFG_DEFAULT_EXTRAINFO,
		.gridRing = CFG_DEFAULT_GRIDRING,
		.switcherLayout = CFG_DEFAULT_SWITCHERLAYOUT,
		.pageTitle = CFG_DEFAULT_PAGETITLE,
		.showCollections = CFG_DEFAULT_SHOWCOLLECTIONS,
		.showEmulators = CFG_DEFAULT_SHOWEMULATORS,
		.gameSwitcherScaling = CFG_DEFAULT_GAMESWITCHERSCALING,
		.gameSwitcherResumableOnly = CFG_DEFAULT_GAMESWITCHERRESUMABLEONLY,
		.showGames = CFG_DEFAULT_SHOWGAMES,
		.tabsShow = CFG_DEFAULT_TABSSHOW,
		.tabName = CFG_DEFAULT_TABNAME,
		.titlePageName = {CFG_DEFAULT_TITLENAME, CFG_DEFAULT_TITLENAME, CFG_DEFAULT_TITLENAME, CFG_DEFAULT_TITLENAME,
						  CFG_DEFAULT_TITLENAME},
		.titlePageCount = {false, CFG_DEFAULT_TITLECOUNT, CFG_DEFAULT_TABTITLECOUNT, CFG_DEFAULT_TABTITLECOUNT,
						   CFG_DEFAULT_TITLECOUNT},
		.homeStats = CFG_DEFAULT_HOMESTATS,
		.homeGridArt = CFG_DEFAULT_HOMEGRIDART,
		.gameListGridArt = CFG_DEFAULT_GAMELISTGRIDART,
		.homeListArt = CFG_DEFAULT_HOMELISTART,
		.carouselArt = CFG_DEFAULT_CAROUSELART,
		.gameListBackdrop = CFG_DEFAULT_GAMELISTBACKDROP,
		.titleConsole = CFG_DEFAULT_TITLECONSOLE,
		.homeCarouselArt = CFG_DEFAULT_HOMECAROUSELART,
		.homeCarouselBackdrop = CFG_DEFAULT_HOMECAROUSELBACKDROP,
		.homeTitleConsole = CFG_DEFAULT_HOMETITLECONSOLE,
		.homeShelf = {CFG_DEFAULT_HOMESHELF, CFG_DEFAULT_HOMESHELF, CFG_DEFAULT_HOMESHELF},
		.unselectedArt = CFG_DEFAULT_UNSELECTEDART,
		.infoDetails = {CFG_DEFAULT_INFODETAILS, CFG_DEFAULT_INFODETAILS, CFG_DEFAULT_INFODETAILS},
		.infoAch = {CFG_DEFAULT_INFOACH, CFG_DEFAULT_INFOACH, CFG_DEFAULT_INFOACH},
		.infoTime = {CFG_DEFAULT_INFOTIME, CFG_DEFAULT_INFOTIME, CFG_DEFAULT_INFOTIME},
		.aResumes = CFG_DEFAULT_ARESUMES,
		.defaultView = CFG_DEFAULT_VIEW,
		.fn1Tool = CFG_DEFAULT_FN1_TOOL,
		.fn2Tool = CFG_DEFAULT_FN2_TOOL,

		.fnLeds = CFG_DEFAULT_FNLEDS,

		.screenTimeoutSecs = CFG_DEFAULT_SCREENTIMEOUTSECS,
		.suspendTimeoutSecs = CFG_DEFAULT_SUSPENDTIMEOUTSECS,
		.powerOffProtection = CFG_DEFAULT_POWEROFFPROTECTION,

		.haptics = CFG_DEFAULT_HAPTICS,
		.saveFormat = CFG_DEFAULT_SAVEFORMAT,
		.stateFormat = CFG_DEFAULT_STATEFORMAT,
		.useExtractedFileName = CFG_DEFAULT_EXTRACTEDFILENAME,

		.ntp = CFG_DEFAULT_NTP,
		.currentTimezone = CFG_DEFAULT_TIMEZONE,
		.wifi = CFG_DEFAULT_WIFI,
		.wifiDiagnostics = CFG_DEFAULT_WIFI_DIAG,
		.bluetooth = CFG_DEFAULT_BLUETOOTH,
		.bluetoothDiagnostics = CFG_DEFAULT_BLUETOOTH_DIAG,
		.bluetoothSamplerateLimit = CFG_DEFAULT_BLUETOOTH_MAXRATE,
		.audioRateNegotiation = CFG_DEFAULT_AUDIO_RATE_NEGOTIATION,

		.notifyManualSave = CFG_DEFAULT_NOTIFY_MANUAL_SAVE,
		.notifyLoad = CFG_DEFAULT_NOTIFY_LOAD,
		.notifyScreenshot = CFG_DEFAULT_NOTIFY_SCREENSHOT,
		.notifyAdjustments = CFG_DEFAULT_NOTIFY_ADJUSTMENTS,
		.notifyDuration = CFG_DEFAULT_NOTIFY_DURATION,

		.raEnable = CFG_DEFAULT_RA_ENABLE,
		.raUsername = CFG_DEFAULT_RA_USERNAME,
		.raPassword = CFG_DEFAULT_RA_PASSWORD,
		.raHardcoreMode = CFG_DEFAULT_RA_HARDCOREMODE,
		.raToken = CFG_DEFAULT_RA_TOKEN,
		.raAuthenticated = CFG_DEFAULT_RA_AUTHENTICATED,
		.raShowNotifications = CFG_DEFAULT_RA_SHOW_NOTIFICATIONS,
		.raNotificationDuration = CFG_DEFAULT_RA_NOTIFICATION_DURATION,
		.raProgressNotificationDuration = CFG_DEFAULT_RA_PROGRESS_NOTIFICATION_DURATION,
		.raAchievementSortOrder = CFG_DEFAULT_RA_ACHIEVEMENT_SORT_ORDER,

		.keepAwakeUSB = CFG_DEFAULT_KEEP_AWAKE_USB,
		.disableSleep = CFG_DEFAULT_DISABLE_SLEEP,
		.sshOnBoot = CFG_DEFAULT_SSH_ON_BOOT,
		.debugLogging = CFG_DEFAULT_DEBUG_LOGGING,
		.buttonLayout = CFG_DEFAULT_BUTTON_LAYOUT,
		.hintLabels = CFG_DEFAULT_HINT_LABELS,
	};

	*cfg = defaults;
}

void CFG_init(FontLoad_callback_t cb, ColorSet_callback_t ccb) {
	CFG_defaults(&settings);
	settings.onFontChange = cb;
	settings.onColorSet = ccb;
	bool fontLoaded = false;
	cfg_loading = true; // loading must never write the file it is reading

	char settingsPath[MAX_PATH];
	CFG_settingsPath(settingsPath, sizeof(settingsPath));
	FILE* file = fopen(settingsPath, "r");
	if (file == NULL) {
		printf("[CFG] Unable to open settings file, loading defaults\n");
	} else {
		// The Layouts keys that carry over from an old key when the file lacks them (see after the loop).
		bool seenTabsShow = false, seenTabName = false, seenHomeStats = false;
		bool seenTitleName[TITLE_PAGE_COUNT] = {false}, seenTitleCount[TITLE_PAGE_COUNT] = {false};
		bool seenInfoDetails[INFO_PAGE_COUNT] = {false}, seenInfoAch[INFO_PAGE_COUNT] = {false},
			 seenInfoTime[INFO_PAGE_COUNT] = {false};
		// The game lists' layout as stored (a Backdrop is kept as written) and the old Backdrop art, read only for the
		// Carousel's Art type and Backdrop when the file lacks them.
		bool seenGameListStyle = false, seenCarouselArt = false, seenGameListBackdrop = false;
		int storedGameListStyle = CFG_DEFAULT_GAMELISTSTYLE, storedBackdropArt = CAROUSEL_ART_DEFAULT;
		char line[256];
		while (fgets(line, sizeof(line), file)) {
			int temp_value;
			if (sscanf(line, "font=%i", &temp_value) == 1) {
				CFG_setFontId(temp_value);
				fontLoaded = true;
				continue;
			}
			if (strncmp(line, "color", 5) == 0 && line[5] >= '1' && line[5] <= '7' && line[6] == '=') {
				CFG_setColor(line[5] - '0', RGBA_parseHex(line + 7));
				continue;
			}
			if (sscanf(line, "showclock=%i", &temp_value) == 1) {
				CFG_setShowClock((bool)temp_value);
				continue;
			}
			if (sscanf(line, "clock24h=%i", &temp_value) == 1) {
				CFG_setClock24H((bool)temp_value);
				continue;
			}
			if (sscanf(line, "batteryperc=%i", &temp_value) == 1) {
				CFG_setShowBatteryPercent((bool)temp_value);
				continue;
			}
			if (sscanf(line, "searchhint=%i", &temp_value) == 1) {
				CFG_setShowSearchHint((bool)temp_value);
				continue;
			}
			if (sscanf(line, "recenthint=%i", &temp_value) == 1) {
				CFG_setShowRecentHint((bool)temp_value);
				continue;
			}
			if (sscanf(line, "netplayhint=%i", &temp_value) == 1) {
				CFG_setShowNetplayHint((bool)temp_value);
				continue;
			}
			if (sscanf(line, "menuanim=%i", &temp_value) == 1) {
				CFG_setMenuAnimations((bool)temp_value);
				continue;
			}
			if (sscanf(line, "menutransitions=%i", &temp_value) == 1) {
				CFG_setMenuTransitions((bool)temp_value);
				continue;
			}
			if (sscanf(line, "recents=%i", &temp_value) == 1) {
				CFG_setShowRecents((bool)temp_value);
				continue;
			}
			if (sscanf(line, "tools=%i", &temp_value) == 1) {
				CFG_setShowTools((bool)temp_value);
				continue;
			}
			if (sscanf(line, "showhome=%i", &temp_value) == 1) {
				CFG_setShowHome((bool)temp_value);
				continue;
			}
			if (sscanf(line, "menucontrollerart=%i", &temp_value) == 1) {
				CFG_setConsoleArt(temp_value);
				continue;
			}
			if (sscanf(line, "gamelistart=%i", &temp_value) == 1) {
				CFG_setGameListArt(temp_value);
				continue;
			}
			if (sscanf(line, "backdropart=%i", &temp_value) == 1) {
				storedBackdropArt = temp_value;
				continue;
			}
			if (sscanf(line, "carouselArt=%i", &temp_value) == 1) {
				CFG_setCarouselArt(temp_value);
				seenCarouselArt = true;
				continue;
			}
			if (sscanf(line, "gameListBackdrop=%i", &temp_value) == 1) {
				CFG_setGameListBackdrop((bool)temp_value);
				seenGameListBackdrop = true;
				continue;
			}
			if (sscanf(line, "gameListTitleConsole=%i", &temp_value) == 1) {
				CFG_setTitleConsole((bool)temp_value);
				continue;
			}
			if (sscanf(line, "homeCarouselArt=%i", &temp_value) == 1) {
				CFG_setHomeCarouselArt(temp_value);
				continue;
			}
			if (sscanf(line, "homeCarouselBackdrop=%i", &temp_value) == 1) {
				CFG_setHomeCarouselBackdrop((bool)temp_value);
				continue;
			}
			if (sscanf(line, "homeCarouselOrient=%i", &temp_value) == 1) {
				settings.homeCarouselOrient = MenuStyle_storeOrient(temp_value);
				continue;
			}
			if (sscanf(line, "homeCarouselVerticalAlign=%i", &temp_value) == 1) {
				settings.homeCarouselVAlign = MenuStyle_storeVAlign(temp_value);
				continue;
			}
			if (sscanf(line, "homeTitleConsole=%i", &temp_value) == 1) {
				CFG_setHomeTitleConsole((bool)temp_value);
				continue;
			}
			if (sscanf(line, "buttonhints=%i", &temp_value) == 1) {
				CFG_setButtonHints((bool)temp_value);
				continue;
			}
			if (sscanf(line, "pagetitle=%i", &temp_value) == 1) {
				CFG_setPageTitle((bool)temp_value);
				continue;
			}
			if (sscanf(line, "collections=%i", &temp_value) == 1) {
				CFG_setShowCollections((bool)temp_value);
				continue;
			}
			if (sscanf(line, "emulators=%i", &temp_value) == 1) {
				CFG_setShowEmulators((bool)temp_value);
				continue;
			}
			if (sscanf(line, "screentimeout=%i", &temp_value) == 1) {
				CFG_setScreenTimeoutSecs(temp_value);
				continue;
			}
			if (sscanf(line, "showfoldernamesatroot=%i", &temp_value) == 1) {
				CFG_setShowFolderNamesAtRoot((bool)temp_value);
				continue;
			}
			if (sscanf(line, "suspendTimeout=%i", &temp_value) == 1) {
				CFG_setSuspendTimeoutSecs(temp_value);
				continue;
			}
			if (sscanf(line, "powerOffProtection=%i", &temp_value) == 1) {
				CFG_setPowerOffProtection((bool)temp_value);
				continue;
			}
			if (sscanf(line, "switcherscale=%i", &temp_value) == 1) {
				CFG_setGameSwitcherScaling(temp_value);
				continue;
			}
			if (sscanf(line, "switcherresumableonly=%i", &temp_value) == 1) {
				CFG_setGameSwitcherResumableOnly((bool)temp_value);
				continue;
			}
			if (strncmp(line, "fn1Tool=", 8) == 0) {
				char* value = line + 8;
				value[strcspn(value, "\n")] = 0;
				CFG_setFn1Tool(value);
				continue;
			}
			if (strncmp(line, "fn2Tool=", 8) == 0) {
				char* value = line + 8;
				value[strcspn(value, "\n")] = 0;
				CFG_setFn2Tool(value);
				continue;
			}
			if (sscanf(line, "haptics=%i", &temp_value) == 1) {
				CFG_setHaptics((bool)temp_value);
				continue;
			}
			if (sscanf(line, "saveFormat=%i", &temp_value) == 1) {
				CFG_setSaveFormat(temp_value);
				continue;
			}
			if (sscanf(line, "stateFormat=%i", &temp_value) == 1) {
				CFG_setStateFormat(temp_value);
				continue;
			}
			if (sscanf(line, "useExtractedFileName=%i", &temp_value) == 1) {
				CFG_setUseExtractedFileName((bool)temp_value);
				continue;
			}
			// accept the new key and the legacy muteLeds= spelling
			if (sscanf(line, "fnLeds=%i", &temp_value) == 1 || sscanf(line, "muteLeds=%i", &temp_value) == 1) {
				CFG_setFnLEDs(temp_value);
				continue;
			}
			{
				bool matched = false;
				for (int c = 0; c < MENU_CAT_COUNT; c++) {
					char fmt[48];
					snprintf(fmt, sizeof(fmt), "%s=%%i", menu_style_keys[c]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setMenuStyle(c, temp_value);
						matched = true;
						break;
					}
				}
				if (matched)
					continue;
			}
			if (sscanf(line, "gameListStyle=%i", &temp_value) == 1) {
				CFG_setGameListStyle(temp_value);
				seenGameListStyle = true;
				storedGameListStyle = temp_value;
				continue;
			}
			{
				bool matched = false;
				for (int c = 0; c < MENU_CAT_COUNT; c++) {
					char fmt[48];
					snprintf(fmt, sizeof(fmt), "%s=%%i", menu_orient_keys[c]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setMenuOrient(c, temp_value);
						matched = true;
						break;
					}
				}
				if (matched)
					continue;
			}
			if (sscanf(line, "gameListOrient=%i", &temp_value) == 1) {
				CFG_setGameListOrient(temp_value);
				continue;
			}
			if (sscanf(line, "gameListVerticalAlign=%i", &temp_value) == 1) {
				CFG_setGameListVAlign(temp_value);
				continue;
			}
			if (sscanf(line, "homeStyle=%i", &temp_value) == 1) {
				CFG_setHomeStyle(temp_value);
				continue;
			}
			if (sscanf(line, "extraInfo=%i", &temp_value) == 1) {
				CFG_setExtraInfo((bool)temp_value);
				continue;
			}
			if (sscanf(line, "games=%i", &temp_value) == 1) {
				CFG_setShowGames((bool)temp_value);
				continue;
			}
			if (sscanf(line, "tabsShow=%i", &temp_value) == 1) {
				CFG_setTabsShow((bool)temp_value);
				seenTabsShow = true;
				continue;
			}
			if (sscanf(line, "tabName=%i", &temp_value) == 1) {
				CFG_setTabName((bool)temp_value);
				seenTabName = true;
				continue;
			}
			{
				bool matched = false;
				for (int p = 0; p < TITLE_PAGE_COUNT; p++) {
					char fmt[48];
					snprintf(fmt, sizeof(fmt), "%s=%%i", title_page_name_keys[p]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setTitlePageName((TitlePage)p, (bool)temp_value);
						seenTitleName[p] = matched = true;
						break;
					}
					if (title_page_count_keys[p]) {
						snprintf(fmt, sizeof(fmt), "%s=%%i", title_page_count_keys[p]);
						if (sscanf(line, fmt, &temp_value) == 1) {
							CFG_setTitlePageCount((TitlePage)p, (bool)temp_value);
							seenTitleCount[p] = matched = true;
							break;
						}
					}
				}
				if (matched)
					continue;
			}
			if (sscanf(line, "homeStats=%i", &temp_value) == 1) {
				CFG_setHomeStats((bool)temp_value);
				seenHomeStats = true;
				continue;
			}
			if (sscanf(line, "homeGridArt=%i", &temp_value) == 1) {
				CFG_setHomeGridArt(temp_value);
				continue;
			}
			if (sscanf(line, "gameListGridArt=%i", &temp_value) == 1) {
				CFG_setGameListGridArt(temp_value);
				continue;
			}
			if (sscanf(line, "homeListArt=%i", &temp_value) == 1) {
				CFG_setHomeListArt(temp_value);
				continue;
			}
			if (sscanf(line, "unselectedArt=%i", &temp_value) == 1) {
				CFG_setUnselectedArt(temp_value);
				continue;
			}
			{
				bool matched = false;
				for (int i = 0; i < HOME_SHELF_COUNT && !matched; i++) {
					char fmt[48];
					snprintf(fmt, sizeof(fmt), "%s=%%i", home_shelf_keys[i]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setHomeShelf(i, (bool)temp_value);
						matched = true;
					}
				}
				if (matched)
					continue;
			}
			{
				bool matched = false;
				for (int p = 0; p < INFO_PAGE_COUNT; p++) {
					char fmt[48];
					snprintf(fmt, sizeof(fmt), "%s=%%i", info_details_keys[p]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setInfoDetails((InfoPage)p, (bool)temp_value);
						seenInfoDetails[p] = matched = true;
						break;
					}
					snprintf(fmt, sizeof(fmt), "%s=%%i", info_ach_keys[p]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setInfoAch((InfoPage)p, (bool)temp_value);
						seenInfoAch[p] = matched = true;
						break;
					}
					snprintf(fmt, sizeof(fmt), "%s=%%i", info_time_keys[p]);
					if (sscanf(line, fmt, &temp_value) == 1) {
						CFG_setInfoTime((InfoPage)p, (bool)temp_value);
						seenInfoTime[p] = matched = true;
						break;
					}
				}
				if (matched)
					continue;
			}
			if (sscanf(line, "aResumes=%i", &temp_value) == 1) {
				CFG_setAResumes((bool)temp_value);
				continue;
			}
			if (sscanf(line, "gridRing=%i", &temp_value) == 1) {
				CFG_setGridRing((bool)temp_value);
				continue;
			}
			if (sscanf(line, "switcherLayout=%i", &temp_value) == 1) {
				CFG_setSwitcherLayout(temp_value);
				continue;
			}
			if (sscanf(line, "wifi=%i", &temp_value) == 1) {
				CFG_setWifi((bool)temp_value);
				continue;
			}
			if (sscanf(line, "defaultView=%i", &temp_value) == 1) {
				CFG_setDefaultView(temp_value);
				continue;
			}
			if (sscanf(line, "wifiDiagnostics=%i", &temp_value) == 1) {
				CFG_setWifiDiagnostics(temp_value);
				continue;
			}
			if (sscanf(line, "bluetooth=%i", &temp_value) == 1) {
				CFG_setBluetooth(temp_value);
				continue;
			}
			if (sscanf(line, "btDiagnostics=%i", &temp_value) == 1) {
				CFG_setBluetoothDiagnostics(temp_value);
				continue;
			}
			if (sscanf(line, "btMaxRate=%i", &temp_value) == 1) {
				CFG_setBluetoothSamplingrateLimit(temp_value);
				continue;
			}
			if (sscanf(line, "audioRateNegotiation=%i", &temp_value) == 1) {
				CFG_setAudioRateNegotiation((bool)temp_value);
				continue;
			}
			if (sscanf(line, "ntp=%i", &temp_value) == 1) {
				CFG_setNTP((bool)temp_value);
				continue;
			}
			if (sscanf(line, "currentTimezone=%i", &temp_value) == 1) {
				CFG_setCurrentTimezone(temp_value);
				continue;
			}
			if (sscanf(line, "notifyManualSave=%i", &temp_value) == 1) {
				CFG_setNotifyManualSave((bool)temp_value);
				continue;
			}
			if (sscanf(line, "notifyLoad=%i", &temp_value) == 1) {
				CFG_setNotifyLoad((bool)temp_value);
				continue;
			}
			if (sscanf(line, "notifyScreenshot=%i", &temp_value) == 1) {
				CFG_setNotifyScreenshot((bool)temp_value);
				continue;
			}
			if (sscanf(line, "notifyAdjustments=%i", &temp_value) == 1) {
				CFG_setNotifyAdjustments((bool)temp_value);
				continue;
			}
			if (sscanf(line, "notifyDuration=%i", &temp_value) == 1) {
				CFG_setNotifyDuration(temp_value);
				continue;
			}
			if (sscanf(line, "raEnable=%i", &temp_value) == 1) {
				CFG_setRAEnable((bool)temp_value);
				continue;
			}
			if (strncmp(line, "raUsername=", 11) == 0) {
				char* value = line + 11;
				value[strcspn(value, "\n")] = 0;
				CFG_setRAUsername(value);
				continue;
			}
			if (strncmp(line, "raPassword=", 11) == 0) {
				char* value = line + 11;
				value[strcspn(value, "\n")] = 0;
				CFG_setRAPassword(value);
				continue;
			}
			if (sscanf(line, "raHardcoreMode=%i", &temp_value) == 1) {
				CFG_setRAHardcoreMode((bool)temp_value);
				continue;
			}
			if (strncmp(line, "raToken=", 8) == 0) {
				char* value = line + 8;
				value[strcspn(value, "\n")] = 0;
				CFG_setRAToken(value);
				continue;
			}
			if (sscanf(line, "raAuthenticated=%i", &temp_value) == 1) {
				CFG_setRAAuthenticated((bool)temp_value);
				continue;
			}
			if (sscanf(line, "raShowNotifications=%i", &temp_value) == 1) {
				CFG_setRAShowNotifications((bool)temp_value);
				continue;
			}
			if (sscanf(line, "raNotificationDuration=%i", &temp_value) == 1) {
				CFG_setRANotificationDuration(temp_value);
				continue;
			}
			if (sscanf(line, "raProgressNotificationDuration=%i", &temp_value) == 1) {
				CFG_setRAProgressNotificationDuration(temp_value);
				continue;
			}
			if (sscanf(line, "raAchievementSortOrder=%i", &temp_value) == 1) {
				CFG_setRAAchievementSortOrder(temp_value);
				continue;
			}
			if (sscanf(line, "disableSleep=%i", &temp_value) == 1) {
				CFG_setDisableSleep((bool)temp_value);
				continue;
			}
			if (sscanf(line, "sshOnBoot=%i", &temp_value) == 1) {
				CFG_setSSHOnBoot((bool)temp_value);
				continue;
			}
			if (sscanf(line, "debugLogging=%i", &temp_value) == 1) {
				CFG_setDebugLogging((bool)temp_value);
				continue;
			}
			if (sscanf(line, "buttonlayout=%i", &temp_value) == 1) {
				CFG_setButtonLayout(temp_value);
				continue;
			}
			if (sscanf(line, "hintlabels=%i", &temp_value) == 1) {
				CFG_setHintLabels((bool)temp_value);
				continue;
			}
			if (sscanf(line, "keepAwakeUSB=%i", &temp_value) == 1) {
				CFG_setKeepAwakeUSB((bool)temp_value);
				continue;
			}
		}
		fclose(file);

		// Carry-over: a file without the per-page Layouts keys takes each from the single switch that covered it (a
		// missing switch reads on). Once a per-page key is written it wins, and the switch no longer touches it.
		// extraInfo and pagetitle keep their own meaning.
		for (int p = 0; p < INFO_PAGE_COUNT; p++) {
			if (!seenInfoDetails[p])
				settings.infoDetails[p] = settings.extraInfo;
			if (!seenInfoAch[p])
				settings.infoAch[p] = settings.extraInfo;
			if (!seenInfoTime[p])
				settings.infoTime[p] = settings.extraInfo;
		}
		if (!seenTabName)
			settings.tabName = settings.pageTitle;
		for (int p = TITLE_PAGE_GAMES; p < TITLE_PAGE_COUNT; p++) {
			if (!seenTitleName[p])
				settings.titlePageName[p] = settings.pageTitle;
			if (title_page_count_keys[p] && !seenTitleCount[p] &&
				(p == TITLE_PAGE_CONSOLES || p == TITLE_PAGE_COLLECTIONS))
				settings.titlePageCount[p] = settings.pageTitle;
		}
		if (!seenHomeStats)
			settings.homeStats = settings.pageTitle;
		if (!seenTabsShow) // the bottom bar switch hid the tab row too
			settings.tabsShow = settings.buttonHints;
		// One Carousel with an Art type and a Backdrop: until they are written, a stored Backdrop or Carousel keeps the
		// look it had (the stored layout is left as it is).
		if (!seenCarouselArt)
			settings.carouselArt = MenuStyle_carouselArtFor(seenGameListStyle, storedGameListStyle, storedBackdropArt);
		if (!seenGameListBackdrop)
			settings.gameListBackdrop = MenuStyle_backdropFor(seenGameListStyle, storedGameListStyle);
	}

	// load gfx related stuff until we drop the indirection
	CFG_setColor(1, CFG_getColor(1));
	CFG_setColor(2, CFG_getColor(2));
	CFG_setColor(3, CFG_getColor(3));
	CFG_setColor(4, CFG_getColor(4));
	CFG_setColor(5, CFG_getColor(5));
	CFG_setColor(6, CFG_getColor(6));
	CFG_setColor(7, CFG_getColor(7));
	// avoid reloading the font if not neccessary
	if (!fontLoaded)
		CFG_setFontId(CFG_getFontId());

	cfg_loading = false;
	// One merge-aware sync now that loading is done: materializes the file on
	// fresh installs and appends newly-added keys (the OSD toggle scripts sed
	// wifi=/bluetooth= lines and need them present). A file that is already
	// complete and current is left untouched.
	CFG_sync();
}

int CFG_getFontId(void) {
	return settings.font;
}

void CFG_setFontId(int id) {
	// Font selection was removed from Settings: the UI always uses the
	// MiSans-based font (font1.ttf). Any stored/passed id is ignored so old
	// configs that selected font2 still resolve to MiSans.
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
		THEME_COLOR1_255 = settings.color1_255;
		break;
	case 2:
		settings.color2_255 = color;
		THEME_COLOR2_255 = settings.color2_255;
		break;
	case 3:
		settings.color3_255 = color;
		THEME_COLOR3_255 = settings.color3_255;
		break;
	case 4:
		settings.color4_255 = color;
		THEME_COLOR4_255 = settings.color4_255;
		break;
	case 5:
		settings.color5_255 = color;
		THEME_COLOR5_255 = settings.color5_255;
		break;
	case 6:
		settings.color6_255 = color;
		THEME_COLOR6_255 = settings.color6_255;
		break;
	case 7:
		settings.color7_255 = color;
		THEME_COLOR7_255 = settings.color7_255;
		break;
	default:
		break;
	}

	if (settings.onColorSet)
		settings.onColorSet();
}

bool CFG_getShowFolderNamesAtRoot(void) {
	return settings.showFolderNamesAtRoot;
}

void CFG_setShowFolderNamesAtRoot(bool show) {
	settings.showFolderNamesAtRoot = show;
	CFG_sync();
}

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

bool CFG_getPowerOffProtection(void) {
	return settings.powerOffProtection;
}

void CFG_setPowerOffProtection(bool enable) {
	settings.powerOffProtection = enable;
	CFG_sync();
}

bool CFG_getShowClock(void) {
	return settings.showClock;
}

void CFG_setShowClock(bool show) {
	settings.showClock = show;
	CFG_sync();
}

bool CFG_getClock24H(void) {
	return settings.clock24h;
}

void CFG_setClock24H(bool is24) {
	settings.clock24h = is24;
	CFG_sync();
}

bool CFG_getShowBatteryPercent(void) {
	return settings.showBatteryPercent;
}

void CFG_setShowBatteryPercent(bool show) {
	settings.showBatteryPercent = show;
	CFG_sync();
}

bool CFG_getShowSearchHint(void) {
	return settings.showSearchHint;
}

void CFG_setShowSearchHint(bool show) {
	settings.showSearchHint = show;
	CFG_sync();
}

bool CFG_getShowRecentHint(void) {
	return settings.showRecentHint;
}

void CFG_setShowRecentHint(bool show) {
	settings.showRecentHint = show;
	CFG_sync();
}

bool CFG_getShowNetplayHint(void) {
	return settings.showNetplayHint;
}

void CFG_setShowNetplayHint(bool show) {
	settings.showNetplayHint = show;
	CFG_sync();
}

bool CFG_getMenuAnimations(void) {
	return settings.showMenuAnimations;
}

void CFG_setMenuAnimations(bool show) {
	settings.showMenuAnimations = show;
	CFG_sync();
}

bool CFG_getMenuTransitions(void) {
	return settings.showMenuTransitions;
}

void CFG_setMenuTransitions(bool show) {
	settings.showMenuTransitions = show;
	CFG_sync();
}

bool CFG_getShowRecents(void) {
	return settings.showRecents;
}

void CFG_setShowRecents(bool show) {
	settings.showRecents = show;
	CFG_sync();
}

bool CFG_getShowTools(void) {
	return settings.showTools;
}

void CFG_setShowTools(bool show) {
	settings.showTools = show;
	CFG_sync();
}

bool CFG_getShowHome(void) {
	return settings.showHome;
}

void CFG_setShowHome(bool show) {
	settings.showHome = show;
	CFG_sync();
}

int CFG_getConsoleArt(void) {
	return settings.consoleArt;
}

void CFG_setConsoleArt(int art) {
	// out of range → the default (Controller); 0/1 keep the old Hide/Show meaning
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
	// out of range → the default, like the other game list keys (menustyle_model.h)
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

bool CFG_getGameListBackdrop(void) {
	return settings.gameListBackdrop;
}

void CFG_setGameListBackdrop(bool on) {
	settings.gameListBackdrop = on;
	CFG_sync();
}

bool CFG_getTitleConsole(void) {
	return settings.titleConsole;
}

void CFG_setTitleConsole(bool show) {
	settings.titleConsole = show;
	CFG_sync();
}

int CFG_getHomeCarouselArt(void) {
	return MenuStyle_storeCarouselArt(settings.homeCarouselArt);
}

void CFG_setHomeCarouselArt(int art) {
	settings.homeCarouselArt = MenuStyle_storeCarouselArt(art);
	CFG_sync();
}

bool CFG_getHomeCarouselBackdrop(void) {
	return settings.homeCarouselBackdrop;
}

void CFG_setHomeCarouselBackdrop(bool on) {
	settings.homeCarouselBackdrop = on;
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

bool CFG_getHomeTitleConsole(void) {
	return settings.homeTitleConsole;
}

void CFG_setHomeTitleConsole(bool show) {
	settings.homeTitleConsole = show;
	CFG_sync();
}

bool CFG_getButtonHints(void) {
	return settings.buttonHints;
}

void CFG_setButtonHints(bool show) {
	settings.buttonHints = show;
	CFG_sync();
}

bool CFG_getExtraInfo(void) {
	return settings.extraInfo;
}

void CFG_setExtraInfo(bool show) {
	settings.extraInfo = show;
	CFG_sync();
}

bool CFG_getShowGames(void) {
	return settings.showGames;
}

void CFG_setShowGames(bool show) {
	settings.showGames = show;
	CFG_sync();
}

bool CFG_getTabsShow(void) {
	return settings.tabsShow;
}

void CFG_setTabsShow(bool show) {
	settings.tabsShow = show;
	CFG_sync();
}

bool CFG_getTabName(void) {
	return settings.tabName;
}

void CFG_setTabName(bool show) {
	settings.tabName = show;
	CFG_sync();
}

bool CFG_getTitlePageName(TitlePage page) {
	return (page >= 0 && page < TITLE_PAGE_COUNT) ? settings.titlePageName[page] : CFG_DEFAULT_TITLENAME;
}

void CFG_setTitlePageName(TitlePage page, bool show) {
	if (page < 0 || page >= TITLE_PAGE_COUNT)
		return;
	settings.titlePageName[page] = show;
	CFG_sync();
}

bool CFG_getTitlePageCount(TitlePage page) {
	if (page <= TITLE_PAGE_HOME || page >= TITLE_PAGE_COUNT)
		return false;
	return settings.titlePageCount[page];
}

void CFG_setTitlePageCount(TitlePage page, bool show) {
	if (page <= TITLE_PAGE_HOME || page >= TITLE_PAGE_COUNT)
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

bool CFG_getHomeStats(void) {
	return settings.homeStats;
}

void CFG_setHomeStats(bool show) {
	settings.homeStats = show;
	CFG_sync();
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

bool CFG_getAResumes(void) {
	return settings.aResumes;
}

void CFG_setAResumes(bool on) {
	settings.aResumes = on;
	CFG_sync();
}

bool CFG_getGridRing(void) {
	return settings.gridRing;
}

void CFG_setGridRing(bool show) {
	settings.gridRing = show;
	CFG_sync();
}

int CFG_getSwitcherLayout(void) {
	return settings.switcherLayout == SWITCHER_LAYOUT_LIST ? SWITCHER_LAYOUT_LIST : SWITCHER_LAYOUT_FULL;
}

void CFG_setSwitcherLayout(int layout) {
	settings.switcherLayout = layout == SWITCHER_LAYOUT_LIST ? SWITCHER_LAYOUT_LIST : SWITCHER_LAYOUT_FULL;
	CFG_sync();
}

bool CFG_getPageTitle(void) {
	return settings.pageTitle;
}

void CFG_setPageTitle(bool show) {
	settings.pageTitle = show;
	CFG_sync();
}

bool CFG_getShowCollections(void) {
	return settings.showCollections;
}

void CFG_setShowCollections(bool show) {
	settings.showCollections = show;
	CFG_sync();
}

bool CFG_getShowEmulators(void) {
	return settings.showEmulators;
}

void CFG_setShowEmulators(bool show) {
	settings.showEmulators = show;
	CFG_sync();
}

int CFG_getGameSwitcherScaling(void) {
	return settings.gameSwitcherScaling;
}

void CFG_setGameSwitcherScaling(int enumValue) {
	settings.gameSwitcherScaling = clamp(enumValue, 0, GFX_SCALE_NUM_OPTIONS);
	CFG_sync();
}

bool CFG_getGameSwitcherResumableOnly(void) {
	return settings.gameSwitcherResumableOnly;
}

void CFG_setGameSwitcherResumableOnly(bool resumableOnly) {
	settings.gameSwitcherResumableOnly = resumableOnly;
	CFG_sync();
}

const char* CFG_getFn1Tool(void) {
	return settings.fn1Tool;
}

void CFG_setFn1Tool(const char* path) {
	if (path) {
		strncpy(settings.fn1Tool, path, sizeof(settings.fn1Tool) - 1);
		settings.fn1Tool[sizeof(settings.fn1Tool) - 1] = '\0';
	} else {
		settings.fn1Tool[0] = '\0';
	}
	CFG_sync();
}

const char* CFG_getFn2Tool(void) {
	return settings.fn2Tool;
}

void CFG_setFn2Tool(const char* path) {
	if (path) {
		strncpy(settings.fn2Tool, path, sizeof(settings.fn2Tool) - 1);
		settings.fn2Tool[sizeof(settings.fn2Tool) - 1] = '\0';
	} else {
		settings.fn2Tool[0] = '\0';
	}
	CFG_sync();
}

bool CFG_getHaptics(void) {
	return settings.haptics;
}

void CFG_setHaptics(bool enable) {
	settings.haptics = enable;
	CFG_sync();
}

int CFG_getSaveFormat(void) {
	return settings.saveFormat;
}

void CFG_setSaveFormat(int f) {
	settings.saveFormat = f;
	CFG_sync();
}

int CFG_getStateFormat(void) {
	return settings.stateFormat;
}

void CFG_setStateFormat(int f) {
	settings.stateFormat = f;
	CFG_sync();
}

bool CFG_getUseExtractedFileName(void) {
	return settings.useExtractedFileName;
}

void CFG_setUseExtractedFileName(bool use) {
	settings.useExtractedFileName = use;
	CFG_sync();
}

bool CFG_getFnLEDs(void) {
	return settings.fnLeds;
}

void CFG_setFnLEDs(bool on) {
	settings.fnLeds = on;
	CFG_sync();
}

// The mapping lives in menustyle_model.h (host-tested): the setters store the value (out of range → the
// default; a main-menu Backdrop is kept as written), the getters map it (main-menu Backdrop → Carousel).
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

// Orientation: stored independently of the style (MenuStyle_storeOrient: out of range → Horizontal); the
// effective getters read Horizontal for List and Grid (menustyle_model.h, host-tested).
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
	CFG_setGameListOrient(orient);
	if (orient == MENU_ORIENT_VERTICAL)
		CFG_setGameListVAlign(valign);
}

int CFG_getHomeStyle(void) {
	return MenuStyle_storeHome(settings.homeStyle);
}

void CFG_setHomeStyle(int style) {
	settings.homeStyle = MenuStyle_storeHome(style);
	CFG_sync();
}

int CFG_getMenuOrientEffective(int category) {
	if (category != MENU_CAT_CONSOLES) // Collections and Tools never stand on end, whatever is stored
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

int CFG_getDefaultView(void) {
	return settings.defaultView;
}

void CFG_setDefaultView(int view) {
	// configs written before the quick menu was removed may still carry its
	// screen id (or any other stale value) — only real views are accepted
	if (view != SCREEN_GAMELIST && view != SCREEN_GAMESWITCHER)
		view = SCREEN_GAMELIST;
	settings.defaultView = view;
	CFG_sync();
}

bool CFG_getWifiDiagnostics(void) {
	return settings.wifiDiagnostics;
}

void CFG_setWifiDiagnostics(bool on) {
	settings.wifiDiagnostics = on;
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

bool CFG_getBluetoothDiagnostics(void) {
	return settings.bluetoothDiagnostics;
}

void CFG_setBluetoothDiagnostics(bool on) {
	settings.bluetoothDiagnostics = on;
	CFG_sync();
}

int CFG_getBluetoothSamplingrateLimit(void) {
	return settings.bluetoothSamplerateLimit;
}

void CFG_setBluetoothSamplingrateLimit(int value) {
	settings.bluetoothSamplerateLimit = value;
	CFG_sync();
}

bool CFG_getAudioRateNegotiation(void) {
	return settings.audioRateNegotiation;
}

void CFG_setAudioRateNegotiation(bool on) {
	settings.audioRateNegotiation = on;
	CFG_sync();
}

bool CFG_getNTP(void) {
	return settings.ntp;
}

void CFG_setNTP(bool on) {
	settings.ntp = on;
	CFG_sync();
}

int CFG_getCurrentTimezone(void) {
	return settings.currentTimezone;
}

void CFG_setCurrentTimezone(int index) {
	settings.currentTimezone = index;
	CFG_sync();
}

bool CFG_getNotifyManualSave(void) {
	return settings.notifyManualSave;
}

void CFG_setNotifyManualSave(bool enable) {
	settings.notifyManualSave = enable;
	CFG_sync();
}

bool CFG_getNotifyLoad(void) {
	return settings.notifyLoad;
}

void CFG_setNotifyLoad(bool enable) {
	settings.notifyLoad = enable;
	CFG_sync();
}

bool CFG_getNotifyScreenshot(void) {
	return settings.notifyScreenshot;
}

void CFG_setNotifyScreenshot(bool enable) {
	settings.notifyScreenshot = enable;
	CFG_sync();
}

bool CFG_getNotifyAdjustments(void) {
	return settings.notifyAdjustments;
}

void CFG_setNotifyAdjustments(bool enable) {
	settings.notifyAdjustments = enable;
	CFG_sync();
}

int CFG_getNotifyDuration(void) {
	return settings.notifyDuration;
}

void CFG_setNotifyDuration(int seconds) {
	settings.notifyDuration = clamp(seconds, 1, 3);
	CFG_sync();
}

bool CFG_getRAEnable(void) {
	return settings.raEnable;
}

void CFG_setRAEnable(bool enable) {
	settings.raEnable = enable;
	CFG_sync();
}

const char* CFG_getRAUsername(void) {
	return settings.raUsername;
}

void CFG_setRAUsername(const char* username) {
	if (username) {
		strncpy(settings.raUsername, username, sizeof(settings.raUsername) - 1);
		settings.raUsername[sizeof(settings.raUsername) - 1] = '\0';
	} else {
		settings.raUsername[0] = '\0';
	}
	CFG_sync();
}

const char* CFG_getRAPassword(void) {
	return settings.raPassword;
}

void CFG_setRAPassword(const char* password) {
	if (password) {
		strncpy(settings.raPassword, password, sizeof(settings.raPassword) - 1);
		settings.raPassword[sizeof(settings.raPassword) - 1] = '\0';
	} else {
		settings.raPassword[0] = '\0';
	}
	CFG_sync();
}

bool CFG_getRAHardcoreMode(void) {
	return settings.raHardcoreMode;
}

void CFG_setRAHardcoreMode(bool enable) {
	settings.raHardcoreMode = enable;
	CFG_sync();
}

const char* CFG_getRAToken(void) {
	return settings.raToken;
}

void CFG_setRAToken(const char* token) {
	if (token) {
		strncpy(settings.raToken, token, sizeof(settings.raToken) - 1);
		settings.raToken[sizeof(settings.raToken) - 1] = '\0';
	} else {
		settings.raToken[0] = '\0';
	}
	CFG_sync();
}

bool CFG_getRAAuthenticated(void) {
	return settings.raAuthenticated;
}

void CFG_setRAAuthenticated(bool authenticated) {
	settings.raAuthenticated = authenticated;
	CFG_sync();
}

bool CFG_getRAShowNotifications(void) {
	return settings.raShowNotifications;
}

void CFG_setRAShowNotifications(bool show) {
	settings.raShowNotifications = show;
	CFG_sync();
}

int CFG_getRANotificationDuration(void) {
	return settings.raNotificationDuration;
}

void CFG_setRANotificationDuration(int seconds) {
	settings.raNotificationDuration = clamp(seconds, 1, 5);
	CFG_sync();
}

int CFG_getRAProgressNotificationDuration(void) {
	return settings.raProgressNotificationDuration;
}

void CFG_setRAProgressNotificationDuration(int seconds) {
	settings.raProgressNotificationDuration = clamp(seconds, 0, 5);
	CFG_sync();
}

int CFG_getRAAchievementSortOrder(void) {
	return settings.raAchievementSortOrder;
}

void CFG_setRAAchievementSortOrder(int sortOrder) {
	settings.raAchievementSortOrder = clamp(sortOrder, 0, RA_SORT_COUNT - 1);
	CFG_sync();
}

bool CFG_getKeepAwakeUSB(void) {
	return settings.keepAwakeUSB;
}

void CFG_setKeepAwakeUSB(bool enable) {
	settings.keepAwakeUSB = enable;
	CFG_sync();
}

bool CFG_getDisableSleep(void) {
	return settings.disableSleep;
}

void CFG_setDisableSleep(bool disable) {
	settings.disableSleep = disable;
	CFG_sync();
}

bool CFG_getSSHOnBoot(void) {
	return settings.sshOnBoot;
}

void CFG_setSSHOnBoot(bool enable) {
	settings.sshOnBoot = enable;
	CFG_sync();
}

bool CFG_getDebugLogging(void) {
	return settings.debugLogging;
}

void CFG_setDebugLogging(bool enable) {
	settings.debugLogging = enable;
	CFG_sync();
}

int CFG_getButtonLayout(void) {
	return settings.buttonLayout;
}

void CFG_setButtonLayout(int layout) {
	settings.buttonLayout = (layout == BUTTON_LAYOUT_XBOX) ? BUTTON_LAYOUT_XBOX : BUTTON_LAYOUT_NINTENDO;
	CFG_sync();
}

bool CFG_getHintLabels(void) {
	return settings.hintLabels;
}

void CFG_setHintLabels(bool physical) {
	settings.hintLabels = physical;
	CFG_sync();
}

void CFG_get(const char* key, char* value) {
	for (int c = 0; c < MENU_CAT_COUNT; c++) {
		if (strcmp(key, menu_style_keys[c]) == 0) {
			sprintf(value, "%i", CFG_getMenuStyle(c));
			return;
		}
		if (strcmp(key, menu_orient_keys[c]) == 0) {
			sprintf(value, "%i", CFG_getMenuOrient(c));
			return;
		}
	}
	for (int p = 0; p < INFO_PAGE_COUNT; p++) {
		if (strcmp(key, info_details_keys[p]) == 0) {
			sprintf(value, "%i", CFG_getInfoDetails((InfoPage)p));
			return;
		}
		if (strcmp(key, info_ach_keys[p]) == 0) {
			sprintf(value, "%i", CFG_getInfoAch((InfoPage)p));
			return;
		}
		if (strcmp(key, info_time_keys[p]) == 0) {
			sprintf(value, "%i", CFG_getInfoTime((InfoPage)p));
			return;
		}
	}

	if (strcmp(key, "font") == 0) {
		sprintf(value, "%i", CFG_getFontId());
	} else if (strcmp(key, "color1") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(1));
	} else if (strcmp(key, "color2") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(2));
	} else if (strcmp(key, "color3") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(3));
	} else if (strcmp(key, "color4") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(4));
	} else if (strcmp(key, "color5") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(5));
	} else if (strcmp(key, "color6") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(6));
	} else if (strcmp(key, "color7") == 0) {
		sprintf(value, "\"0x%08X\"", CFG_getColor(7));
	} else if (strcmp(key, "showclock") == 0) {
		sprintf(value, "%i", CFG_getShowClock());
	} else if (strcmp(key, "clock24h") == 0) {
		sprintf(value, "%i", CFG_getClock24H());
	} else if (strcmp(key, "batteryperc") == 0) {
		sprintf(value, "%i", CFG_getShowBatteryPercent());
	} else if (strcmp(key, "searchhint") == 0) {
		sprintf(value, "%i", CFG_getShowSearchHint());
	} else if (strcmp(key, "recenthint") == 0) {
		sprintf(value, "%i", CFG_getShowRecentHint());
	} else if (strcmp(key, "netplayhint") == 0) {
		sprintf(value, "%i", CFG_getShowNetplayHint());
	} else if (strcmp(key, "menuanim") == 0) {
		sprintf(value, "%i", CFG_getMenuAnimations());
	} else if (strcmp(key, "menutransitions") == 0) {
		sprintf(value, "%i", CFG_getMenuTransitions());
	} else if (strcmp(key, "recents") == 0) {
		sprintf(value, "%i", CFG_getShowRecents());
	} else if (strcmp(key, "tools") == 0) {
		sprintf(value, "%i", CFG_getShowTools());
	} else if (strcmp(key, "showhome") == 0) {
		sprintf(value, "%i", CFG_getShowHome());
	} else if (strcmp(key, "menucontrollerart") == 0) {
		sprintf(value, "%i", CFG_getConsoleArt());
	} else if (strcmp(key, "gamelistart") == 0) {
		sprintf(value, "%i", CFG_getGameListArt());
	} else if (strcmp(key, "carouselArt") == 0) {
		sprintf(value, "%i", CFG_getCarouselArt());
	} else if (strcmp(key, "gameListBackdrop") == 0) {
		sprintf(value, "%i", CFG_getGameListBackdrop());
	} else if (strcmp(key, "gameListTitleConsole") == 0) {
		sprintf(value, "%i", CFG_getTitleConsole());
	} else if (strcmp(key, "homeCarouselArt") == 0) {
		sprintf(value, "%i", CFG_getHomeCarouselArt());
	} else if (strcmp(key, "homeCarouselBackdrop") == 0) {
		sprintf(value, "%i", CFG_getHomeCarouselBackdrop());
	} else if (strcmp(key, "homeCarouselOrient") == 0) {
		sprintf(value, "%i", MenuStyle_storeOrient(settings.homeCarouselOrient));
	} else if (strcmp(key, "homeCarouselVerticalAlign") == 0) {
		sprintf(value, "%i", MenuStyle_storeVAlign(settings.homeCarouselVAlign));
	} else if (strcmp(key, "homeTitleConsole") == 0) {
		sprintf(value, "%i", CFG_getHomeTitleConsole());
	} else if (strcmp(key, "buttonhints") == 0) {
		sprintf(value, "%i", CFG_getButtonHints());
	} else if (strcmp(key, "pagetitle") == 0) {
		sprintf(value, "%i", CFG_getPageTitle());
	} else if (strcmp(key, "collections") == 0) {
		sprintf(value, "%i", CFG_getShowCollections());
	} else if (strcmp(key, "emulators") == 0) {
		sprintf(value, "%i", CFG_getShowEmulators());
	} else if (strcmp(key, "showfoldernamesatroot") == 0) {
		sprintf(value, "%i", CFG_getShowFolderNamesAtRoot());
	} else if (strcmp(key, "screentimeout") == 0) {
		sprintf(value, "%i", CFG_getScreenTimeoutSecs());
	} else if (strcmp(key, "suspendTimeout") == 0) {
		sprintf(value, "%i", CFG_getSuspendTimeoutSecs());
	} else if (strcmp(key, "powerOffProtection") == 0) {
		sprintf(value, "%i", CFG_getPowerOffProtection());
	} else if (strcmp(key, "switcherscale") == 0) {
		sprintf(value, "%i", CFG_getGameSwitcherScaling());
	} else if (strcmp(key, "switcherresumableonly") == 0) {
		sprintf(value, "%i", CFG_getGameSwitcherResumableOnly());
	} else if (strcmp(key, "saveFormat") == 0) {
		sprintf(value, "%i", CFG_getSaveFormat());
	} else if (strcmp(key, "stateFormat") == 0) {
		sprintf(value, "%i", CFG_getStateFormat());
	} else if (strcmp(key, "useExtractedFileName") == 0) {
		sprintf(value, "%i", CFG_getUseExtractedFileName());
	} else if (strcmp(key, "fnLeds") == 0 || strcmp(key, "muteLeds") == 0) {
		sprintf(value, "%i", CFG_getFnLEDs());
	} else if (strcmp(key, "gameListStyle") == 0) {
		sprintf(value, "%i", CFG_getGameListStyle());
	} else if (strcmp(key, "gameListOrient") == 0) {
		sprintf(value, "%i", CFG_getGameListOrient());
	} else if (strcmp(key, "gameListVerticalAlign") == 0) {
		sprintf(value, "%i", CFG_getGameListVAlign());
	} else if (strcmp(key, "homeStyle") == 0) {
		sprintf(value, "%i", CFG_getHomeStyle());
	} else if (strcmp(key, "extraInfo") == 0) {
		sprintf(value, "%i", CFG_getExtraInfo());
	} else if (strcmp(key, "games") == 0) {
		sprintf(value, "%i", CFG_getShowGames());
	} else if (strcmp(key, "tabsShow") == 0) {
		sprintf(value, "%i", CFG_getTabsShow());
	} else if (strcmp(key, "tabName") == 0) {
		sprintf(value, "%i", CFG_getTabName());
	} else if (strcmp(key, "homeTitleName") == 0) {
		sprintf(value, "%i", CFG_getTitlePageName(TITLE_PAGE_HOME));
	} else if (strcmp(key, "titleName") == 0) {
		sprintf(value, "%i", CFG_getTitleName());
	} else if (strcmp(key, "titleCount") == 0) {
		sprintf(value, "%i", CFG_getTitleCount());
	} else if (strcmp(key, "consolesTitleName") == 0) {
		sprintf(value, "%i", CFG_getTitlePageName(TITLE_PAGE_CONSOLES));
	} else if (strcmp(key, "consolesTitleCount") == 0) {
		sprintf(value, "%i", CFG_getTitlePageCount(TITLE_PAGE_CONSOLES));
	} else if (strcmp(key, "collectionsTitleName") == 0) {
		sprintf(value, "%i", CFG_getTitlePageName(TITLE_PAGE_COLLECTIONS));
	} else if (strcmp(key, "collectionsTitleCount") == 0) {
		sprintf(value, "%i", CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS));
	} else if (strcmp(key, "toolsTitleName") == 0) {
		sprintf(value, "%i", CFG_getTitlePageName(TITLE_PAGE_TOOLS));
	} else if (strcmp(key, "toolsTitleCount") == 0) {
		sprintf(value, "%i", CFG_getTitlePageCount(TITLE_PAGE_TOOLS));
	} else if (strcmp(key, "homeStats") == 0) {
		sprintf(value, "%i", CFG_getHomeStats());
	} else if (strcmp(key, "homeGridArt") == 0) {
		sprintf(value, "%i", CFG_getHomeGridArt());
	} else if (strcmp(key, "gameListGridArt") == 0) {
		sprintf(value, "%i", CFG_getGameListGridArt());
	} else if (strcmp(key, "homeListArt") == 0) {
		sprintf(value, "%i", CFG_getHomeListArt());
	} else if (strcmp(key, "homeShelfMostPlayed") == 0) {
		sprintf(value, "%i", CFG_getHomeShelf(HOME_SHELF_MOST_PLAYED));
	} else if (strcmp(key, "homeShelfNotStarted") == 0) {
		sprintf(value, "%i", CFG_getHomeShelf(HOME_SHELF_NOT_STARTED));
	} else if (strcmp(key, "homeShelfPickUp") == 0) {
		sprintf(value, "%i", CFG_getHomeShelf(HOME_SHELF_PICK_UP));
	} else if (strcmp(key, "unselectedArt") == 0) {
		sprintf(value, "%i", CFG_getUnselectedArt());
	} else if (strcmp(key, "aResumes") == 0) {
		sprintf(value, "%i", CFG_getAResumes());
	} else if (strcmp(key, "gridRing") == 0) {
		sprintf(value, "%i", CFG_getGridRing());
	} else if (strcmp(key, "switcherLayout") == 0) {
		sprintf(value, "%i", CFG_getSwitcherLayout());
	} else if (strcmp(key, "wifi") == 0) {
		sprintf(value, "%i", (int)(CFG_getWifi()));
	} else if (strcmp(key, "defaultView") == 0) {
		sprintf(value, "%i", (int)(CFG_getDefaultView()));
	} else if (strcmp(key, "wifiDiagnostics") == 0) {
		sprintf(value, "%i", (int)(CFG_getWifiDiagnostics()));
	} else if (strcmp(key, "bluetooth") == 0) {
		sprintf(value, "%i", (int)(CFG_getBluetooth()));
	} else if (strcmp(key, "btDiagnostics") == 0) {
		sprintf(value, "%i", (int)(CFG_getBluetoothDiagnostics()));
	} else if (strcmp(key, "btMaxRate") == 0) {
		sprintf(value, "%i", CFG_getBluetoothSamplingrateLimit());
	} else if (strcmp(key, "audioRateNegotiation") == 0) {
		sprintf(value, "%i", (int)(CFG_getAudioRateNegotiation()));
	} else if (strcmp(key, "ntp") == 0) {
		sprintf(value, "%i", (int)(CFG_getNTP()));
	} else if (strcmp(key, "currentTimezone") == 0) {
		sprintf(value, "%i", CFG_getCurrentTimezone());
	} else if (strcmp(key, "keepAwakeUSB") == 0) {
		sprintf(value, "%i", (int)(CFG_getKeepAwakeUSB()));
	} else if (strcmp(key, "disableSleep") == 0) {
		sprintf(value, "%i", (int)(CFG_getDisableSleep()));
	} else if (strcmp(key, "sshOnBoot") == 0) {
		sprintf(value, "%i", (int)(CFG_getSSHOnBoot()));
	} else if (strcmp(key, "debugLogging") == 0) {
		sprintf(value, "%i", (int)(CFG_getDebugLogging()));
	} else if (strcmp(key, "buttonlayout") == 0) {
		sprintf(value, "%i", CFG_getButtonLayout());
	} else if (strcmp(key, "hintlabels") == 0) {
		sprintf(value, "%i", (int)(CFG_getHintLabels()));
	}

	// meta, not a real setting
	else if (strcmp(key, "fontpath") == 0) {
		sprintf(value, "\"%s/font1.ttf\"", RES_PATH);
	}

	else {
		value[0] = '\0';
	}
}

// Render the canonical serialization of every known setting into buf.
// Returns the length, or -1 if it did not fit.
static int CFG_serialize(char* buf, size_t cap) {
	size_t off = 0;
#define EMIT(...)                                            \
	do {                                                     \
		int n = snprintf(buf + off, cap - off, __VA_ARGS__); \
		if (n < 0 || (size_t)n >= cap - off)                 \
			return -1;                                       \
		off += (size_t)n;                                    \
	} while (0)
	EMIT("font=%i\n", settings.font);
	EMIT("color1=0x%08X\n", settings.color1_255);
	EMIT("color2=0x%08X\n", settings.color2_255);
	EMIT("color3=0x%08X\n", settings.color3_255);
	EMIT("color4=0x%08X\n", settings.color4_255);
	EMIT("color5=0x%08X\n", settings.color5_255);
	EMIT("color6=0x%08X\n", settings.color6_255);
	EMIT("color7=0x%08X\n", settings.color7_255);
	EMIT("showclock=%i\n", settings.showClock);
	EMIT("clock24h=%i\n", settings.clock24h);
	EMIT("batteryperc=%i\n", settings.showBatteryPercent);
	EMIT("searchhint=%i\n", settings.showSearchHint);
	EMIT("recenthint=%i\n", settings.showRecentHint);
	EMIT("netplayhint=%i\n", settings.showNetplayHint);
	EMIT("menuanim=%i\n", settings.showMenuAnimations);
	EMIT("menutransitions=%i\n", settings.showMenuTransitions);
	EMIT("recents=%i\n", settings.showRecents);
	EMIT("tools=%i\n", settings.showTools);
	EMIT("showhome=%i\n", settings.showHome);
	EMIT("menucontrollerart=%i\n", settings.consoleArt);
	EMIT("gamelistart=%i\n", settings.gameListArt);
	EMIT("carouselArt=%i\n", settings.carouselArt);
	EMIT("gameListBackdrop=%i\n", settings.gameListBackdrop);
	EMIT("gameListTitleConsole=%i\n", settings.titleConsole);
	EMIT("homeCarouselArt=%i\n", settings.homeCarouselArt);
	EMIT("homeCarouselBackdrop=%i\n", settings.homeCarouselBackdrop);
	EMIT("homeCarouselOrient=%i\n", settings.homeCarouselOrient);
	EMIT("homeCarouselVerticalAlign=%i\n", settings.homeCarouselVAlign);
	EMIT("homeTitleConsole=%i\n", settings.homeTitleConsole);
	EMIT("buttonhints=%i\n", settings.buttonHints);
	EMIT("pagetitle=%i\n", settings.pageTitle);
	EMIT("collections=%i\n", settings.showCollections);
	EMIT("emulators=%i\n", settings.showEmulators);
	EMIT("showfoldernamesatroot=%i\n", settings.showFolderNamesAtRoot);
	EMIT("screentimeout=%i\n", settings.screenTimeoutSecs);
	EMIT("suspendTimeout=%i\n", settings.suspendTimeoutSecs);
	EMIT("powerOffProtection=%i\n", settings.powerOffProtection);
	EMIT("switcherscale=%i\n", settings.gameSwitcherScaling);
	EMIT("switcherresumableonly=%i\n", settings.gameSwitcherResumableOnly);
	EMIT("fn1Tool=%s\n", settings.fn1Tool);
	EMIT("fn2Tool=%s\n", settings.fn2Tool);
	EMIT("haptics=%i\n", settings.haptics);
	EMIT("saveFormat=%i\n", settings.saveFormat);
	EMIT("stateFormat=%i\n", settings.stateFormat);
	EMIT("useExtractedFileName=%i\n", settings.useExtractedFileName);
	EMIT("fnLeds=%i\n", settings.fnLeds);
	for (int c = 0; c < MENU_CAT_COUNT; c++)
		EMIT("%s=%i\n", menu_style_keys[c], settings.menuStyle[c]);
	EMIT("gameListStyle=%i\n", settings.gameListStyle);
	for (int c = 0; c < MENU_CAT_COUNT; c++)
		EMIT("%s=%i\n", menu_orient_keys[c], settings.menuOrient[c]);
	EMIT("gameListOrient=%i\n", settings.gameListOrient);
	EMIT("gameListVerticalAlign=%i\n", settings.gameListVAlign);
	EMIT("homeStyle=%i\n", settings.homeStyle);
	EMIT("extraInfo=%i\n", settings.extraInfo);
	EMIT("games=%i\n", settings.showGames);
	EMIT("tabsShow=%i\n", settings.tabsShow);
	EMIT("tabName=%i\n", settings.tabName);
	for (int p = 0; p < TITLE_PAGE_COUNT; p++) {
		EMIT("%s=%i\n", title_page_name_keys[p], settings.titlePageName[p]);
		if (title_page_count_keys[p])
			EMIT("%s=%i\n", title_page_count_keys[p], settings.titlePageCount[p]);
	}
	EMIT("homeStats=%i\n", settings.homeStats);
	EMIT("homeGridArt=%i\n", settings.homeGridArt);
	EMIT("gameListGridArt=%i\n", settings.gameListGridArt);
	EMIT("homeListArt=%i\n", settings.homeListArt);
	for (int i = 0; i < HOME_SHELF_COUNT; i++)
		EMIT("%s=%i\n", home_shelf_keys[i], settings.homeShelf[i]);
	EMIT("unselectedArt=%i\n", settings.unselectedArt);
	for (int p = 0; p < INFO_PAGE_COUNT; p++) {
		EMIT("%s=%i\n", info_details_keys[p], settings.infoDetails[p]);
		EMIT("%s=%i\n", info_ach_keys[p], settings.infoAch[p]);
		EMIT("%s=%i\n", info_time_keys[p], settings.infoTime[p]);
	}
	EMIT("aResumes=%i\n", settings.aResumes);
	EMIT("gridRing=%i\n", settings.gridRing);
	EMIT("switcherLayout=%i\n", settings.switcherLayout);
	EMIT("wifi=%i\n", settings.wifi);
	EMIT("defaultView=%i\n", settings.defaultView);
	EMIT("wifiDiagnostics=%i\n", settings.wifiDiagnostics);
	EMIT("bluetooth=%i\n", settings.bluetooth);
	EMIT("btDiagnostics=%i\n", settings.bluetoothDiagnostics);
	EMIT("btMaxRate=%i\n", settings.bluetoothSamplerateLimit);
	EMIT("audioRateNegotiation=%i\n", settings.audioRateNegotiation);
	EMIT("ntp=%i\n", settings.ntp);
	EMIT("currentTimezone=%i\n", settings.currentTimezone);
	EMIT("notifyManualSave=%i\n", settings.notifyManualSave);
	EMIT("notifyLoad=%i\n", settings.notifyLoad);
	EMIT("notifyScreenshot=%i\n", settings.notifyScreenshot);
	EMIT("notifyAdjustments=%i\n", settings.notifyAdjustments);
	EMIT("notifyDuration=%i\n", settings.notifyDuration);
	EMIT("raEnable=%i\n", settings.raEnable);
	EMIT("raUsername=%s\n", settings.raUsername);
	EMIT("raPassword=%s\n", settings.raPassword);
	EMIT("raHardcoreMode=%i\n", settings.raHardcoreMode);
	EMIT("raToken=%s\n", settings.raToken);
	EMIT("raAuthenticated=%i\n", settings.raAuthenticated);
	EMIT("raShowNotifications=%i\n", settings.raShowNotifications);
	EMIT("raNotificationDuration=%i\n", settings.raNotificationDuration);
	EMIT("raProgressNotificationDuration=%i\n", settings.raProgressNotificationDuration);
	EMIT("raAchievementSortOrder=%i\n", settings.raAchievementSortOrder);
	EMIT("keepAwakeUSB=%i\n", settings.keepAwakeUSB);
	EMIT("disableSleep=%i\n", settings.disableSleep);
	EMIT("sshOnBoot=%i\n", settings.sshOnBoot);
	EMIT("debugLogging=%i\n", settings.debugLogging);
	EMIT("buttonlayout=%i\n", settings.buttonLayout);
	EMIT("hintlabels=%i\n", settings.hintLabels);
#undef EMIT
	return (int)off;
}

// Find "key=<int>" at the start of a line in a settings-file buffer and parse
// the value. `key` must include the '='. Returns false if the key is absent.
static bool CFG_fileKeyInt(const char* buf, const char* key, int* out) {
	size_t klen = strlen(key);
	const char* p = buf;
	while (p && *p) {
		if (strncmp(p, key, klen) == 0)
			return sscanf(p + klen, "%d", out) == 1;
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return false;
}

// Length of the key portion ("key=...") of a line, or -1 if it has none.
static int CFG_lineKeyLen(const char* line, size_t len) {
	for (size_t i = 0; i < len; i++) {
		if (line[i] == '=')
			return (int)i;
		if (line[i] == '\n')
			break;
	}
	return -1;
}

#define CFG_FILE_MAX 16384

void CFG_sync(void) {
	// CFG_init loads the file through the public setters, each of which calls
	// CFG_sync — never write while it is mid-parse (it used to rewrite the file
	// it was reading once per parsed key).
	if (cfg_loading)
		return;

	// The env var unset, CFG_settingsPath falls back to the compile-time path, otherwise every sync would silently
	// discard changes.
	char settingsPath[MAX_PATH];
	CFG_settingsPath(settingsPath, sizeof(settingsPath));

	// Read what's on disk: needed for the merge, for no-op detection, and as
	// the authority for the radio keys below.
	static char old_buf[CFG_FILE_MAX];
	size_t old_len = 0;
	FILE* rf = fopen(settingsPath, "r");
	if (rf) {
		old_len = fread(old_buf, 1, sizeof(old_buf) - 1, rf);
		fclose(rf);
	}
	old_buf[old_len] = '\0';

	// WiFi/BT can be toggled outside this process (the OSD overlay widgets),
	// but those widgets sed their wifi=/bluetooth= lines into this file
	// themselves — so the on-disk value is authoritative unless THIS process
	// explicitly toggled the radio (CFG_setWifi/CFG_setBluetooth set the
	// explicit flag, consumed here). Re-sampling the live radio state instead
	// (the previous approach) persisted wifi=0 whenever a sync landed while
	// the interface was transiently down — the suspend script's stop/start
	// window, early boot before wifi_init.sh finished — and the next boot's
	// launch.sh then honored the poisoned value and kept wifi off entirely
	// (reported as "wifi keeps turning itself off").
	int disk_val;
	if (cfg_wifi_explicit)
		cfg_wifi_explicit = false; // consumed: our value wins this sync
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

	// Merge: known keys take our current value (kept in their on-disk order),
	// unknown keys and non-key lines are preserved verbatim, known keys the
	// file lacks are appended. Other tools park their own keys in this file
	// (and older binaries read files written by newer ones), so a sync must
	// never strip keys it doesn't recognize. If the file is too large to merge
	// safely, fall back to the canonical serialization alone.
	static char merged[CFG_FILE_MAX];
	const char* out = ours;
	size_t out_len = strlen(ours);
	// The line table is sized from the serialization itself: a fixed cap used
	// to drop every key past it from the merge, so their changes silently
	// stopped saving once the settings grew.
	int oalloc = 1;
	for (const char* q = ours; *q; q++)
		if (*q == '\n')
			oalloc++;
	const char** olines = malloc((size_t)oalloc * sizeof(*olines));
	size_t* olens = malloc((size_t)oalloc * sizeof(*olens));
	bool* used = calloc((size_t)oalloc, sizeof(*used));
	if (!olines || !olens || !used)
		printf("[CFG] out of memory merging settings, writing them alone\n");
	else if (old_len < sizeof(old_buf) - 1) {
		int ocount = 0;
		for (const char* q = ours; *q && ocount < oalloc; q += olens[ocount - 1]) {
			const char* nl = strchr(q, '\n');
			olines[ocount] = q;
			olens[ocount] = nl ? (size_t)(nl - q) + 1 : strlen(q);
			ocount++;
		}

		size_t moff = 0;
		bool overflow = false;
		for (const char* p = old_buf; *p && !overflow;) {
			const char* nl = strchr(p, '\n');
			size_t len = nl ? (size_t)(nl - p) + 1 : strlen(p);
			int klen = CFG_lineKeyLen(p, len);
			int match = -1;
			if (klen > 0) {
				for (int i = 0; i < ocount; i++) {
					if (CFG_lineKeyLen(olines[i], olens[i]) == klen && strncmp(p, olines[i], (size_t)klen) == 0) {
						match = i;
						break;
					}
				}
			}
			if (match >= 0) {
				if (!used[match]) { // duplicate known keys collapse to one
					used[match] = true;
					if (moff + olens[match] < sizeof(merged)) {
						memcpy(merged + moff, olines[match], olens[match]);
						moff += olens[match];
					} else
						overflow = true;
				}
			} else {
				if (moff + len + 1 < sizeof(merged)) {
					memcpy(merged + moff, p, len);
					moff += len;
					if (merged[moff - 1] != '\n') // keep appended lines off this one
						merged[moff++] = '\n';
				} else
					overflow = true;
			}
			p += len;
		}
		for (int i = 0; i < ocount && !overflow; i++) {
			if (used[i])
				continue;
			if (moff + olens[i] < sizeof(merged)) {
				memcpy(merged + moff, olines[i], olens[i]);
				moff += olens[i];
			} else
				overflow = true;
		}
		if (!overflow) {
			merged[moff] = '\0';
			out = merged;
			out_len = moff;
		}
	}
	free(olines);
	free(olens);
	free(used);

	// Settings changes are rare; skip the write (and the flash wear) when the
	// file already holds exactly this content.
	if (out_len == old_len && memcmp(out, old_buf, old_len) == 0)
		return;

	// Write atomically: external readers/writers (OSD toggle scripts, pak
	// launch scripts) must never observe a truncated file.
	if (!writeFileAtomic(settingsPath, out, out_len))
		printf("[CFG] Unable to write settings file\n");
}

void CFG_print(void) {
	printf("{\n");
	printf("\t\"font\": %i,\n", settings.font);
	printf("\t\"color1\": \"0x%08X\",\n", settings.color1_255);
	printf("\t\"color2\": \"0x%08X\",\n", settings.color2_255);
	printf("\t\"color3\": \"0x%08X\",\n", settings.color3_255);
	printf("\t\"color4\": \"0x%08X\",\n", settings.color4_255);
	printf("\t\"color5\": \"0x%08X\",\n", settings.color5_255);
	printf("\t\"color6\": \"0x%08X\",\n", settings.color6_255);
	printf("\t\"color7\": \"0x%08X\",\n", settings.color7_255);
	printf("\t\"showclock\": %i,\n", settings.showClock);
	printf("\t\"clock24h\": %i,\n", settings.clock24h);
	printf("\t\"batteryperc\": %i,\n", settings.showBatteryPercent);
	printf("\t\"searchhint\": %i,\n", settings.showSearchHint);
	printf("\t\"recenthint\": %i,\n", settings.showRecentHint);
	printf("\t\"netplayhint\": %i,\n", settings.showNetplayHint);
	printf("\t\"menuanim\": %i,\n", settings.showMenuAnimations);
	printf("\t\"menutransitions\": %i,\n", settings.showMenuTransitions);
	printf("\t\"recents\": %i,\n", settings.showRecents);
	printf("\t\"tools\": %i,\n", settings.showTools);
	printf("\t\"showhome\": %i,\n", settings.showHome);
	printf("\t\"menucontrollerart\": %i,\n", settings.consoleArt);
	printf("\t\"gamelistart\": %i,\n", settings.gameListArt);
	printf("\t\"carouselArt\": %i,\n", settings.carouselArt);
	printf("\t\"gameListBackdrop\": %i,\n", settings.gameListBackdrop);
	printf("\t\"gameListTitleConsole\": %i,\n", settings.titleConsole);
	printf("\t\"homeCarouselArt\": %i,\n", settings.homeCarouselArt);
	printf("\t\"homeCarouselBackdrop\": %i,\n", settings.homeCarouselBackdrop);
	printf("\t\"homeCarouselOrient\": %i,\n", settings.homeCarouselOrient);
	printf("\t\"homeCarouselVerticalAlign\": %i,\n", settings.homeCarouselVAlign);
	printf("\t\"homeTitleConsole\": %i,\n", settings.homeTitleConsole);
	printf("\t\"buttonhints\": %i,\n", settings.buttonHints);
	printf("\t\"pagetitle\": %i,\n", settings.pageTitle);
	printf("\t\"collections\": %i,\n", settings.showCollections);
	printf("\t\"showfoldernamesatroot\": %i,\n", settings.showFolderNamesAtRoot);
	printf("\t\"screentimeout\": %i,\n", settings.screenTimeoutSecs);
	printf("\t\"suspendTimeout\": %i,\n", settings.suspendTimeoutSecs);
	printf("\t\"powerOffProtection\": %i,\n", settings.powerOffProtection);
	printf("\t\"switcherscale\": %i,\n", settings.gameSwitcherScaling);
	printf("\t\"switcherresumableonly\": %i,\n", settings.gameSwitcherResumableOnly);
	printf("\t\"haptics\": %i,\n", settings.haptics);
	printf("\t\"saveFormat\": %i,\n", settings.saveFormat);
	printf("\t\"stateFormat\": %i,\n", settings.stateFormat);
	printf("\t\"useExtractedFileName\": %i,\n", settings.useExtractedFileName);
	printf("\t\"fnLeds\": %i,\n", settings.fnLeds);
	for (int c = 0; c < MENU_CAT_COUNT; c++)
		printf("\t\"%s\": %i,\n", menu_style_keys[c], settings.menuStyle[c]);
	printf("\t\"gameListStyle\": %i,\n", settings.gameListStyle);
	for (int c = 0; c < MENU_CAT_COUNT; c++)
		printf("\t\"%s\": %i,\n", menu_orient_keys[c], settings.menuOrient[c]);
	printf("\t\"gameListOrient\": %i,\n", settings.gameListOrient);
	printf("\t\"gameListVerticalAlign\": %i,\n", settings.gameListVAlign);
	printf("\t\"homeStyle\": %i,\n", settings.homeStyle);
	printf("\t\"extraInfo\": %i,\n", settings.extraInfo);
	printf("\t\"games\": %i,\n", settings.showGames);
	printf("\t\"tabsShow\": %i,\n", settings.tabsShow);
	printf("\t\"tabName\": %i,\n", settings.tabName);
	for (int p = 0; p < TITLE_PAGE_COUNT; p++) {
		printf("\t\"%s\": %i,\n", title_page_name_keys[p], settings.titlePageName[p]);
		if (title_page_count_keys[p])
			printf("\t\"%s\": %i,\n", title_page_count_keys[p], settings.titlePageCount[p]);
	}
	printf("\t\"homeStats\": %i,\n", settings.homeStats);
	printf("\t\"homeGridArt\": %i,\n", settings.homeGridArt);
	printf("\t\"gameListGridArt\": %i,\n", settings.gameListGridArt);
	printf("\t\"homeListArt\": %i,\n", settings.homeListArt);
	for (int i = 0; i < HOME_SHELF_COUNT; i++)
		printf("\t\"%s\": %i,\n", home_shelf_keys[i], settings.homeShelf[i]);
	printf("\t\"unselectedArt\": %i,\n", settings.unselectedArt);
	for (int p = 0; p < INFO_PAGE_COUNT; p++) {
		printf("\t\"%s\": %i,\n", info_details_keys[p], settings.infoDetails[p]);
		printf("\t\"%s\": %i,\n", info_ach_keys[p], settings.infoAch[p]);
		printf("\t\"%s\": %i,\n", info_time_keys[p], settings.infoTime[p]);
	}
	printf("\t\"aResumes\": %i,\n", settings.aResumes);
	printf("\t\"gridRing\": %i,\n", settings.gridRing);
	printf("\t\"switcherLayout\": %i,\n", settings.switcherLayout);
	printf("\t\"wifi\": %i,\n", settings.wifi);
	printf("\t\"defaultView\": %i,\n", settings.defaultView);
	printf("\t\"wifiDiagnostics\": %i,\n", settings.wifiDiagnostics);
	printf("\t\"bluetooth\": %i,\n", settings.bluetooth);
	printf("\t\"btDiagnostics\": %i,\n", settings.bluetoothDiagnostics);
	printf("\t\"btMaxRate\": %i,\n", settings.bluetoothSamplerateLimit);
	printf("\t\"audioRateNegotiation\": %i,\n", settings.audioRateNegotiation);
	printf("\t\"ntp\": %i,\n", settings.ntp);
	printf("\t\"currentTimezone\": %i,\n", settings.currentTimezone);
	printf("\t\"keepAwakeUSB\": %i,\n", settings.keepAwakeUSB);
	printf("\t\"disableSleep\": %i,\n", settings.disableSleep);
	printf("\t\"sshOnBoot\": %i,\n", settings.sshOnBoot);
	printf("\t\"debugLogging\": %i,\n", settings.debugLogging);
	printf("\t\"buttonlayout\": %i,\n", settings.buttonLayout);
	printf("\t\"hintlabels\": %i,\n", settings.hintLabels);

	// meta, not a real setting
	printf("\t\"fontpath\": \"%s/font1.ttf\"\n", RES_PATH);

	printf("}\n");
}

void CFG_quit(void) {
	CFG_sync();
}
