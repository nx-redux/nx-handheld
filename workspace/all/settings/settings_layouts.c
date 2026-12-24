// The Layouts pages: the root page, a page per tab, Top row, Button hints and Game Switcher, and the settings behind
// their rows.

#include "settings_internal.h"
#include "config.h"
#include "defines.h"
#include "layouts_words.h"

static int default_view_values[] = {SCREEN_GAMELIST, SCREEN_GAMESWITCHER};
static const char* default_view_labels[] = {"Content list", "Game Switcher"};
#define DEFAULT_VIEW_COUNT 2

static int switcher_games_values[] = {1, 0};
static const char* switcher_games_labels[] = {"Resumable only", "All recent games"};
#define SWITCHER_GAMES_COUNT 2

/* The Layouts pages' styles, orientations and art: layouts_words.h, shared with the in-menu Layout panel */
static const char* hide_show_labels[] = {"Hide", "Show"};
static const char* switcher_layout_labels[] = {"Full screen", "List"};
static int switcher_layout_values[] = {SWITCHER_LAYOUT_FULL, SWITCHER_LAYOUT_LIST};

/* Layouts: the root page (TABS: one row per tab; EVERY PAGE: Top row, Button hints, Game Switcher, Default view) and
   a page per row. The rows a page shows depend on the settings (sync_layouts_rows): a hidden tab's page keeps only
   Visible (the Games page keeps everything: every game list follows it); a layout's own options follow a group label
   named after it (none for a layout without options); the hint rows show while Button hints is Show. */
SettingsPage layouts_page = {0};
static SettingsPage layouts_home_page;
static SettingsPage layouts_games_page;
static SettingsPage layouts_tab_pages[MENU_CAT_COUNT]; // Consoles, Collections, Tools
static SettingsPage layouts_toprow_page;
static SettingsPage layouts_hints_page;
static SettingsPage layouts_switcher_page;
/* The rows sync_layouts_rows shows and hides */
static SettingItem* games_style_label = NULL; // CAROUSEL / LIST / GRID over the game lists' layout options
static SettingItem* games_orient_item = NULL;
static SettingItem* games_car_art_item = NULL;
static SettingItem* games_backdrop_item = NULL;
static SettingItem* games_list_art_item = NULL;
static SettingItem* games_grid_art_item = NULL;
// CAROUSEL over the Consoles tab's Orientation: the only tab that stands on end
static SettingItem* consoles_carousel_label = NULL;
static SettingItem* consoles_orient_item = NULL;
static SettingItem* consoles_bg_item = NULL; // the Consoles tab's Background: its List and Carousel draw it
// Home's layout options: the label named after the layout (GRID / LIST / CAROUSEL), Grid's Art type, List's List art,
// the Carousel's Orientation, Art type and Backdrop
static SettingItem* home_style_label = NULL;
static SettingItem* home_art_item = NULL;
static SettingItem* home_list_art_item = NULL;
static SettingItem* home_orient_item = NULL;
static SettingItem* home_car_art_item = NULL;
static SettingItem* home_backdrop_item = NULL;

// ============================================
// Layouts callbacks
// ============================================

BOOL_CALLBACKS(show_search_hint, CFG_getShowSearchHint, CFG_setShowSearchHint, CFG_DEFAULT_SHOWSEARCHHINT, 0)
BOOL_CALLBACKS(show_recent_hint, CFG_getShowRecentHint, CFG_setShowRecentHint, CFG_DEFAULT_SHOWRECENTHINT, 0)
BOOL_CALLBACKS(show_netplay_hint, CFG_getShowNetplayHint, CFG_setShowNetplayHint, CFG_DEFAULT_SHOWNETPLAYHINT, 0)

/* A tab's page with the tab hidden keeps only its first row, Visible */
static void show_tab_rows(SettingsPage* page, bool shown) {
	for (int i = 1; i < page->item_count; i++)
		page->items[i].visible = shown ? 1 : 0;
}

static bool layouts_tab_shown(int cat) {
	return cat == MENU_CAT_CONSOLES		 ? CFG_getShowEmulators()
		   : cat == MENU_CAT_COLLECTIONS ? CFG_getShowCollections()
										 : CFG_getShowTools();
}

/* Show each Layouts page's rows for the settings as they are now: a hidden tab's page only Visible; Home's layout label
   named after its layout (GRID, LIST or CAROUSEL; none for Minimal) over Art type for Grid, List art for List, or
   Orientation, Art type and Backdrop for Carousel; the Consoles tab's Orientation and its CAROUSEL label only while it
   is a Carousel; the game lists' layout label named after their layout (CAROUSEL, LIST or GRID; none for Minimal,
   which has no options) over its rows (Orientation, Art type and Backdrop for Carousel, List art for List, Art type for
   Grid); the hint rows while Button hints is Show. Each row sits under the row that shows it and a page's selection is
   a visible index, so a row that appears or disappears under the row being cycled leaves the highlight on that row. */
