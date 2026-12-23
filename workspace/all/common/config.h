#ifndef __CONFIG_H__
#define __CONFIG_H__

#include <stdint.h>
#include <stdbool.h>

// The theme colours as packed 0xRRGGBBAA, kept in step by CFG_setColor
extern uint32_t THEME_COLOR1_255;
extern uint32_t THEME_COLOR2_255;
extern uint32_t THEME_COLOR3_255;
extern uint32_t THEME_COLOR4_255;
extern uint32_t THEME_COLOR5_255;
extern uint32_t THEME_COLOR6_255;
extern uint32_t THEME_COLOR7_255;

typedef int (*FontLoad_callback_t)(const char* path);
typedef int (*ColorSet_callback_t)(void);

enum {
	// MinUI: Game.gba.sav
	SAVE_FORMAT_SAV,
	//Retroarch: Game.srm
	SAVE_FORMAT_SRM,
	// Generic: Game.sav
	SAVE_FORMAT_GEN,
	//Retroarch: Game.srm
	SAVE_FORMAT_SRM_UNCOMPRESSED
};

enum {
	// MinUI: Game.st0
	STATE_FORMAT_SAV,
	//Retroarch-ish: Game.state.<n> (a typo, but keeping it to avoid a breaking change)
	STATE_FORMAT_SRM_EXTRADOT,
	//Retroarch-ish: Game.state.<n> (a typo, but keeping it to avoid a breaking change)
	STATE_FORMAT_SRM_UNCOMPRESSED_EXTRADOT,
	//Retroarch: Game.state<n>
	STATE_FORMAT_SRM,
	//Retroarch: Game.state<n>
	STATE_FORMAT_SRM_UNCOMPRESSED
};

enum {
	// actual views
	SCREEN_GAMELIST,
	SCREEN_GAMESWITCHER,
	SCREEN_QUICKMENU_REMOVED, // former quick menu; slot kept so stored defaultView ints don't shift
	SCREEN_SEARCH_REMOVED,	  // former Search screen (its results are a game list now); slot kept as above
	// meta
	SCREEN_GAME,
	SCREEN_OFF
};

// The List game list's picture (Layouts > Games > List art): the screenshot, 3D box art, or one of the scraper's
// optional mix composite, 2D box art or wheel (Artwork Manager > Settings); None, a plain list with no picture
// and no background. Stored as gamelistart=; never renumber (3D box art and None came later, so they are last;
// the settings row shows 3D box art after Mix).
enum { GAME_LIST_ART_SCREENSHOT = 0,
	   GAME_LIST_ART_MIX = 1,
	   GAME_LIST_ART_BOXART2D = 2,
	   GAME_LIST_ART_WHEEL = 3,
	   GAME_LIST_ART_BOXART3D = 4,
	   GAME_LIST_ART_NONE = 5,
	   GAME_LIST_ART_COUNT };
// The Game Switcher's layout (Layouts > Game Switcher > Layout): one resume frame at a time, or a game list's List of
// the recent games with the selected one's resume frame behind the rows
enum { SWITCHER_LAYOUT_FULL = 0,
	   SWITCHER_LAYOUT_LIST = 1,
	   SWITCHER_LAYOUT_COUNT };

// What the Consoles tab's List and Carousel draw (Layouts > Consoles > Background): Background = no controller, the
// user's own .media/bg.png or the global bg.png behind the rows; Controller = each console's controller (or logo);
// None = nothing, plain black. Stored as menucontrollerart= (0/1 were the old Hide/Show); never renumber.
enum { CONSOLE_ART_BACKGROUND = 0,
	   CONSOLE_ART_CONTROLLER = 1,
	   CONSOLE_ART_NONE = 2,
	   CONSOLE_ART_COUNT };

// How every Grid and Carousel draws the game pictures that are not selected (Appearance > Unselected art): Row focus,
// the selection's row in colour and the others in grey; Full colour, every picture in colour; Greyscale, every picture
// but the selected one in grey. Stored as unselectedArt=; never renumber.
enum { UNSELECTED_ART_ROW_FOCUS = 0,
	   UNSELECTED_ART_FULL_COLOUR,
	   UNSELECTED_ART_GREYSCALE,
	   UNSELECTED_ART_COUNT };

// Main menu tab and game list layout styles (MENU_STYLE_*), their defaults and the stored-value mapping.
#include "menustyle_model.h"
// Home's shelves in page order (also the index of their Layouts > Home rows): Most played, Not started, Pick up again.
enum { HOME_SHELF_MOST_PLAYED = 0,
	   HOME_SHELF_NOT_STARTED,
	   HOME_SHELF_PICK_UP,
	   HOME_SHELF_COUNT };
// A Grid's game pictures, Home's and the game lists' apart (Layouts > Home / Games > Art type): square tiles, or
// landscape ones two to a square's width. Stored as homeGridArt= and gameListGridArt=; never renumber.
enum { HOME_GRID_ART_SQUARE = 0,
	   HOME_GRID_ART_LANDSCAPE,
	   HOME_GRID_ART_COUNT };
// Main menu style categories; MenuTabs_styleCategory (menutabs.h) maps a tab to one (Home and Games have none: Games
// takes the game lists' layout).
enum { MENU_CAT_CONSOLES = 0,
	   MENU_CAT_COLLECTIONS,
	   MENU_CAT_TOOLS,
	   MENU_CAT_COUNT };

