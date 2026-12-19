#ifndef MENUSTYLE_MODEL_H
#define MENUSTYLE_MODEL_H

// Main menu tab and game list layout styles, their defaults and how a stored value reads.
// Also the Carousel orientation (Horizontal or Vertical) and its effective value per style, and the Carousel's Art type
// and Backdrop with how a settings file without them reads.
// Pure (no SDL, no settings file) so the mapping is host-tested (tests/test_menustyle.c).

#include <stdbool.h>

// Main menu tab and game list layout styles. The values are stored in minuisettings.txt, so never renumber.
enum { MENU_STYLE_LIST = 0,
	   MENU_STYLE_GRID,
	   MENU_STYLE_CAROUSEL,
	   MENU_STYLE_BACKDROP, // only drawn: a game-list Carousel with a cut-out art (MenuStyle_drawnGameList); stored,
							// it reads as Carousel
	   MENU_STYLE_MINIMAL,	// just the names (Home's Minimal, minview.c)
	   MENU_STYLE_COUNT };

// Main-menu tabs (Consoles, Collections, Tools) choose List, Grid, Carousel or Minimal (the Layouts row's options).
#define MENUSTYLE_MAIN_COUNT 4
#define MENUSTYLE_MAIN_DEFAULT MENU_STYLE_CAROUSEL
// Game lists choose the same four; the Carousel's Art type decides whether it draws cards or cut-outs.
#define MENUSTYLE_GAMELIST_COUNT MENUSTYLE_MAIN_COUNT
#define MENUSTYLE_GAMELIST_DEFAULT MENU_STYLE_CAROUSEL

// The value to store for a main-menu tab: an out-of-range value becomes the default. A Backdrop (3) is kept as
// written, so a file from an older build is left alone; MenuStyle_mainMenu reads it as Carousel.
static inline int MenuStyle_storeMainMenu(int style) {
	if (style < MENU_STYLE_LIST || style >= MENU_STYLE_COUNT)
		return MENUSTYLE_MAIN_DEFAULT;
	return style;
}

// How a stored main-menu tab value reads: Backdrop and out-of-range values read as Carousel (the default).
static inline int MenuStyle_mainMenu(int stored) {
	if (stored < MENU_STYLE_LIST || stored >= MENU_STYLE_COUNT || stored == MENU_STYLE_BACKDROP)
		return MENUSTYLE_MAIN_DEFAULT;
	return stored;
}

// The value to store for game lists: an out-of-range value becomes the default. A Backdrop (3) is kept as written, as
// for the main-menu tabs; MenuStyle_gameList reads it as Carousel.
static inline int MenuStyle_storeGameList(int style) {
	if (style < MENU_STYLE_LIST || style >= MENU_STYLE_COUNT)
		return MENUSTYLE_GAMELIST_DEFAULT;
	return style;
}

// How a stored game list value reads: Backdrop and out-of-range values read as Carousel (the default).
static inline int MenuStyle_gameList(int stored) {
	if (stored < MENU_STYLE_LIST || stored >= MENU_STYLE_COUNT || stored == MENU_STYLE_BACKDROP)
		return MENUSTYLE_GAMELIST_DEFAULT;
	return stored;
}

// What a Carousel shows for each game (Layouts > Art type), for the game lists and for Home's Carousel apart: the
// cut-outs (3D box art, 2D box art, Wheel, Mix: pictures with no card) or the cards (Square, Landscape, Portrait).
// Stored values (minuisettings.txt): never renumber. 0-2 are the values the old backdropart= key held.
enum { CAROUSEL_ART_BOX3D = 0,
	   CAROUSEL_ART_BOX2D,
	   CAROUSEL_ART_WHEEL,
	   CAROUSEL_ART_MIX,
	   CAROUSEL_ART_SQUARE,
	   CAROUSEL_ART_LANDSCAPE,
	   CAROUSEL_ART_PORTRAIT,
	   CAROUSEL_ART_COUNT };
#define CAROUSEL_ART_DEFAULT CAROUSEL_ART_BOX3D
// The selected game's picture behind a Carousel (Layouts > Backdrop) starts on.
#define CAROUSEL_BACKDROP_DEFAULT true