void sync_layouts_rows(void) {
	if (!layouts_home_page.items)
		return; // the pages are being built
	show_tab_rows(&layouts_home_page, CFG_getShowHome());
	int home_style = CFG_getHomeStyle();
	int home_grid = CFG_getShowHome() && home_style == HOME_STYLE_GRID ? 1 : 0;
	int home_list = CFG_getShowHome() && home_style == HOME_STYLE_LIST ? 1 : 0;
	int home_carousel = CFG_getShowHome() && home_style == HOME_STYLE_CAROUSEL ? 1 : 0;
	if (home_style_label) {
		home_style_label->visible = home_grid || home_list || home_carousel;
		home_style_label->name = home_list ? "List" : home_carousel ? "Carousel"
																	: "Grid";
	}
	if (home_art_item)
		home_art_item->visible = home_grid;
	if (home_list_art_item)
		home_list_art_item->visible = home_list;
	SettingItem* home_carousel_rows[] = {home_orient_item, home_car_art_item, home_backdrop_item};
	for (int i = 0; i < 3; i++)
		if (home_carousel_rows[i])
			home_carousel_rows[i]->visible = home_carousel;

	int style = CFG_getGameListStyle();
	bool list = style == MENU_STYLE_LIST, carousel = style == MENU_STYLE_CAROUSEL, grid = style == MENU_STYLE_GRID;
	if (games_style_label) {
		games_style_label->visible = carousel || list || grid ? 1 : 0;
		games_style_label->name = list ? "List" : grid ? "Grid"
													   : "Carousel";
	}
	SettingItem* games_carousel_rows[] = {games_orient_item, games_car_art_item, games_backdrop_item};
	for (int i = 0; i < 3; i++)
		if (games_carousel_rows[i])
			games_carousel_rows[i]->visible = carousel ? 1 : 0;
	if (games_list_art_item)
		games_list_art_item->visible = list ? 1 : 0;
	if (games_grid_art_item)
		games_grid_art_item->visible = grid ? 1 : 0;

	for (int c = 0; c < MENU_CAT_COUNT; c++)
		show_tab_rows(&layouts_tab_pages[c], layouts_tab_shown(c));
	bool consoles_carousel =
		layouts_tab_shown(MENU_CAT_CONSOLES) && MenuStyle_mainMenuHasOrient(CFG_getMenuStyle(MENU_CAT_CONSOLES));
	if (consoles_carousel_label)
		consoles_carousel_label->visible = consoles_carousel ? 1 : 0;
	if (consoles_orient_item)
		consoles_orient_item->visible = consoles_carousel ? 1 : 0;
	if (consoles_bg_item) {
		// the controller, background or nothing: only the List and the Carousel draw it (Grid and Minimal don't)
		int st = CFG_getMenuStyle(MENU_CAT_CONSOLES);
		consoles_bg_item->visible =
			layouts_tab_shown(MENU_CAT_CONSOLES) && (st == MENU_STYLE_LIST || st == MENU_STYLE_CAROUSEL) ? 1 : 0;
	}

	for (int i = 1; i < layouts_hints_page.item_count; i++)
		layouts_hints_page.items[i].visible = CFG_getButtonHints() ? 1 : 0;

	/* No scroll fix-up for rows that went: the Settings rows scroll by pixels and clamp the scroll to the page's
	   height every frame (SR_keepInView), so a page never ends past its last row. */
}

/* The label of a stored value (the first label when it isn't one of the values) */
static const char* label_for(const char** labels, const int* values, int count, int v) {
	for (int i = 0; i < count; i++)
		if (values[i] == v)
			return labels[i];
	return labels[0];
}

/* The Layouts rows' summaries: a tab's layout, or Hidden */
static const char* summary_home(void) {
	return CFG_getShowHome() ? label_for(home_style_labels, home_style_values, HOME_STYLE_COUNT, CFG_getHomeStyle())
							 : "Hidden";
}
static const char* summary_games(void) {
	return CFG_getShowGames() ? label_for(game_list_style_labels, game_list_style_values, MENUSTYLE_GAMELIST_COUNT,
										  CFG_getGameListStyle())
							  : "Hidden";
}
static const char* summary_tab(int cat) {
	return layouts_tab_shown(cat) ? label_for(menu_style_labels, menu_style_values, MENUSTYLE_MAIN_COUNT,
											  CFG_getMenuStyle(cat))
								  : "Hidden";
}
static const char* summary_consoles(void) {
	return summary_tab(MENU_CAT_CONSOLES);
}
static const char* summary_collections(void) {
	return summary_tab(MENU_CAT_COLLECTIONS);
}
static const char* summary_tools(void) {
	return summary_tab(MENU_CAT_TOOLS);
}
/* Top row: Show when its rows all show, Hide when none does, else Custom */
static const char* summary_top_row(void) {
	bool tabs = CFG_getTabsShow(), name = CFG_getTabName();
	if (tabs != name)
		return "Custom";
	return tabs ? "Show" : "Hide";
}
static const char* summary_button_hints(void) {
	return CFG_getButtonHints() ? "Show" : "Hide";
}
static const char* summary_switcher(void) {
	return label_for(switcher_layout_labels, switcher_layout_values, SWITCHER_LAYOUT_COUNT, CFG_getSwitcherLayout());
}

/* Main menu tab styles, getter/setter/reset triples per category */
#define MENU_STYLE_CALLBACKS(_name, _cat)                        \
	static int get_menu_style_##_name(void) {                    \
		return CFG_getMenuStyle(_cat);                           \
	}                                                            \
	static void set_menu_style_##_name(int v) {                  \
		CFG_setMenuStyle(_cat, v);                               \
		sync_layouts_rows();                                     \
	}                                                            \
	static void reset_menu_style_##_name(void) {                 \
		CFG_setMenuStyle(_cat, CFG_DEFAULT_MENUSTYLE_FOR(_cat)); \
		sync_layouts_rows();                                     \
	}