// Which stored art variant to resolve (ROM_displayArtPath). The scraper writes the screenshot to
// <console>/.media/screenshot/<game>.png and the box art to .media/boxart/; the root .media/<game>.png
// is where Ports, hand-made art and older scrapes (an older mix composite included) keep their one
// picture, which is the fallback for the variants. Generate mix writes .media/mix/ (ROM_findListArt).
typedef enum {
	ART_TYPE_MIX = 0,
	ART_TYPE_SCREENSHOT = 1,
	ART_TYPE_BOXART = 2
} ArtType;

// Achievement sort order options
enum {
	RA_SORT_UNLOCKED_FIRST,
	RA_SORT_DISPLAY_ORDER_FIRST,
	RA_SORT_DISPLAY_ORDER_LAST,
	RA_SORT_WON_BY_MOST,
	RA_SORT_WON_BY_LEAST,
	RA_SORT_POINTS_MOST,
	RA_SORT_POINTS_LEAST,
	RA_SORT_TITLE_AZ,
	RA_SORT_TITLE_ZA,
	RA_SORT_TYPE_ASC,
	RA_SORT_TYPE_DESC,
	RA_SORT_COUNT
};

// "Button layout" setting. Physical layout is Nintendo (A right, B bottom);
// Xbox swaps A<->B and X<->Y in every consumer at the next boot.
enum {
	BUTTON_LAYOUT_NINTENDO = 0,
	BUTTON_LAYOUT_XBOX = 1,
};

// The pages with their own INFO toggles (Layouts > Home / Games / Game Switcher > INFO: Details, Achievements, Play time).
// Each page's toggles have their own keys in minuisettings.txt (CFG_getInfoDetails / CFG_getInfoAch / CFG_getInfoTime).
typedef enum { INFO_PAGE_HOME,
			   INFO_PAGE_GAMES, // the Games tab and every game list
			   INFO_PAGE_SWITCHER,
			   INFO_PAGE_COUNT } InfoPage;

// The pages with their own PAGE TITLE toggles (Layouts > Home / Games / Consoles / Collections / Tools > PAGE TITLE).
// Home has Console + Name (no Count); Games has Console + Name + Count; the others have Name + Count.
typedef enum { TITLE_PAGE_HOME = 0,
			   TITLE_PAGE_GAMES,
			   TITLE_PAGE_CONSOLES,
			   TITLE_PAGE_COLLECTIONS,
			   TITLE_PAGE_TOOLS,
			   TITLE_PAGE_COUNT } TitlePage;