// The value to store (and how a stored value reads): an out-of-range value becomes the 3D box art.
static inline int MenuStyle_storeCarouselArt(int art) {
	if (art < CAROUSEL_ART_BOX3D || art >= CAROUSEL_ART_COUNT)
		return CAROUSEL_ART_DEFAULT;
	return art;
}

// Whether an Art type draws cards (Square, Landscape, Portrait) rather than cut-outs.
static inline bool MenuStyle_carouselArtIsCard(int art) {
	return art == CAROUSEL_ART_SQUARE || art == CAROUSEL_ART_LANDSCAPE || art == CAROUSEL_ART_PORTRAIT;
}

// The style a game list draws: a Carousel with a cut-out art draws its cut-out row (as Backdrop), with a card art its
// card row (as Carousel); the other styles as they are.
static inline int MenuStyle_drawnGameList(int style, int art) {
	if (style == MENU_STYLE_CAROUSEL && !MenuStyle_carouselArtIsCard(MenuStyle_storeCarouselArt(art)))
		return MENU_STYLE_BACKDROP;
	return style;
}

// The game lists' Art type for a settings file without carouselArt=, from what it stored (seen_style: it had
// gameListStyle=): a stored Backdrop keeps its backdropart= picture (only 3D box, 2D box and Wheel were ever stored;
// anything else reads as the default), a stored Carousel the screenshot tiles it drew (Landscape); any other layout,
// or none, the default.
static inline int MenuStyle_carouselArtFor(bool seen_style, int stored_style, int backdrop_art) {
	if (!seen_style)
		return CAROUSEL_ART_DEFAULT;
	if (stored_style == MENU_STYLE_BACKDROP)
		return backdrop_art < CAROUSEL_ART_BOX3D || backdrop_art > CAROUSEL_ART_WHEEL ? CAROUSEL_ART_DEFAULT
																					  : backdrop_art;
	if (stored_style == MENU_STYLE_CAROUSEL)
		return CAROUSEL_ART_LANDSCAPE;
	return CAROUSEL_ART_DEFAULT;
}

// The game lists' Backdrop for a settings file without gameListBackdrop=: a stored Carousel drew on black (Off); a
// stored Backdrop drew the picture, as does every other case (the default).
static inline bool MenuStyle_backdropFor(bool seen_style, int stored_style) {
	return !(seen_style && stored_style == MENU_STYLE_CAROUSEL);
}

// Orientation of a Carousel (a main-menu tab, the game lists, Home). Stored in minuisettings.txt, so never renumber.
// Stored per main-menu tab and once for game lists, independent of the style, so it is kept when the style changes
// away and back.
enum { MENU_ORIENT_HORIZONTAL = 0,
	   MENU_ORIENT_VERTICAL,
	   MENU_ORIENT_COUNT };
#define MENUSTYLE_ORIENT_DEFAULT MENU_ORIENT_HORIZONTAL

// The value to store (and how a stored value reads): an out-of-range value becomes Horizontal.
static inline int MenuStyle_storeOrient(int orient) {
	if (orient < MENU_ORIENT_HORIZONTAL || orient >= MENU_ORIENT_COUNT)
		return MENUSTYLE_ORIENT_DEFAULT;
	return orient;
}

// The game lists' and Home's Vertical alignment (their Carousel, Vertical): Left, the stack left of centre with the
// caption on its right; Right, the same mirrored about the screen's centre (the caption's text against the stack).
// Stored values (minuisettings.txt): never renumber. Kept whatever the style and orientation.
enum { MENU_VALIGN_LEFT = 0,
	   MENU_VALIGN_RIGHT,
	   MENU_VALIGN_COUNT };
#define MENUSTYLE_VALIGN_DEFAULT MENU_VALIGN_LEFT

// The value to store (and how a stored value reads): an out-of-range value becomes Left.
static inline int MenuStyle_storeVAlign(int valign) {
	if (valign < MENU_VALIGN_LEFT || valign >= MENU_VALIGN_COUNT)
		return MENUSTYLE_VALIGN_DEFAULT;
	return valign;
}