MENU_STYLE_CALLBACKS(consoles, MENU_CAT_CONSOLES)
MENU_STYLE_CALLBACKS(collections, MENU_CAT_COLLECTIONS)
MENU_STYLE_CALLBACKS(tools, MENU_CAT_TOOLS)

/* The Consoles tab's Orientation: Collections and Tools never stand on end */
static int get_menu_orient_consoles(void) {
	return CFG_getMenuOrient(MENU_CAT_CONSOLES);
}
static void set_menu_orient_consoles(int v) {
	CFG_setMenuOrient(MENU_CAT_CONSOLES, v);
}
static void reset_menu_orient_consoles(void) {
	CFG_setMenuOrient(MENU_CAT_CONSOLES, CFG_DEFAULT_MENUORIENT);
}

/* Game list style and orientation */
static int get_game_list_style(void) {
	return CFG_getGameListStyle();
}
static void set_game_list_style(int v) {
	CFG_setGameListStyle(v);
	sync_layouts_rows();
}
static void reset_game_list_style(void) {
	CFG_setGameListStyle(CFG_DEFAULT_GAMELISTSTYLE);
	sync_layouts_rows();
}
/* Orientation (Horizontal, Vertical left, Vertical right): stored as the orientation and the vertical alignment */
static int get_game_list_orient3(void) {
	return MenuStyle_orient3(CFG_getGameListOrient(), CFG_getGameListVAlign());
}
static void set_game_list_orient3(int v) {
	CFG_setGameListOrient3(v);
}
static void reset_game_list_orient3(void) {
	CFG_setGameListOrient(CFG_DEFAULT_GAMELISTORIENT);
	CFG_setGameListVAlign(CFG_DEFAULT_GAMELISTVALIGN);
}
VALUE_CALLBACKS(list_art, CFG_getGameListArt, CFG_setGameListArt, CFG_DEFAULT_GAMELISTART)
VALUE_CALLBACKS(game_list_grid_art, CFG_getGameListGridArt, CFG_setGameListGridArt, CFG_DEFAULT_GAMELISTGRIDART)
VALUE_CALLBACKS(car_art, CFG_getCarouselArt, CFG_setCarouselArt, CFG_DEFAULT_CAROUSELART)
BOOL_CALLBACKS(show_tools, CFG_getShowTools, CFG_setShowTools, CFG_DEFAULT_SHOWTOOLS, 1)
BOOL_CALLBACKS(show_home, CFG_getShowHome, CFG_setShowHome, CFG_DEFAULT_SHOWHOME, 1)
BOOL_CALLBACKS(show_games, CFG_getShowGames, CFG_setShowGames, CFG_DEFAULT_SHOWGAMES, 0)
BOOL_CALLBACKS(show_collections, CFG_getShowCollections, CFG_setShowCollections, CFG_DEFAULT_SHOWCOLLECTIONS, 1)
BOOL_CALLBACKS(show_emulators, CFG_getShowEmulators, CFG_setShowEmulators, CFG_DEFAULT_SHOWEMULATORS, 1)
BOOL_CALLBACKS(tabs_show, CFG_getTabsShow, CFG_setTabsShow, CFG_DEFAULT_TABSSHOW, 0)
BOOL_CALLBACKS(tab_name, CFG_getTabName, CFG_setTabName, CFG_DEFAULT_TABNAME, 0)
BOOL_CALLBACKS(button_hints, CFG_getButtonHints, CFG_setButtonHints, CFG_DEFAULT_BUTTONHINTS, 1)
BOOL_CALLBACKS(title_name, CFG_getTitleName, CFG_setTitleName, CFG_DEFAULT_TITLENAME, 0)
BOOL_CALLBACKS(title_count, CFG_getTitleCount, CFG_setTitleCount, CFG_DEFAULT_TITLECOUNT, 0)
BOOL_CALLBACKS(title_console, CFG_getTitleConsole, CFG_setTitleConsole, CFG_DEFAULT_TITLECONSOLE, 0)
BOOL_CALLBACKS(game_list_backdrop, CFG_getGameListBackdrop, CFG_setGameListBackdrop, CFG_DEFAULT_GAMELISTBACKDROP, 0)
BOOL_CALLBACKS(home_backdrop, CFG_getHomeCarouselBackdrop, CFG_setHomeCarouselBackdrop,
			   CFG_DEFAULT_HOMECAROUSELBACKDROP, 0)
BOOL_CALLBACKS(home_title_console, CFG_getHomeTitleConsole, CFG_setHomeTitleConsole, CFG_DEFAULT_HOMETITLECONSOLE, 0)