typedef struct
{
	// Theme
	int font;
	uint32_t color1_255;			// not screen mapped
	uint32_t color2_255;			// not screen mapped
	uint32_t color3_255;			// not screen mapped
	uint32_t color4_255;			// not screen mapped
	uint32_t color5_255;			// not screen mapped
	uint32_t color6_255;			// not screen mapped
	uint32_t color7_255;			// not screen mapped
	int gameSwitcherScaling;		// enum
	int menuStyle[MENU_CAT_COUNT];	// MENU_STYLE_* per main menu tab (MENU_CAT_*)
	int gameListStyle;				// MENU_STYLE_* for game lists
	int menuOrient[MENU_CAT_COUNT]; // MENU_ORIENT_* per main menu tab (MENU_CAT_*), stored whatever the style
	int gameListOrient;				// MENU_ORIENT_* for game lists, stored whatever the style
	int gameListVAlign;				// MENU_VALIGN_* for game lists' vertical stacks, stored whatever the style
	int homeStyle;					// HOME_STYLE_* for the Home tab
	int homeCarouselOrient;			// MENU_ORIENT_* for Home's Carousel, stored whatever the style
	int homeCarouselVAlign;			// MENU_VALIGN_* for Home's vertical Carousel, stored whatever the style

	// font loading/unloading callback
	FontLoad_callback_t onFontChange;

	// color update callback
	ColorSet_callback_t onColorSet;

	// UI
	bool showClock;
	bool clock24h;
	bool showBatteryPercent;
	bool showSearchHint;
	bool showRecentHint;
	bool showNetplayHint;
	bool showMenuAnimations;
	bool showMenuTransitions;
	bool showRecents;
	bool showTools;
	bool showHome;		// the Home tab (Layouts > Home > Visible)
	int consoleArt;		// CONSOLE_ART_*: what the Consoles tab's List and Carousel draw (Layouts > Consoles > Background)
	int gameListArt;	// GAME_LIST_ART_*: the List game list's picture (Layouts > Games > List art)
	bool buttonHints;	// the launcher's button hint bars (Layouts > Button hints)
	bool pageTitle;		// the old single switch for page titles (pagetitle=): read only to carry it over
	bool extraInfo;		// the old single switch for play time and achievements (extraInfo=): read only to carry it over
	bool gridRing;		// the Grid's selected item ringed in the Main color (Appearance > Grid selection ring)
	int switcherLayout; // SWITCHER_LAYOUT_*: how the Game Switcher draws (Layouts > Game Switcher > Layout)
	bool showCollections;
	bool showEmulators;
	bool showFolderNamesAtRoot;
	int defaultView;
	bool gameSwitcherResumableOnly;

	// Layouts: a file without one of these keys carries it over from extraInfo / pagetitle /
	// buttonhints while it is read (CFG_init)
	bool showGames;						   // the Games tab (Layouts > Games > Visible)
	bool tabsShow;						   // the tab words (Layouts > Top row > Tabs)
	bool tabName;						   // the current tab's / pushed list's name (Layouts > Top row > Tab name)
	bool titlePageName[TITLE_PAGE_COUNT];  // per page (TitlePage), PAGE TITLE: Name
	bool titlePageCount[TITLE_PAGE_COUNT]; // per page (TitlePage), PAGE TITLE: Count (unused for HOME)
	bool homeStats;						   // Home's stat cards (Layouts > Home > INFO: Stats)
	int homeGridArt;					   // HOME_GRID_ART_*: Home Grid's game pictures (Layouts > Home > Art type)
	int homeListArt;					   // GAME_LIST_ART_*: Home List's picture (Layouts > Home > List art)
	int gameListGridArt;				   // HOME_GRID_ART_*: the game lists' Grid's pictures (Layouts > Games > Art type)
	int carouselArt;					   // CAROUSEL_ART_*: the game lists' Carousel (Layouts > Games > Art type)
	bool gameListBackdrop;				   // the selected game's picture behind it (Layouts > Games > Backdrop)
	bool titleConsole;					   // the game's console over its name, Games tab (Layouts > Games > PAGE TITLE)
	int homeCarouselArt;				   // CAROUSEL_ART_*: Home's Carousel (Layouts > Home > Art type)
	bool homeCarouselBackdrop;			   // the selected game's picture behind it (Layouts > Home > Backdrop)
	bool homeTitleConsole;				   // a game's console over its name on it (Layouts > Home > PAGE TITLE)
	bool homeShelf[HOME_SHELF_COUNT];	   // per HOME_SHELF_*, the shelf shows on Home, every layout (Layouts > Home)
	int unselectedArt;					   // UNSELECTED_ART_*: every Grid's and Carousel's unselected pictures
										   // (Appearance > Unselected art)
	bool infoDetails[INFO_PAGE_COUNT];	   // per page (InfoPage), the game details info (INFO: Details)
	bool infoAch[INFO_PAGE_COUNT];		   // per page (InfoPage), the achievements info (INFO: Achievements)
	bool infoTime[INFO_PAGE_COUNT];		   // per page (InfoPage), the play time info (INFO: Play time)
	bool aResumes;						   // A on a game with a save state resumes it (System > A resumes)

	// F1/F2 tool shortcuts (Brick family): SD-relative path of the tool pak
	// the key launches from the menus ("" = disabled), e.g. "/Tools/Files.pak"
	char fn1Tool[256];
	char fn2Tool[256];

	// FN switch
	bool fnLeds;

	// Power
	uint32_t screenTimeoutSecs;
	uint32_t suspendTimeoutSecs;
	bool powerOffProtection;

	// Emulator
	int saveFormat;
	int stateFormat;
	bool useExtractedFileName;

	// Haptic
	bool haptics;

	// Networking
	bool ntp;
	int currentTimezone; // index of timezone in tz database
	bool wifi;
	bool wifiDiagnostics;
	bool bluetooth;
	bool bluetoothDiagnostics;
	int bluetoothSamplerateLimit;
	bool audioRateNegotiation;

	// Notifications
	bool notifyManualSave;
	bool notifyLoad;
	bool notifyScreenshot;
	bool notifyAdjustments;
	int notifyDuration;

	// RetroAchievements
	bool raEnable;
	char raUsername[64];
	char raPassword[128];
	bool raHardcoreMode;
	char raToken[64];					// API token (stored after successful auth)
	bool raAuthenticated;				// Whether we have a valid token
	bool raShowNotifications;			// Show achievement unlock notifications
	int raNotificationDuration;			// Duration for achievement notifications (1-5 seconds)
	int raProgressNotificationDuration; // Duration for progress notifications (0-5 seconds, 0 = disabled)
	int raAchievementSortOrder;			// Sort order for achievements list (RA_SORT_* enum)

	// Power
	bool keepAwakeUSB; // block screen-off/deep-sleep while an active USB gadget

	// Developer
	bool disableSleep;
	bool sshOnBoot;
	bool debugLogging; // persist app/game logs to .userdata/<plat>/logs (off = tmpfs only)

	// Input
	int buttonLayout; // BUTTON_LAYOUT_NINTENDO / BUTTON_LAYOUT_XBOX (A<->B, X<->Y everywhere; applies at next boot)
	bool hintLabels;  // true: hints show the printed cap you press (only differs from logical when layout is Xbox)

} NextUISettings;

