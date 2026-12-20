#ifndef GAMELIST_H
#define GAMELIST_H

#include "api.h"
#include "sdl.h"
#include "types.h"
#include "menutabs_model.h"
#include <stdbool.h>

typedef struct {
	int screen;			  // screen to show next (SCREEN_GAMELIST if unchanged)
	int animdir;		  // slide animation requested by this input (ANIM_NONE if none)
	bool folderbgchanged; // request a background layer refresh
} GameListResult;

void GameList_init(bool simple_mode);

// Handle one frame of input for the game list screen.
// `dirty` is the caller's redraw flag; it may already be set by other systems
// (power/status bar) and is also raised here on any visible change.
GameListResult GameList_handleInput(unsigned long now, int currentScreen,
									IndicatorType show_setting, bool* dirty);

// Render the full game list screen (menu bar excluded; caller draws that).
void GameList_render(SDL_Surface* screen, int lastScreen,
					 IndicatorType show_setting, SDL_Surface* blackBG);

// Draw the info band (fade, scroll arrows, the selected row's info text) onto LAYER_OVERLAY (above the
// thumbnail layer). GameList_render draws the band itself; the main loop calls this after a page slide, which clears
// that layer. Draws nothing while the context menu is open.
void GameList_renderInfoLayer(void);
// The main-menu tab whose look the current list takes (MenuTabId), or -1 for a game list (or folder): the current tab
// at the root, or the hidden tab whose list the context menu pushed over it (launcher.c pushTabOverTab), which keeps
// its own tab's layout, slots and tiles. The Games tab (MenuTabs_listsGames) is a game list's look: -1, at the root
// and pushed.
int GameList_lookTab(void);
// The root on screen is the Games tab's: a game list for its look, rows, art, buttons and MENU, a tab root for its
// navigation (the tab row, L1/R1, LEFT/RIGHT) and geometry (the main menu's rows under the tab-less top bar).
bool GameList_gamesRoot(void);
// The all-games list (every console's games, mixed) is on screen however it was reached: the Games tab's root, or its
// list pushed over a tab while the tab is hidden (Home's All games).
bool GameList_allGamesList(void);
// A game list entry's name as its non-List views show it (Minimal, the Grid's name line and title cards, the Carousel's
// and the Stack's captions and title cards): on the all-games list the List row's name, without the console tag; on
// any other its whole label (on Search the tag stays part of the name, where the List row cuts it off and draws it
// grey after the name). The entry's own string, or buf holding the name cut from its label.
const char* GameList_entryName(Entry* e, char* buf, size_t size);
// The current screen's main menu style (MENU_STYLE_*): a root tab's Layouts row, or the game lists' row as it draws
// (MenuStyle_drawnGameList: their Carousel with a cut-out Art type is MENU_STYLE_BACKDROP). Home → MENU_STYLE_LIST
// (Home draws itself).
int GameList_currentStyle(void);
// The current screen's effective orientation (MENU_ORIENT_*), alongside GameList_currentStyle: a root tab's
// orientation row while that tab is Carousel, the game lists' row while they are Carousel, otherwise
// (List, Grid, Home) Horizontal. Vertical draws the stack (stackview.h), on the main menu and in game lists.
int GameList_currentOrientation(void);
// A folder game: an ENTRY_DIR under Roms holding its folder-named .cue/.m3u (stats the disk: cache the answer).
bool GameList_entryIsFolderGame(Entry* entry);
// The selected entry is a game (a ROM or a folder game), so it has a console and info. The folder-game check stats the
// disk, so it is remembered for the selected path of the current list (a reload or another list starts over) instead
// of rerun every frame.
bool GameList_selectedIsGame(const Entry* entry);
// The List rows' text start: the screen's side margin (nx_edge.h NX_EDGE_DP).
int GameList_textX(void);
// The font of a game list's top-row title (its name and place) and of a root's one-tab label: the tab words' (font.hint,
// HINT_LABEL_DP), so the main menu's top row reads at one size. NULL if it failed to open.
TTF_Font* GameList_titleFont(void);
// A game list's top-row name in capitals, as the tab words beside it read (into out, size bytes).
void GameList_titleText(const char* in, char* out, size_t size);
// The List style is on screen (Home's List, a tab's or a game list's; not the Game Switcher's): its rows' text start
// (GameList_textX) is the hint bar's and the tab row's too.
bool GameList_listShown(void);
// Whole rows of the frame's List body (list_body.h), the same at every level: under the top row down to the bottom
// row, the row counted while it shows (Layouts > Button hints).
int GameList_bodyRows(void);
// Home's List: its own bottom row (its pinned tools keep it with the hints hidden).
int GameList_homeRows(void);
// The Game Switcher's List: its own geometry.
int GameList_switcherRows(void);
int GameList_rowCount(void); // the shown List's (the switcher's, Home's, else the body's)
// The list on top is Search's results (Search_open).
bool GameList_isSearch(void);
// What an empty list says: "No results" for Search's, else "Empty folder".
const char* GameList_emptyText(void);
// Scroll-text (marquee) state, driven by the main loop's idle path.
bool GameList_scrollBusy(void);	   // still needs animation/render ticks
bool GameList_pillAnimating(void); // selection pill mid-glide, keep redrawing
bool GameList_artWaiting(void);	   // the List's Consoles art still decoding: keep redrawing until it lands
// a List frame keeps LAYER_OVERLAY as it drew it (its info band redraws only on a change): nextui.c doesn't clear it
bool GameList_keepsOverlay(void);
// the last GameList_render was a List with every row on the GPU: the screen holds nothing between the header (and its
// fade) and the hint bar but, when *row has a height, the selected row's marquee there, so only those rows need
// clearing and uploading while that holds (nextui.c)
bool GameList_listBodyClear(SDL_Rect* row);
bool GameList_scrollIsScrolling(void); // actively scrolling right now
void GameList_scrollTickIdle(void);	   // advance marquee on non-dirty frames
void GameList_clearScroll(void);	   // drop cached scroll state (screen switch/exit)
// A Minimal page's selected name on the List's marquee (one marquee: one page shows at a time), called last on every
// full frame, after every sprite. text NULL (the names moving, the bottom row focused, a context menu up): the
// marquee and its layer cleared. Else the whole name in f (the grown size) at (x, y), w wide, in c on a clear ground:
// false while it holds still (the caller's own sprite of the name shows; `hold`, its texture, is taken down when the
// scroll starts between frames), true once it scrolls (the name's sprite taken down, the strip drawn).
bool GameList_minimalMarquee(const char* text, TTF_Font* f, int x, int y, int w, SDL_Color c, SDL_Texture* hold);
// Build ahead what the current view's next move draws first (Grid, Carousel, Backdrop, Home's Carousel), until
// `deadline` (SDL ticks), with no redraw: the next real frame picks the items up. True while more remains. The main
// loop runs it in a dirty frame's leftover time and in the idle slot.
bool GameList_prefetchIdle(Uint32 deadline);