/* Per-page PAGE TITLE toggles (Name, Count) */
static int get_home_title_name(void) {
	return CFG_getTitlePageName(TITLE_PAGE_HOME) ? 1 : 0;
}
static void set_home_title_name(int v) {
	CFG_setTitlePageName(TITLE_PAGE_HOME, v != 0);
}
static void reset_home_title_name(void) {
	CFG_setTitlePageName(TITLE_PAGE_HOME, CFG_DEFAULT_TITLENAME);
}
#define TITLE_PAGE_CALLBACKS(_id, _page)                                     \
	static int get_##_id##_name(void) {                                      \
		return CFG_getTitlePageName(_page) ? 1 : 0;                          \
	}                                                                        \
	static void set_##_id##_name(int v) {                                    \
		CFG_setTitlePageName(_page, v != 0);                                 \
	}                                                                        \
	static void reset_##_id##_name(void) {                                   \
		CFG_setTitlePageName(_page, CFG_DEFAULT_TITLENAME);                  \
	}                                                                        \
	static int get_##_id##_count(void) {                                     \
		return CFG_getTitlePageCount(_page) ? 1 : 0;                         \
	}                                                                        \
	static void set_##_id##_count(int v) {                                   \
		CFG_setTitlePageCount(_page, v != 0);                                \
	}                                                                        \
	static void reset_##_id##_count(void) {                                  \
		CFG_setTitlePageCount(_page, CFG_DEFAULT_TITLEPAGECOUNT_FOR(_page)); \
	}
TITLE_PAGE_CALLBACKS(consoles_title, TITLE_PAGE_CONSOLES)
TITLE_PAGE_CALLBACKS(collections_title, TITLE_PAGE_COLLECTIONS)
TITLE_PAGE_CALLBACKS(tools_title, TITLE_PAGE_TOOLS)
BOOL_CALLBACKS(home_stats, CFG_getHomeStats, CFG_setHomeStats, CFG_DEFAULT_HOMESTATS, 0)

/* A page's INFO toggles (Achievements, Play time) */
#define INFO_CALLBACKS(_name, _page)                  \
	static int get_##_name##_ach(void) {              \
		return CFG_getInfoAch(_page) ? 1 : 0;         \
	}                                                 \
	static void set_##_name##_ach(int v) {            \
		CFG_setInfoAch(_page, v != 0);                \
	}                                                 \
	static void reset_##_name##_ach(void) {           \
		CFG_setInfoAch(_page, CFG_DEFAULT_INFOACH);   \
	}                                                 \
	static int get_##_name##_time(void) {             \
		return CFG_getInfoTime(_page) ? 1 : 0;        \
	}                                                 \
	static void set_##_name##_time(int v) {           \
		CFG_setInfoTime(_page, v != 0);               \
	}                                                 \
	static void reset_##_name##_time(void) {          \
		CFG_setInfoTime(_page, CFG_DEFAULT_INFOTIME); \
	}
INFO_CALLBACKS(home_info, INFO_PAGE_HOME)
INFO_CALLBACKS(games_info, INFO_PAGE_GAMES)
INFO_CALLBACKS(switcher_info, INFO_PAGE_SWITCHER)

#define INFO_DETAILS_CALLBACKS(_name, _page)                \
	static int get_##_name##_details(void) {                \
		return CFG_getInfoDetails(_page) ? 1 : 0;           \
	}                                                       \
	static void set_##_name##_details(int v) {              \
		CFG_setInfoDetails(_page, v != 0);                  \
	}                                                       \
	static void reset_##_name##_details(void) {             \
		CFG_setInfoDetails(_page, CFG_DEFAULT_INFODETAILS); \
	}
INFO_DETAILS_CALLBACKS(home_info, INFO_PAGE_HOME)
INFO_DETAILS_CALLBACKS(games_info, INFO_PAGE_GAMES)

/* Home layout */
static int get_home_style(void) {
	return CFG_getHomeStyle();
}
static void set_home_style(int v) {
	CFG_setHomeStyle(v);
	sync_layouts_rows();
}
static void reset_home_style(void) {
	CFG_setHomeStyle(CFG_DEFAULT_HOMESTYLE);
	sync_layouts_rows();
}
VALUE_CALLBACKS(home_art, CFG_getHomeGridArt, CFG_setHomeGridArt, CFG_DEFAULT_HOMEGRIDART)
VALUE_CALLBACKS(home_list_art, CFG_getHomeListArt, CFG_setHomeListArt, CFG_DEFAULT_HOMELISTART)
VALUE_CALLBACKS(home_car_art, CFG_getHomeCarouselArt, CFG_setHomeCarouselArt, CFG_DEFAULT_HOMECAROUSELART)
/* Home Carousel's Orientation (Horizontal, Vertical left, Vertical right): stored as the orientation and the vertical
   alignment */
static int get_home_orient3(void) {
	return CFG_getHomeOrient3();
}
static void set_home_orient3(int v) {
	CFG_setHomeOrient3(v);
}
static void reset_home_orient3(void) {
	CFG_setHomeOrient3(MENU_ORIENT3_VLEFT); // the side back to Left: Horizontal alone keeps the stored side
	CFG_setHomeOrient3(MENU_ORIENT3_HORIZONTAL);
}

/* Home's shelves, one Show / Hide row each */
#define HOME_SHELF_CALLBACKS(_name, _shelf)              \
	static int get_##_name(void) {                       \
		return CFG_getHomeShelf(_shelf) ? 1 : 0;         \
	}                                                    \
	static void set_##_name(int v) {                     \
		CFG_setHomeShelf(_shelf, v != 0);                \
	}                                                    \
	static void reset_##_name(void) {                    \
		CFG_setHomeShelf(_shelf, CFG_DEFAULT_HOMESHELF); \
	}