#define CFG_DEFAULT_FONT_ID 1 // Next
#define CFG_DEFAULT_COLOR1 0xdcdcdcffU
#define CFG_DEFAULT_COLOR2 0x006666ffU
#define CFG_DEFAULT_COLOR3 0x1e2329ffU
#define CFG_DEFAULT_COLOR4 0xdcdcdcffU
#define CFG_DEFAULT_COLOR5 0x000000ffU
#define CFG_DEFAULT_COLOR6 0xdcdcdcffU
#define CFG_DEFAULT_COLOR7 0x000000ffU
#define CFG_DEFAULT_SHOWCLOCK false
#define CFG_DEFAULT_CLOCK24H true
#define CFG_DEFAULT_SHOWBATTERYPERCENT false
#define CFG_DEFAULT_SHOWSEARCHHINT true
#define CFG_DEFAULT_SHOWRECENTHINT true
#define CFG_DEFAULT_SHOWNETPLAYHINT true
#define CFG_DEFAULT_SHOWMENUANIMATIONS true
#define CFG_DEFAULT_SHOWMENUTRANSITIONS true
#define CFG_DEFAULT_SHOWRECENTS false // unused; kept so the key round-trips
#define CFG_DEFAULT_SHOWCOLLECTIONS true
#define CFG_DEFAULT_SHOWEMULATORS true
#define CFG_DEFAULT_SHOWFOLDERNAMESATROOT true
#define CFG_DEFAULT_GAMESWITCHERSCALING GFX_SCALE_FULLSCREEN
#define CFG_DEFAULT_GAMESWITCHERRESUMABLEONLY true
#define CFG_DEFAULT_SCREENTIMEOUTSECS 60
#define CFG_DEFAULT_SUSPENDTIMEOUTSECS 30
#define CFG_DEFAULT_POWEROFFPROTECTION true
#define CFG_DEFAULT_HAPTICS true
#define CFG_DEFAULT_SAVEFORMAT SAVE_FORMAT_SRM_UNCOMPRESSED
#define CFG_DEFAULT_STATEFORMAT STATE_FORMAT_SRM_UNCOMPRESSED
#define CFG_DEFAULT_EXTRACTEDFILENAME false
#define CFG_DEFAULT_FNLEDS false
#define CFG_DEFAULT_MENUSTYLE MENUSTYLE_MAIN_DEFAULT		 // Carousel (Consoles)
#define CFG_DEFAULT_MENUSTYLE_COLLECTIONS MENU_STYLE_MINIMAL // the Collections tab's own default
#define CFG_DEFAULT_MENUSTYLE_TOOLS MENU_STYLE_GRID			 // the Tools tab's own default
#define CFG_DEFAULT_GAMELISTSTYLE MENUSTYLE_GAMELIST_DEFAULT // Carousel
// A main-menu tab's default style: Minimal for Collections, Grid for Tools, Carousel for Consoles.
#define CFG_DEFAULT_MENUSTYLE_FOR(cat)                                   \
	((cat) == MENU_CAT_TOOLS		 ? CFG_DEFAULT_MENUSTYLE_TOOLS       \
	 : (cat) == MENU_CAT_COLLECTIONS ? CFG_DEFAULT_MENUSTYLE_COLLECTIONS \
									 : CFG_DEFAULT_MENUSTYLE)
#define CFG_DEFAULT_MENUORIENT MENUSTYLE_ORIENT_DEFAULT		// Horizontal
#define CFG_DEFAULT_GAMELISTORIENT MENUSTYLE_ORIENT_DEFAULT // Horizontal
#define CFG_DEFAULT_GAMELISTVALIGN MENUSTYLE_VALIGN_DEFAULT // Left
#define CFG_DEFAULT_HOMESTYLE HOMESTYLE_DEFAULT				// Minimal
#define CFG_DEFAULT_WIFI false
#define CFG_DEFAULT_VIEW SCREEN_GAMELIST
#define CFG_DEFAULT_WIFI_DIAG false
#define CFG_DEFAULT_SHOWTOOLS true
#define CFG_DEFAULT_SHOWHOME true
#define CFG_DEFAULT_CONSOLEART CONSOLE_ART_CONTROLLER
#define CFG_DEFAULT_GAMELISTART GAME_LIST_ART_SCREENSHOT
#define CFG_DEFAULT_BUTTONHINTS true
#define CFG_DEFAULT_PAGETITLE true
#define CFG_DEFAULT_EXTRAINFO true
#define CFG_DEFAULT_GRIDRING false
// These Layouts keys all start on. A file without one carries it over from the key it replaces
// (extraInfo / pagetitle / buttonhints) while it is read (CFG_init).
#define CFG_DEFAULT_SHOWGAMES true
#define CFG_DEFAULT_TABSSHOW true
#define CFG_DEFAULT_TABNAME true
#define CFG_DEFAULT_TITLENAME true
#define CFG_DEFAULT_HOMESTATS true
// The selection's place ("3 / 15") starts hidden on Games/Tools (no carry-over); Consoles/Collections game counts
// ("N games") start shown.
#define CFG_DEFAULT_TITLECOUNT false
#define CFG_DEFAULT_TABTITLECOUNT true
#define CFG_DEFAULT_TITLEPAGECOUNT_FOR(p) \
	(((p) == TITLE_PAGE_CONSOLES || (p) == TITLE_PAGE_COLLECTIONS) ? CFG_DEFAULT_TABTITLECOUNT : CFG_DEFAULT_TITLECOUNT)