// The game lists' and Home's Orientation as Settings shows it (Layouts > Games, > Home): one row of three values over
// the stored pair (gameListOrient / gameListVerticalAlign, homeCarouselOrient / homeCarouselVerticalAlign). Not stored
// itself; the order is the row's.
enum { MENU_ORIENT3_HORIZONTAL = 0,
	   MENU_ORIENT3_VLEFT,
	   MENU_ORIENT3_VRIGHT,
	   MENU_ORIENT3_COUNT };

// The three-value Orientation of a stored (orientation, alignment) pair; out-of-range values read as their setters
// store them (Horizontal, Left).
static inline int MenuStyle_orient3(int orient, int valign) {
	if (MenuStyle_storeOrient(orient) != MENU_ORIENT_VERTICAL)
		return MENU_ORIENT3_HORIZONTAL;
	return MenuStyle_storeVAlign(valign) == MENU_VALIGN_RIGHT ? MENU_ORIENT3_VRIGHT : MENU_ORIENT3_VLEFT;
}

// The stored pair for a three-value Orientation. Horizontal (and an out-of-range value) keeps the stored alignment,
// so a later Vertical comes back on the same side.
static inline void MenuStyle_fromOrient3(int v, int* orient, int* valign) {
	if (v == MENU_ORIENT3_VLEFT || v == MENU_ORIENT3_VRIGHT) {
		*orient = MENU_ORIENT_VERTICAL;
		*valign = v == MENU_ORIENT3_VRIGHT ? MENU_VALIGN_RIGHT : MENU_VALIGN_LEFT;
	} else
		*orient = MENU_ORIENT_HORIZONTAL;
}

// The Home tab's layout (Layouts > Home layout): Grid, one grid of Continue, the stat cards, the pinned games and the
// shelves' games; Carousel, one row as a game list's Carousel (All games, the stat cards, Continue, the pinned games,
// the shelves' games); List, one pill list of Continue, the pinned games and the shown shelves' games; or Minimal,
// List's rows as big names with List's tags, the selected one solid in the accent and the rest outlined, no stat cards
// (only the Grid and the Carousel have them). Every layout keeps the pinned tools on the bottom row. Stored values
// (minuisettings.txt): never renumber.
enum { HOME_STYLE_GRID = 0,
	   HOME_STYLE_CAROUSEL,
	   HOME_STYLE_LIST,
	   HOME_STYLE_MINIMAL,
	   HOME_STYLE_COUNT };
#define HOMESTYLE_DEFAULT HOME_STYLE_MINIMAL

// The value to store (and how a stored value reads): an out-of-range value becomes Minimal.
static inline int MenuStyle_storeHome(int style) {
	if (style < HOME_STYLE_GRID || style >= HOME_STYLE_COUNT)
		return HOMESTYLE_DEFAULT;
	return style;
}

// Whether a main-menu tab's stored style has an orientation: only Carousel (a stored Backdrop reads as Carousel).
static inline int MenuStyle_mainMenuHasOrient(int stored_style) {
	return MenuStyle_mainMenu(stored_style) == MENU_STYLE_CAROUSEL;
}

// Whether the stored game-list style has an orientation: only Carousel (a stored Backdrop reads as Carousel).
static inline int MenuStyle_gameListHasOrient(int stored_style) {
	return MenuStyle_gameList(stored_style) == MENU_STYLE_CAROUSEL;
}

// The effective orientation of a main-menu tab: List and Grid always read Horizontal, whatever is stored.
static inline int MenuStyle_mainMenuOrient(int stored_style, int stored_orient) {
	return MenuStyle_mainMenuHasOrient(stored_style) ? MenuStyle_storeOrient(stored_orient) : MENU_ORIENT_HORIZONTAL;
}

// The effective orientation of the game lists: List and Grid always read Horizontal, whatever is stored.
static inline int MenuStyle_gameListOrient(int stored_style, int stored_orient) {
	return MenuStyle_gameListHasOrient(stored_style) ? MenuStyle_storeOrient(stored_orient) : MENU_ORIENT_HORIZONTAL;
}

#endif