HOME_SHELF_CALLBACKS(shelf_most_played, HOME_SHELF_MOST_PLAYED)
HOME_SHELF_CALLBACKS(shelf_not_started, HOME_SHELF_NOT_STARTED)
HOME_SHELF_CALLBACKS(shelf_pick_up, HOME_SHELF_PICK_UP)

/* Consoles background: what draws behind the Consoles tab */
static const char* console_art_labels[] = {"Controller", "Background", "None"};
static int console_art_values[] = {CONSOLE_ART_CONTROLLER, CONSOLE_ART_BACKGROUND, CONSOLE_ART_NONE};
VALUE_CALLBACKS(console_art, CFG_getConsoleArt, CFG_setConsoleArt, CFG_DEFAULT_CONSOLEART)

/* Game Switcher layout */
VALUE_CALLBACKS(switcher_layout, CFG_getSwitcherLayout, CFG_setSwitcherLayout, CFG_DEFAULT_SWITCHERLAYOUT)

VALUE_CALLBACKS(default_view, CFG_getDefaultView, CFG_setDefaultView, CFG_DEFAULT_VIEW)
BOOL_CALLBACKS(switcher_resumable_only, CFG_getGameSwitcherResumableOnly, CFG_setGameSwitcherResumableOnly,
			   CFG_DEFAULT_GAMESWITCHERRESUMABLEONLY, 0)

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_LAYOUTS_ITEMS 14	 // the root: 12 rows
#define MAX_LAYOUTS_SUB_ITEMS 22 // a Layouts page's rows (the Home page has the most: 20)

static SettingItem layouts_items[MAX_LAYOUTS_ITEMS];
static SettingItem layouts_home_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_games_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_tab_items[MENU_CAT_COUNT][MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_toprow_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_hints_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_switcher_items[MAX_LAYOUTS_SUB_ITEMS];

// ============================================
// Reset button callbacks
// ============================================

// Reset Layouts: every row of the root page and of each page under it. Defaults can show or hide rows (a tab's rows,
// a layout's options) above a page's selected row, so each page's highlight is kept on the same item (on the root,
// the "Reset to defaults" row) by re-mapping it to its new visible index. When the reset hides that row, the highlight
// goes to the nearest selectable row above it, never a group label (the page's first selectable row if none).
static SettingsPage* const layouts_all_pages[] = {
	&layouts_page, &layouts_home_page, &layouts_games_page, &layouts_tab_pages[MENU_CAT_CONSOLES],
	&layouts_tab_pages[MENU_CAT_COLLECTIONS], &layouts_tab_pages[MENU_CAT_TOOLS], &layouts_toprow_page,
	&layouts_hints_page, &layouts_switcher_page};
#define LAYOUTS_PAGE_COUNT ((int)(sizeof(layouts_all_pages) / sizeof(layouts_all_pages[0])))

static void reset_layouts_items(void) {
	SettingItem* sel[LAYOUTS_PAGE_COUNT];
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++)
		sel[p] = settings_page_visible_item(layouts_all_pages[p], layouts_all_pages[p]->selected);
	CFG_beginBatch();
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++)
		settings_page_reset_all(layouts_all_pages[p]); // style, tab and hint resets re-sync the rows they show
	CFG_endBatch();
	sync_layouts_rows();
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++) {
		SettingsPage* page = layouts_all_pages[p];
		if (sel[p]) {
			int vis = -1;
			for (int actual = (int)(sel[p] - page->items); actual >= 0 && vis < 0; actual--)
				if (page->items[actual].type != ITEM_SECTION)
					vis = settings_page_actual_to_visible(page, actual);
			page->selected = vis >= 0 ? vis : 0;
			settings_page_settle(page);
		}
		// rows came and went: the old window could now end past the last row (an empty slot under it). From the top,
		// the list's own scroll (UI_scrollKeepClear) brings the highlight into view, a row clear of the bottom fade,
		// never past the last row.
		page->scroll = 0;
	}
}
static void reset_layouts_page(void) {
	if (!confirm_reset_page())
		return;
	reset_layouts_items();
}

// ============================================
// Build the pages
// ============================================