#define CFG_DEFAULT_HOMEGRIDART HOME_GRID_ART_SQUARE
#define CFG_DEFAULT_GAMELISTGRIDART HOME_GRID_ART_SQUARE
// The Carousel's Art type and Backdrop, the game lists' and Home's apart. A file without the game lists' keys reads
// them from the layout it stored (MenuStyle_carouselArtFor / MenuStyle_backdropFor, while it is read: CFG_init).
#define CFG_DEFAULT_CAROUSELART CAROUSEL_ART_DEFAULT		   // 3D box art
#define CFG_DEFAULT_GAMELISTBACKDROP CAROUSEL_BACKDROP_DEFAULT // On
#define CFG_DEFAULT_TITLECONSOLE true
#define CFG_DEFAULT_HOMECAROUSELART CAROUSEL_ART_DEFAULT
#define CFG_DEFAULT_HOMECAROUSELBACKDROP CAROUSEL_BACKDROP_DEFAULT
#define CFG_DEFAULT_HOMECAROUSELORIENT MENUSTYLE_ORIENT_DEFAULT // Horizontal
#define CFG_DEFAULT_HOMECAROUSELVALIGN MENUSTYLE_VALIGN_DEFAULT // Left
#define CFG_DEFAULT_HOMETITLECONSOLE true
#define CFG_DEFAULT_HOMELISTART GAME_LIST_ART_SCREENSHOT
#define CFG_DEFAULT_HOMESHELF true
#define CFG_DEFAULT_UNSELECTEDART UNSELECTED_ART_ROW_FOCUS
#define CFG_DEFAULT_INFODETAILS true
#define CFG_DEFAULT_INFOACH true
#define CFG_DEFAULT_INFOTIME true
#define CFG_DEFAULT_ARESUMES true
#define CFG_DEFAULT_SWITCHERLAYOUT SWITCHER_LAYOUT_FULL
#define CFG_DEFAULT_FN1_TOOL ""
#define CFG_DEFAULT_FN2_TOOL ""
#define CFG_DEFAULT_BLUETOOTH false
#define CFG_DEFAULT_BLUETOOTH_DIAG false
#define CFG_DEFAULT_BLUETOOTH_MAXRATE 48000
#define CFG_DEFAULT_AUDIO_RATE_NEGOTIATION true
#define CFG_DEFAULT_NTP false
#define CFG_DEFAULT_TIMEZONE 320 // Europe/Berlin

// Notification defaults
#define CFG_DEFAULT_NOTIFY_MANUAL_SAVE true
#define CFG_DEFAULT_NOTIFY_LOAD true
#define CFG_DEFAULT_NOTIFY_SCREENSHOT true
#define CFG_DEFAULT_NOTIFY_ADJUSTMENTS true
#define CFG_DEFAULT_NOTIFY_DURATION 1

// RetroAchievements defaults
#define CFG_DEFAULT_RA_ENABLE false
#define CFG_DEFAULT_RA_USERNAME ""
#define CFG_DEFAULT_RA_PASSWORD ""
#define CFG_DEFAULT_RA_HARDCOREMODE false
#define CFG_DEFAULT_RA_TOKEN ""
#define CFG_DEFAULT_RA_AUTHENTICATED false
#define CFG_DEFAULT_RA_SHOW_NOTIFICATIONS true
#define CFG_DEFAULT_RA_NOTIFICATION_DURATION 3
#define CFG_DEFAULT_RA_PROGRESS_NOTIFICATION_DURATION 1
#define CFG_DEFAULT_RA_ACHIEVEMENT_SORT_ORDER RA_SORT_UNLOCKED_FIRST

#define CFG_DEFAULT_KEEP_AWAKE_USB false

// Developer defaults
#define CFG_DEFAULT_DISABLE_SLEEP false
#define CFG_DEFAULT_SSH_ON_BOOT false
#define CFG_DEFAULT_DEBUG_LOGGING false

// Input defaults
#define CFG_DEFAULT_BUTTON_LAYOUT BUTTON_LAYOUT_NINTENDO
#define CFG_DEFAULT_HINT_LABELS true