// Invalidate the folder-background cache so the next render reloads it.
// Call when another screen clears the shared background surface.
void GameList_invalidateBackground(void);
// Bumped whenever a game's art changes on the card (a fetch landing, a delete, a rename, Refresh games), so a picture
// remembered for a row (Home's List art) is looked up again even though the row and its list stayed.
unsigned GameList_listArtEpoch(void);

// The frame's overlay fades over a page's body (the List's and every Minimal page's): `fade` px at its top while
// something lies above it, at its bottom while something lies below, over the body's content (GPU sprites when
// sprites, else blended into the screen); a body reaching into the bottom row's place (the row dropped) dims the
// screen under it.
void GameList_bodyFades(SDL_Surface* screen, int top, int bottom, int fade, bool above, bool below, bool sprites);

// Run an options-menu action selected in the overlay (a MENU_ID_* of menu_items_model.h). Called by nextui.c when
// ContextMenu returns SELECTED.
void GameList_runContextAction(int id);

// Netplay-capable = the entry's owning emu pak ships a "netplay" marker file.
bool GameList_entryNetplayCapable(Entry* entry);

// Home's options menu: the rows `entry` gets in a list (a game's PLAY / ORGANISE / SET UP, a tool's Pin to Home /
// Unpin from Home) plus the page's THIS PAGE. The menu then acts on a copy of `entry`, not on the pins list's row.
// NULL (nothing focused, "Pick a game"): THIS PAGE only.
void GameList_openContextMenuFor(Entry* entry);
// The context menu closed without an action (nextui.c); drops Home's entry copy.
void GameList_contextMenuClosed(void);
// The root's tab switch (L1/R1 and LEFT/RIGHT), for Home's edge moves; GameList_handleInput raises
// folderbgchanged when the tab generation changed.
void GameList_switchTab(int delta, bool* dirty);
// Open a visible tab at the root (Home's "Pick a game" → Consoles), with the same clears as a switch.
void GameList_openTab(MenuTabId id, bool* dirty);
// The tab opened as GameList_openTab, or while it is hidden its list pushed over the current tab (as THIS PAGE's item
// for it) when it has one to push (MenuTabs_pushable); else nothing.
void GameList_openOrPushTab(MenuTabId id, bool* dirty);
// Simple mode: launching Settings asks for the parent PIN (true = go ahead).
bool GameList_settingsPinAllows(Entry* entry);
// A layout setting of the current page changed while it is shown (the Layout panel): the page is laid out again as
// after a Settings change (every view's state reset, the lists re-windowed), the selection kept.
void GameList_layoutChanged(void);

// Background "Fetch while browsing" lifecycle & per-frame tick (autoart.h).
void GameList_autoArtInit(void);
void GameList_autoArtTick(uint32_t now_ms, int currentScreen, bool* dirty);

#endif // GAMELIST_H