void build_layouts_pages(void) {
	int idx;

	// ============================
	// Layouts pages (main page category)
	// ============================
	// One page per tab, then the pages for every page (Top row, Button hints, Game Switcher). A changes a row by
	// its control (a switch flips, others edit or pick: SR_padA). A page's rows show and hide with the settings
	// (sync_layouts_rows, run once the pages are built).
#define LAYOUTS_ROW(_items, _label, _desc, _labels, _count, _values, _get, _set, _reset) \
	_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(_label, _desc, _labels, _count, _values, _get, _set, _reset)
#define LAYOUTS_SHOW_ROW(_items, _label, _desc, _name) \
	LAYOUTS_ROW(_items, _label, _desc, hide_show_labels, 2, on_off_values, get_##_name, set_##_name, reset_##_name)
#define LAYOUTS_LABEL(_items, _label) (_items[idx++] = (SettingItem)ITEM_SECTION_INIT(_label))
	// the row just added keeps its description for the X help card only (none under it)
#define LAYOUTS_HELP_ONLY(_items) (_items[idx - 1].desc_in_help = 1)
	// the row just added: its short description, under it when the whole one doesn't fit
#define LAYOUTS_SHORT(_items, _text) (_items[idx - 1].desc_short = (_text))
	// the Carousel's Art type and Backdrop rows, the game lists' and Home's alike
#define CAR_ART_DESC                                                                                                    \
	"What each game shows in the Carousel. 2D box art, Wheel and Mix come from Artwork Manager > Settings; Square and " \
	"Landscape show the screenshot, Portrait the 2D box art."
#define CAR_ART_SHORT "What each game shows."
#define BACKDROP_DESC "The selected game's picture behind the Carousel."

	// Home: Visible, Layout; the layout's label (GRID with Art type, LIST with List art, CAROUSEL with Orientation, Art
	// type and Backdrop); SHELVES; PAGE TITLE; INFO
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_home_items, "Visible", "Show the Home tab. It still shows when no other tab does.",
					 show_home);
	LAYOUTS_ROW(
		layouts_home_items, "Layout",
		"List: Continue, your games and shelves in one list. Grid: Continue, this month's cards, your games and shelves. Carousel: your games and shelves in a row, tools below. Minimal: Continue, your games and shelves as big names.",
		home_style_labels, HOME_STYLE_COUNT, home_style_values, get_home_style, set_home_style, reset_home_style);
	LAYOUTS_HELP_ONLY(layouts_home_items);
	home_style_label = &layouts_home_items[idx];
	LAYOUTS_LABEL(layouts_home_items, "Grid"); // named after the layout (sync_layouts_rows)
	home_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Art type", "The games' pictures on Grid: Square, or Landscape, twice as wide.",
				home_art_labels, HOME_GRID_ART_COUNT, home_art_values, get_home_art, set_home_art, reset_home_art);
	home_list_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "List art",
				"The picture behind Home's List. Mix, 2D box art and Wheel come from Artwork Manager > Settings. None "
				"shows a plain list with no picture or background.",
				list_art_labels, GAME_LIST_ART_COUNT, list_art_values, get_home_list_art, set_home_list_art,
				reset_home_list_art);
	LAYOUTS_SHORT(layouts_home_items, "The picture behind Home's List.");
	home_orient_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Orientation",
				"Whether the row runs across, or stands on end at the left or the right.", orient3_labels,
				MENU_ORIENT3_COUNT, orient3_values, get_home_orient3, set_home_orient3, reset_home_orient3);
	LAYOUTS_SHORT(layouts_home_items, "Which way the row runs.");
	home_car_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Art type", CAR_ART_DESC, car_art_labels, CAROUSEL_ART_COUNT, car_art_values,
				get_home_car_art, set_home_car_art, reset_home_car_art);
	LAYOUTS_SHORT(layouts_home_items, CAR_ART_SHORT);
	home_backdrop_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Backdrop", BACKDROP_DESC, backdrop_labels, 2, backdrop_values, get_home_backdrop,
				set_home_backdrop, reset_home_backdrop);
	LAYOUTS_LABEL(layouts_home_items, "Shelves");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Most played", "The games you played longest, after the pinned games.",
					 shelf_most_played);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Not started", "Games you have never played, a new few each day.",
					 shelf_not_started);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Pick up again", "Games you played a lot but not in the last two weeks.",
					 shelf_pick_up);
	LAYOUTS_LABEL(layouts_home_items, "Page title");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Console",
					 "The selected game's console on Home, over its name on Carousel and before its reason on Grid.",
					 home_title_console);
	LAYOUTS_SHORT(layouts_home_items, "The selected game's console on Home.");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Name", "The selected item's name on Home.", home_title_name);
	LAYOUTS_LABEL(layouts_home_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Details", "A game's genre, year and publisher on Home.", home_info_details);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Achievements", "A game's achievements on Home.", home_info_ach);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Play time", "A game's play time on Home.", home_info_time);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Stats", "This month's play: the two cards on Grid and Carousel.",
					 home_stats);
	init_page(&layouts_home_page, "Layouts | Home", layouts_home_items, idx, 0);

	// Games: Visible, Layout; the layout's options under its name; PAGE TITLE; INFO. Hidden, only the tab goes: every
	// console's and collection's game list still follows the rows.
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_games_items, "Visible",
					 "Show the Games tab, every game in one list. Game lists keep the rows below.", show_games);
	LAYOUTS_SHORT(layouts_games_items, "Show the Games tab.");
	LAYOUTS_ROW(layouts_games_items, "Layout", "Also every console's and collection's game list.",
				game_list_style_labels, MENUSTYLE_GAMELIST_COUNT, game_list_style_values, get_game_list_style,
				set_game_list_style, reset_game_list_style);
	LAYOUTS_HELP_ONLY(layouts_games_items);
	layouts_games_items[idx - 1].segments = 1; // its four layouts side by side, as Home's
	games_style_label = &layouts_games_items[idx];
	LAYOUTS_LABEL(layouts_games_items, "Carousel"); // named after the layout (sync_layouts_rows)
	games_orient_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Orientation",
				"Whether the row runs across, or stands on end at the left or the right.", orient3_labels,
				MENU_ORIENT3_COUNT, orient3_values, get_game_list_orient3, set_game_list_orient3,
				reset_game_list_orient3);
	LAYOUTS_SHORT(layouts_games_items, "Which way the row runs.");
	games_car_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Art type", CAR_ART_DESC, car_art_labels, CAROUSEL_ART_COUNT, car_art_values,
				get_car_art, set_car_art, reset_car_art);
	LAYOUTS_SHORT(layouts_games_items, CAR_ART_SHORT);
	games_backdrop_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Backdrop", BACKDROP_DESC, backdrop_labels, 2, backdrop_values,
				get_game_list_backdrop, set_game_list_backdrop, reset_game_list_backdrop);
	games_list_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "List art",
				"The picture behind the List. Mix, 2D box art and Wheel come from Artwork Manager > Settings. None "
				"shows a plain list with no picture or background.",
				list_art_labels, GAME_LIST_ART_COUNT, list_art_values, get_list_art, set_list_art, reset_list_art);
	LAYOUTS_SHORT(layouts_games_items, "The picture behind the List.");
	games_grid_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Art type", "The games' pictures on Grid: Square, or Landscape, twice as wide.",
				home_art_labels, HOME_GRID_ART_COUNT, home_art_values, get_game_list_grid_art, set_game_list_grid_art,
				reset_game_list_grid_art);
	LAYOUTS_LABEL(layouts_games_items, "Page title");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Console",
					 "The selected game's console on the Games tab, and a console's name over its game list.",
					 title_console);
	LAYOUTS_SHORT(layouts_games_items, "The game's console on Games and console lists.");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Name", "The selected game's name on the Games tab and game lists.",
					 title_name);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Count",
					 "The selection's place in its list, as in 3 / 15: the game lists and the Game Switcher.",
					 title_count);
	LAYOUTS_LABEL(layouts_games_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Details", "A game's genre, year and publisher in the game lists.",
					 games_info_details);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Achievements", "A game's achievements in the game lists.", games_info_ach);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Play time", "A game's play time in the game lists.", games_info_time);
	init_page(&layouts_games_page, "Layouts | Games", layouts_games_items, idx, 0);

	// Consoles, Collections, Tools: Visible, Layout; the Consoles' CAROUSEL: Orientation, then its Background (no label)
	{
		static const struct {
			int cat;
			const char* title;
			const char* visible_desc;
			const char* layout_desc;
			int (*get_style)(void);
			void (*set_style)(int);
			void (*reset_style)(void);
		} tabs[] = {
			{MENU_CAT_CONSOLES, "Layouts | Consoles", "Show the Consoles tab.", "How the Consoles tab draws.",
			 get_menu_style_consoles, set_menu_style_consoles, reset_menu_style_consoles},
			{MENU_CAT_COLLECTIONS, "Layouts | Collections", "Show the Collections tab.",
			 "How the Collections tab draws.", get_menu_style_collections, set_menu_style_collections,
			 reset_menu_style_collections},
			{MENU_CAT_TOOLS, "Layouts | Tools", "Show the Tools tab.", "How the Tools tab draws.", get_menu_style_tools,
			 set_menu_style_tools, reset_menu_style_tools},
		};
		for (int t = 0; t < (int)(sizeof(tabs) / sizeof(tabs[0])); t++) {
			int c = tabs[t].cat;
			SettingItem* items = layouts_tab_items[c];
			idx = 0;
			if (c == MENU_CAT_CONSOLES)
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_emulators);
			else if (c == MENU_CAT_COLLECTIONS)
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_collections);
			else
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_tools);
			LAYOUTS_ROW(items, "Layout", tabs[t].layout_desc, menu_style_labels, MENUSTYLE_MAIN_COUNT,
						menu_style_values, tabs[t].get_style, tabs[t].set_style, tabs[t].reset_style);
			LAYOUTS_HELP_ONLY(items);
			if (c == MENU_CAT_CONSOLES) {
				consoles_carousel_label = &items[idx];
				LAYOUTS_LABEL(items, "Carousel");
				consoles_orient_item = &items[idx];
				LAYOUTS_ROW(items, "Orientation", "Whether the Consoles carousel runs across or down.", orient_labels,
							MENU_ORIENT_COUNT, orient_values, get_menu_orient_consoles, set_menu_orient_consoles,
							reset_menu_orient_consoles);
				LAYOUTS_HELP_ONLY(items);
				consoles_bg_item = &items[idx];
				LAYOUTS_ROW(items, "Background",
							"What shows with the Consoles tab: each console's controller, your own background "
							"pictures (bg.png), or nothing.",
							console_art_labels, CONSOLE_ART_COUNT, console_art_values, get_console_art,
							set_console_art, reset_console_art);
				LAYOUTS_HELP_ONLY(items);
			}
			LAYOUTS_LABEL(items, "Page title");
			if (c == MENU_CAT_CONSOLES) {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected console's name on the tab.", consoles_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "A console's game count on the tab.", consoles_title_count);
			} else if (c == MENU_CAT_COLLECTIONS) {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected collection's name on the tab.", collections_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "A collection's game count on the tab.", collections_title_count);
			} else {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected tool's name on the tab.", tools_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "The selection's place in the list, as in 3 / 15.", tools_title_count);
			}
			init_page(&layouts_tab_pages[c], tabs[t].title, items, idx, 0);
		}
	}

	// Top row: Tabs, Tab name
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_toprow_items, "Tabs",
					 "The tab names in the top row. Hidden, L1/R1 still switch tabs.", tabs_show);
	LAYOUTS_SHORT(layouts_toprow_items, "The tab names in the top row.");
	LAYOUTS_SHOW_ROW(layouts_toprow_items, "Tab name",
					 "The current tab's name while tabs are hidden or only one tab shows, and a collection's or "
					 "pushed list's name. Hidden leaves the top row with status icons alone.",
					 tab_name);
	LAYOUTS_SHORT(layouts_toprow_items, "The current tab's or list's name in the top row.");
	init_page(&layouts_toprow_page, "Layouts | Top row", layouts_toprow_items, idx, 0);

	// Button hints: Button hints, then its hints under it while it shows
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Button hints",
					 "The button hints at the bottom. Hidden, a List shows a game's info there.", button_hints);
	LAYOUTS_SHORT(layouts_hints_items, "The button hints at the bottom.");
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Recent hint", "The SELECT recent games hint on the main menu.",
					 show_recent_hint);
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Search hint", "The START search hint on the main menu.", show_search_hint);
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Netplay hint", "The Y netplay hint in game lists and search.",
					 show_netplay_hint);
	for (int i = 1; i < idx; i++)
		layouts_hints_items[i].indent = 1;
	init_page(&layouts_hints_page, "Layouts | Button hints", layouts_hints_items, idx, 0);

	// Game Switcher: Layout, Games; INFO
	idx = 0;
	LAYOUTS_ROW(layouts_switcher_items, "Layout",
				"Full screen: one game's resume frame at a time. List: the recent games as a list, the selected "
				"one's resume frame behind it.",
				switcher_layout_labels, SWITCHER_LAYOUT_COUNT, switcher_layout_values, get_switcher_layout,
				set_switcher_layout, reset_switcher_layout);
	LAYOUTS_SHORT(layouts_switcher_items, "How the Game Switcher shows your games.");
	LAYOUTS_ROW(layouts_switcher_items, "Games", "Which recently played games appear in the Game Switcher.",
				switcher_games_labels, SWITCHER_GAMES_COUNT, switcher_games_values, get_switcher_resumable_only,
				set_switcher_resumable_only, reset_switcher_resumable_only);
	LAYOUTS_LABEL(layouts_switcher_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_switcher_items, "Achievements", "A game's achievements in the Game Switcher.",
					 switcher_info_ach);
	LAYOUTS_SHOW_ROW(layouts_switcher_items, "Play time", "A game's play time in the Game Switcher.",
					 switcher_info_time);
	init_page(&layouts_switcher_page, "Layouts | Game Switcher", layouts_switcher_items, idx, 0);

	// The root: TABS, a row per tab with its layout (or Hidden); EVERY PAGE; Default view; Reset to defaults
	idx = 0;