void CFG_init(FontLoad_callback_t fontCallback, ColorSet_callback_t ccb);
void CFG_print(void);
void CFG_get(const char* key, char* value);
// The font id to use as the UI font: always 1 (MiSans, font1.ttf); font selection was removed and the id is ignored.
int CFG_getFontId(void);
void CFG_setFontId(int fontid);
// The colors to use for the UI. Packed 0xRRGGBBAA (alpha in the low byte,
// 0xFF = opaque). See rgba.h for the helpers.
// 1 - Color1 (main pill/asset colour)
// 2 - Color2 (primary accent)
// 3 - Color3 (secondary accent)
// 4 - List text   5 - List text selected   6 - Hint/info   7 - Background
uint32_t CFG_getColor(int id);
void CFG_setColor(int id, uint32_t color);
// Time in secs before the device enters screen-off mode.
uint32_t CFG_getScreenTimeoutSecs(void);
void CFG_setScreenTimeoutSecs(uint32_t secs);
// Time in secs before the device enters suspend mode (aka deep sleep).
uint32_t CFG_getSuspendTimeoutSecs(void);
void CFG_setSuspendTimeoutSecs(uint32_t secs);
// Enable/disable PMIC power-off protection mode.
bool CFG_getPowerOffProtection(void);
void CFG_setPowerOffProtection(bool enable);
// Show/hide clock in the status pill.
bool CFG_getShowClock(void);
void CFG_setShowClock(bool show);
// Sets the time format to 12/24hrs.
bool CFG_getClock24H(void);
void CFG_setClock24H(bool);
// Show/hide battery percentage in the status pill.
bool CFG_getShowBatteryPercent(void);
void CFG_setShowBatteryPercent(bool show);
// Show/hide the START search button hint on the main menu root (search
// itself stays reachable either way).
bool CFG_getShowSearchHint(void);
void CFG_setShowSearchHint(bool show);
// Appearance > Show recent hint: the SELECT RECENT hint on the main menu (SELECT still opens the Game Switcher)
bool CFG_getShowRecentHint(void);
void CFG_setShowRecentHint(bool show);
// Appearance > Show netplay hint: the Y NETPLAY hint in game lists and search (Y still starts netplay)
bool CFG_getShowNetplayHint(void);
void CFG_setShowNetplayHint(bool show);
// Show/hide menu animations in main menu.
bool CFG_getMenuAnimations(void);
void CFG_setMenuAnimations(bool show);
// Show/hide menu transitions between screens in main menu.
bool CFG_getMenuTransitions(void);
void CFG_setMenuTransitions(bool show);
// Unused; kept so the key round-trips.
bool CFG_getShowRecents(void);
void CFG_setShowRecents(bool show);
// Show/hide tools folder in the main menu.
bool CFG_getShowTools(void);
void CFG_setShowTools(bool show);
// Show/hide the Home tab (Layouts > Home > Visible); it still shows when no other tab does.
bool CFG_getShowHome(void);
void CFG_setShowHome(bool show);
// What the Consoles tab's List and Carousel draw, CONSOLE_ART_* (Layouts > Consoles > Background); the setter stores an
// out-of-range value as the default (Controller).
int CFG_getConsoleArt(void);
void CFG_setConsoleArt(int art);
// Whether the Consoles tab shows each console's controller art (CFG_getConsoleArt() is Controller).
bool CFG_getMenuControllerArt(void);
// The List game list's picture, GAME_LIST_ART_* (Layouts > Games > List art); the setter stores an out-of-range
// value as the default.
int CFG_getGameListArt(void);
void CFG_setGameListArt(int art);
// The game lists' Carousel: what it shows for each game, CAROUSEL_ART_* (Layouts > Games > Art type; key carouselArt=),
// and the selected game's picture behind it (Layouts > Games > Backdrop; key gameListBackdrop=). A file without them
// reads them from its gameListStyle= (and backdropart=): MenuStyle_carouselArtFor / MenuStyle_backdropFor. The setter
// stores an out-of-range art as the 3D box art.
int CFG_getCarouselArt(void);
void CFG_setCarouselArt(int art);
bool CFG_getGameListBackdrop(void);
void CFG_setGameListBackdrop(bool on);
// The game's console over its name on the Games tab (Layouts > Games > PAGE TITLE: Console; key gameListTitleConsole=).
bool CFG_getTitleConsole(void);
void CFG_setTitleConsole(bool show);
// Home's Carousel, apart from the game lists': its Art type (CAROUSEL_ART_*, key homeCarouselArt=; out of range stored
// as the 3D box art), its Backdrop (key homeCarouselBackdrop=), its three-value Orientation (MENU_ORIENT3_*, stored as
// the pair homeCarouselOrient= / homeCarouselVerticalAlign=, Horizontal keeping the stored side as the game lists'
// does) and a game's console over its name (Layouts > Home > PAGE TITLE: Console; key homeTitleConsole=).
int CFG_getHomeCarouselArt(void);
void CFG_setHomeCarouselArt(int art);
bool CFG_getHomeCarouselBackdrop(void);
void CFG_setHomeCarouselBackdrop(bool on);
int CFG_getHomeOrient3(void);
void CFG_setHomeOrient3(int v);
bool CFG_getHomeTitleConsole(void);
void CFG_setHomeTitleConsole(bool show);
// Show/hide the button hint bars on the launcher's Home, tab and game list screens (Layouts > Button hints). The tab
// row has its own switch (CFG_getTabsShow).
bool CFG_getButtonHints(void);
void CFG_setButtonHints(bool show);
// The old single switch for the games' play time and achievements (extraInfo=). No menu reads it: a file without the
// per-page INFO keys carries it over to them (CFG_getInfoAch / CFG_getInfoTime); kept so the key round-trips.
bool CFG_getExtraInfo(void);
void CFG_setExtraInfo(bool show);
// The Games tab (Layouts > Games > Visible; key games=).
bool CFG_getShowGames(void);
void CFG_setShowGames(bool show);
// The tab words in the top row (Layouts > Top row > Tabs; key tabsShow=). Hidden, L1/R1 still switch tabs. A file
// without the key takes buttonhints= (one switch hid both before).
bool CFG_getTabsShow(void);
void CFG_setTabsShow(bool show);
// The current tab's name in the top row while tabs are hidden or only one tab shows, and a pushed non-console list's
// name (Layouts > Top row > Tab name; key tabName=). A file without it takes pagetitle=.
bool CFG_getTabName(void);
void CFG_setTabName(bool show);
// Per-page PAGE TITLE toggles (Layouts > Home / Games / Consoles / Collections / Tools > PAGE TITLE: Name, Count).
// Games' keys stay titleName= and titleCount=; the other pages have their own keys. A file without the per-page keys
// carries pagetitle= over (except Home, which pagetitle= never hid, and Games/Tools Count which default hidden).
bool CFG_getTitlePageName(TitlePage page);
void CFG_setTitlePageName(TitlePage page, bool show);
bool CFG_getTitlePageCount(TitlePage page);
void CFG_setTitlePageCount(TitlePage page, bool show);
// Convenience aliases for TITLE_PAGE_GAMES (titleName=, titleCount=).
bool CFG_getTitleName(void);
void CFG_setTitleName(bool show);
bool CFG_getTitleCount(void);
void CFG_setTitleCount(bool show);
// Home's stat cards, This month and Most played (Layouts > Home > INFO: Stats; key homeStats=). A file without it
// takes pagetitle=.
bool CFG_getHomeStats(void);
void CFG_setHomeStats(bool show);
// Home Grid's game pictures, HOME_GRID_ART_* (Layouts > Home > Art type; key homeGridArt=). An out-of-range value
// reads as Square.
int CFG_getHomeGridArt(void);
void CFG_setHomeGridArt(int art);
// The game lists' Grid's game pictures, HOME_GRID_ART_* (Layouts > Games > Art type; key gameListGridArt=), apart from
// Home's (homeGridArt=). An out-of-range value reads as Square.
int CFG_getGameListGridArt(void);
void CFG_setGameListGridArt(int art);
// Home List's picture, GAME_LIST_ART_* (Layouts > Home > List art; key homeListArt=), apart from the game lists'
// (gamelistart=). An out-of-range value reads as Screenshot.
int CFG_getHomeListArt(void);
void CFG_setHomeListArt(int art);
// Home's shelves in every Home layout, by HOME_SHELF_* (Layouts > Home; keys homeShelfMostPlayed=,
// homeShelfNotStarted=, homeShelfPickUp=). An out-of-range shelf reads as hidden.
bool CFG_getHomeShelf(int shelf);
void CFG_setHomeShelf(int shelf, bool show);
// How every Grid and Carousel draws the pictures that are not selected, UNSELECTED_ART_* (Appearance > Unselected art;
// key unselectedArt=). An out-of-range value reads as Row focus.
int CFG_getUnselectedArt(void);
void CFG_setUnselectedArt(int mode);
// A page's INFO toggles (Layouts > Home / Games / Game Switcher > INFO: Details, Achievements, Play time; keys
// homeInfoDetails=, homeInfoAch=, homeInfoTime=, gamesInfoDetails=, ...). A file without one takes extraInfo=.
bool CFG_getInfoDetails(InfoPage page);
void CFG_setInfoDetails(InfoPage page, bool show);
bool CFG_getInfoAch(InfoPage page);
void CFG_setInfoAch(InfoPage page, bool show);
bool CFG_getInfoTime(InfoPage page);
void CFG_setInfoTime(InfoPage page, bool show);
// A on a game with a save state resumes it; off, A starts fresh (System > A resumes; key aResumes=).
bool CFG_getAResumes(void);
void CFG_setAResumes(bool on);
// Ring the selected item in the Grid layouts (Home's Grid, the tabs' and the game lists') in the Main color
// (Appearance > Grid selection ring); off, the colour alone marks it. Home's and the game lists' Grids ring it whatever
// this says, unless Unselected art is Greyscale.
bool CFG_getGridRing(void);
void CFG_setGridRing(bool show);
// The Game Switcher's layout (SWITCHER_LAYOUT_*). An out-of-range value reads as Full screen.
int CFG_getSwitcherLayout(void);
void CFG_setSwitcherLayout(int layout);
// The old single switch for page titles (pagetitle=). No menu reads it: a file without the per-page PAGE TITLE and
// tabName= keys carries it over to them; kept so the key round-trips.
bool CFG_getPageTitle(void);
void CFG_setPageTitle(bool show);
// Show/hide collections in the main menu.
bool CFG_getShowCollections(void);
void CFG_setShowCollections(bool show);
// Show/hide emulators in the main menu.
bool CFG_getShowEmulators(void);
void CFG_setShowEmulators(bool show);
// The scaling algorithm used for the game switcher preview image.
int CFG_getGameSwitcherScaling(void);
void CFG_setGameSwitcherScaling(int enumValue);
// Whether the game switcher lists only games with a resumable save state.
bool CFG_getGameSwitcherResumableOnly(void);
void CFG_setGameSwitcherResumableOnly(bool resumableOnly);
// SD-relative path of the tool pak launched by the F1/F2 key in the menus
// (Brick family only), "" = disabled.
const char* CFG_getFn1Tool(void);
void CFG_setFn1Tool(const char* path);
const char* CFG_getFn2Tool(void);
void CFG_setFn2Tool(const char* path);
// Enable/disable haptics.
bool CFG_getHaptics(void);
void CFG_setHaptics(bool enable);
// Save format to use for libretro cores: SAVE_FORMAT_* (enum above)
int CFG_getSaveFormat(void);
void CFG_setSaveFormat(int);
// Save state format to use for libretro cores: STATE_FORMAT_* (enum above)
int CFG_getStateFormat(void);
void CFG_setStateFormat(int);
// use extracted file name instead of archive name (for cores that do not support archives natively)
bool CFG_getUseExtractedFileName(void);
void CFG_setUseExtractedFileName(bool);
// Enable/disable FN mode also shutting off LEDs.
bool CFG_getFnLEDs(void);
void CFG_setFnLEDs(bool);
// Main menu tab layout per category (MENU_CAT_*): List, Grid or Carousel. A stored Backdrop (from an
// older build) reads as Carousel without rewriting the stored value; an out-of-range category reads as List.
int CFG_getMenuStyle(int category);
void CFG_setMenuStyle(int category, int style);
// Game list layout (MENU_STYLE_*: List, Grid, Carousel or Minimal), whichever tab opened the list. A stored Backdrop
// reads as Carousel without rewriting the stored value.
int CFG_getGameListStyle(void);
void CFG_setGameListStyle(int style);
// Stored orientation (MENU_ORIENT_*) per main menu tab (MENU_CAT_*) and for game lists, kept whatever the style
// (the Layouts page rows). An out-of-range category or value reads as Horizontal.
int CFG_getMenuOrient(int category);
void CFG_setMenuOrient(int category, int orient);
int CFG_getGameListOrient(void);
void CFG_setGameListOrient(int orient);
// The game lists' Vertical alignment (MENU_VALIGN_*), Layouts > Games > Orientation (Vertical left or right); it
// applies only while they draw Vertical (CFG_getGameListOrientEffective). An out-of-range value reads as Left.
int CFG_getGameListVAlign(void);
void CFG_setGameListVAlign(int valign);
// The game lists' three-value Orientation (MENU_ORIENT3_*, MenuStyle_fromOrient3): Horizontal keeps the stored side for
// when the row stands on end again.
void CFG_setGameListOrient3(int v);
// The Home tab's layout (HOME_STYLE_*), Layouts > Home > Layout. An out-of-range value reads as Minimal.
int CFG_getHomeStyle(void);
void CFG_setHomeStyle(int style);
// Effective orientation: Vertical only while the tab or the game lists are Carousel; List and Grid always read
// Horizontal (menustyle_model.h). Of the tabs only Consoles turns: Collections and Tools read Horizontal whatever is
// stored (their stored value is kept, never rewritten).
int CFG_getMenuOrientEffective(int category);
int CFG_getGameListOrientEffective(void);
// Show/hide folder names at root directory.
bool CFG_getShowFolderNamesAtRoot(void);
void CFG_setShowFolderNamesAtRoot(bool show);
// WiFi on/off (if available)
bool CFG_getWifi(void);
void CFG_setWifi(bool on);
// Default view on boot
int CFG_getDefaultView(void);
void CFG_setDefaultView(int view);
// WiFi diagnostic logging on/off
bool CFG_getWifiDiagnostics(void);
void CFG_setWifiDiagnostics(bool on);
// Bluetooth on/off (if available)
bool CFG_getBluetooth(void);
void CFG_setBluetooth(bool on);
// BT diagnostic logging on/off
bool CFG_getBluetoothDiagnostics(void);
void CFG_setBluetoothDiagnostics(bool on);
// BT maximum sample rate to request
int CFG_getBluetoothSamplingrateLimit(void);
void CFG_setBluetoothSamplingrateLimit(int value);
// Sink sample-rate negotiation on/off (audiomon publishes /tmp/nx_audio_sink;
// off = publish 48000 for every sink)
bool CFG_getAudioRateNegotiation(void);
void CFG_setAudioRateNegotiation(bool on);
// NTP on/off
bool CFG_getNTP(void);
// \note this will only apply after reboot, unless you set it through PLAT_setNetworkTimeSync
void CFG_setNTP(bool on);
// Current timezone index in tz database
int CFG_getCurrentTimezone(void);
void CFG_setCurrentTimezone(int index);

// Notification settings
bool CFG_getNotifyManualSave(void);
void CFG_setNotifyManualSave(bool enable);
bool CFG_getNotifyLoad(void);
void CFG_setNotifyLoad(bool enable);
bool CFG_getNotifyScreenshot(void);
void CFG_setNotifyScreenshot(bool enable);
bool CFG_getNotifyAdjustments(void);
void CFG_setNotifyAdjustments(bool enable);
int CFG_getNotifyDuration(void);
void CFG_setNotifyDuration(int seconds);

// RetroAchievements settings
bool CFG_getRAEnable(void);
void CFG_setRAEnable(bool enable);
const char* CFG_getRAUsername(void);
void CFG_setRAUsername(const char* username);
const char* CFG_getRAPassword(void);
void CFG_setRAPassword(const char* password);
bool CFG_getRAHardcoreMode(void);
void CFG_setRAHardcoreMode(bool enable);
const char* CFG_getRAToken(void);
void CFG_setRAToken(const char* token);
bool CFG_getRAAuthenticated(void);
void CFG_setRAAuthenticated(bool authenticated);
bool CFG_getRAShowNotifications(void);
void CFG_setRAShowNotifications(bool show);
int CFG_getRANotificationDuration(void);
void CFG_setRANotificationDuration(int seconds);
int CFG_getRAProgressNotificationDuration(void);
void CFG_setRAProgressNotificationDuration(int seconds);
int CFG_getRAAchievementSortOrder(void);
void CFG_setRAAchievementSortOrder(int sortOrder);