#define LAYOUTS_PAGE_ROW(_label, _desc, _page, _summary)                                    \
	do {                                                                                    \
		layouts_items[idx] = (SettingItem)ITEM_SUBMENU_INIT(_label, _desc, _page);          \
		layouts_items[idx++].get_display = _summary; /* the page's summary, as its value */ \
	} while (0)
	LAYOUTS_LABEL(layouts_items, "Tabs");
	// the tabs: their names only
	LAYOUTS_PAGE_ROW("Home", "", &layouts_home_page, summary_home);
	LAYOUTS_PAGE_ROW("Games", "", &layouts_games_page, summary_games);
	LAYOUTS_PAGE_ROW("Consoles", "", &layouts_tab_pages[MENU_CAT_CONSOLES], summary_consoles);
	LAYOUTS_PAGE_ROW("Collections", "", &layouts_tab_pages[MENU_CAT_COLLECTIONS], summary_collections);
	LAYOUTS_PAGE_ROW("Tools", "", &layouts_tab_pages[MENU_CAT_TOOLS], summary_tools);
	LAYOUTS_LABEL(layouts_items, "Every page");
	LAYOUTS_PAGE_ROW("Top row", "The tab names and the current tab's name.", &layouts_toprow_page, summary_top_row);
	LAYOUTS_PAGE_ROW("Button hints", "The button hints at the bottom and which ones show.", &layouts_hints_page,
					 summary_button_hints);
	LAYOUTS_PAGE_ROW("Game Switcher", "How the Game Switcher draws and what it shows.", &layouts_switcher_page,
					 summary_switcher);
	LAYOUTS_ROW(layouts_items, "Default view", "The initial view to show on boot.", default_view_labels,
				DEFAULT_VIEW_COUNT, default_view_values, get_default_view, set_default_view, reset_default_view);
	layouts_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets every option in Layouts, on all its pages, to its default value.",
		reset_layouts_page);
	init_page(&layouts_page, "Settings | Layouts", layouts_items, idx, 0);
#undef LAYOUTS_PAGE_ROW
#undef LAYOUTS_LABEL
#undef LAYOUTS_HELP_ONLY
#undef LAYOUTS_SHORT
#undef CAR_ART_DESC
#undef CAR_ART_SHORT
#undef BACKDROP_DESC
#undef LAYOUTS_SHOW_ROW
#undef LAYOUTS_ROW
	sync_layouts_rows();
}

// Every Layouts page's rows read their settings again
void sync_layouts_pages(void) {
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++)
		sync_page_items(layouts_all_pages[p]);
}