// Keep the device awake (no screen-off / deep sleep) while connected to a
// host as an active USB gadget — a full battery would otherwise let the
// device sleep and drop the data link.
bool CFG_getKeepAwakeUSB(void);
void CFG_setKeepAwakeUSB(bool enable);

// Developer settings
bool CFG_getDisableSleep(void);
void CFG_setDisableSleep(bool disable);
bool CFG_getSSHOnBoot(void);
void CFG_setSSHOnBoot(bool enable);
bool CFG_getDebugLogging(void);
void CFG_setDebugLogging(bool enable);

// Button layout (Nintendo / Xbox) and whether hints show the printed cap.
// Read once at process start by pad.c; both take effect at the next boot.
int CFG_getButtonLayout(void);
void CFG_setButtonLayout(int layout);
bool CFG_getHintLabels(void);
void CFG_setHintLabels(bool physical);


void CFG_sync(void);
// Between begin and end (they nest) the calling thread's setters only change memory; the last end writes the file
// once. Pair them in one function with no return in between, around quick setters only: until then nothing is saved.
void CFG_beginBatch(void);
void CFG_endBatch(void);
// Write now what an open batch on this thread is holding back (the batch stays open): before a power-off, so a value
// still being edited is not lost.
void CFG_flushPending(void);
void CFG_quit(void);

#endif
