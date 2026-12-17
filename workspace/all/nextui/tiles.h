#ifndef TILES_H
#define TILES_H

#include "gameinfo_text.h"
#include "sdl.h"

// The main menu's Grid tiles (logo, icon, name and count) and the Carousel's console logos and count: a fixed
// off-white (#E0E0E0), not the theme or accent colours
#define TILE_MENU_GREY 0xE0
// The main menu's "N games" lines (Grid and Carousel, Consoles and Collections): a dimmer grey than the logo or name
#define TILE_COUNT_GREY 0x80
// A console without a bundled logo: this emblem over its name (Grid and Carousel)
#define TILE_UNKNOWN_CONSOLE_ICON "menu_icon_unknown.png"
// A tool without a mapped icon (Tiles_toolIcon misses on its name and its folder): this one
#define TILE_UNKNOWN_TOOL_ICON "menu_icon_tool_unknown.png"

// One main-menu tile (Grid and Carousel), drawn into `dst` at px rect r.
typedef enum { TILE_LOGO,
			   TILE_TOOL,
			   TILE_COLLECTION,
			   TILE_GAME,
			   TILE_TITLE } TileKind;
typedef struct {
	TileKind kind;
	const char* name;	   // display name (logo fallback, tool/collection/title text, lit game caption)
	const char* logo_file; // TILE_LOGO: MenuLogo_fileFor's (a user's logo.png or "menu_logo_<id>.png"), NULL → name
	const char* icon_file; // TILE_TOOL: "menu_icon_*.png" or NULL (→ name only)
	SDL_Surface* picture;  // TILE_GAME: screenshot already cropped to the tile (owned by the caller's cache)
	unsigned picture_gen;  // HomeArt_lastGen() of picture's lookup: the caller's cache key (Tiles_draw ignores it)
	const InfoSeg* info;   // lit game/title caption info (count-only segments), may be NULL
	int ninfo;
	float scale; // tile_w / 140: insets and text scale with the tile (never above 1)
	// The Grid's selected console or collection: "N games" in the accent (NULL or "" = no line). Only the lit look
	// draws it; a collection reserves its line either way.
	const char* count;
	// The Carousel's look (§8b.3): a tool's icon at 30% of the tile height and its name at 20 sp × tile_w / 340
	// (capped so "Achievements" fits); a lit game shows only its ring (the caption sits under the row instead).
	bool carousel;
	// Leave out the lit caption (the fade, the name and the info): the Grid caches a tile's lit look without it, so
	// the info arriving later doesn't recompose the tile, and draws it per frame with Tiles_drawCaption.
	bool no_caption;
	// a console's "N games" left off (its line too: the logo alone, centred): the Consoles Grid shows the selection's
	// in its header (gridview.c)
	bool no_count;
	// the Grid's selection ring (Layouts > Grid selection ring): lit, a TILE_RING_DP ring in the Main color outside r
	// (the caller leaves that room around the tile)
	bool ring;
	// A Carousel card: no ring on any look (the colour marks the selection), the picture drawn as given on both looks
	// (the caller passes the unlit look's own: grey or in colour, by Appearance > Unselected art), and the ink edge
	// (Tiles_inkEdgeOverlay's) over it.
	bool drained;
} TileSpec;

#define TILE_RING_DP 3.0f // the Grid's selection ring, outside the tile (and the room every Grid tile keeps for it)

// lit 0..1 crossfades plain → lit: GAME/TITLE their picture grey at 25% plain and in colour lit (no ring), their
// edge on both, the caption lit; LOGO/TOOL/COLLECTION their content (icon, logo, name) dimmed plain and in the Main
// color (Color 1) lit, no outline or fill, their 1 dp edge on both (the Grid's with the count).
// Everything is blitted, so it honours dst's clip rect.
void Tiles_draw(SDL_Surface* dst, SDL_Rect r, const TileSpec* t, float lit);
// Only the lit caption of a game or title tile (not the Carousel's) at r, at the lit amount: the cached caption
// surface blended over dst, which must be opaque under r (UI_blitBlendOpaque). Nothing for other kinds.
void Tiles_drawCaption(SDL_Surface* dst, SDL_Rect r, const TileSpec* t, float lit);
// GPU pieces of a game tile drawn as sprites (no composed look): a w x h mask, black where the rounded tile isn't (its
// corners, over a picture drawn square). The caller owns it.
SDL_Surface* Tiles_cornerMask(int w, int h);
// A w x h tile's corner radius (px), the mask's.
int Tiles_cornerRadius(int w, int h);
// s's (ARGB8888) four corners cut into its alpha, anti-aliased as the mask's: a picture that is itself the rounded
// tile, clear round its corners (over a ground that isn't black). Pure pixel work: safe off the UI thread.
void Tiles_roundCorners(SDL_Surface* s, int rad);
// The selection ring as it shows around a w x h tile: the colour c's rounded rect TILE_RING_DP px bigger each side, less
// the tile's own rounded rect ((w + 2 ring) x (h + 2 ring)), its coverage in the alpha. The caller owns it.
SDL_Surface* Tiles_ringOverlay(int w, int h, SDL_Color c);
// A game tile's 2 dp edge at full alpha (draw it at Tiles_borderAlpha(), over the picture, on both looks), w x h; the
// caller owns it.
SDL_Surface* Tiles_borderOverlay(int w, int h);
Uint8 Tiles_borderAlpha(void);
// A drained card's edge (TileSpec.drained): CAR_INK_EDGE_DP wide on the card's rounded shape, white at full alpha,
// w x h, to draw in Tiles_inkEdgeColor (its alpha included). The caller owns it.
SDL_Surface* Tiles_inkEdgeOverlay(int w, int h);
// The theme's list text colour at CAR_INK_EDGE_ALPHA: a card's shape kept off a dark picture, faintly.
SDL_Color Tiles_inkEdgeColor(void);
// A tool icon sized by what it shows: its pixels ink_h tall (the art's own transparent margins left out), at most
// 1.5 × ink_h wide (a wider one shrinks to that, keeping its shape), so every tool's icon is one height and its name
// sits at one place. *ink: those pixels' rect in the returned surface (MenuArt's: cached, not to be freed). NULL when
// the file is missing.
SDL_Surface* Tiles_toolIconSized(const char* file, int ink_h, SDL_Rect* ink);
// The box a tile_w x tile_h tile's console logo is fitted in (MenuArt_get's), at tile scale s.
void Tiles_logoBox(int tile_w, int tile_h, float s, int* box_w, int* box_h);
// The Grid's console logo box: Tiles_logoBox less its "N games" line (the logo and count are centred as one block).
void Tiles_gridLogoBox(int tile_w, int tile_h, float s, int* box_w, int* box_h);
// The caption surface Tiles_drawCaption blends at r (tile-sized, cached; do not free), or NULL when it draws none.
SDL_Surface* Tiles_captionSurface(SDL_Rect r, const TileSpec* t, float lit);
// The bundled icon for a tool name ("Settings", "Settings.pak", "Artwork-Manager", ...): the four bundled mappings,
// matched on letters and digits only, case-insensitive (a trailing ".pak" ignored); else NULL. The single mapping
// (Home and the tiles).
const char* Tiles_toolIcon(const char* pak_name);
// Break a one-word name at its first lowercase→uppercase boundary, in place ("RetroAchievements" → "Retro
// Achievements"). False (buf unchanged) when it has a space, no such boundary, or no room for the space.
bool Tiles_camelSplit(char* buf, size_t size);
// The largest size from sp_max down to sp_min (1 sp steps) at which the widest space-separated word of `text` fits
// max_w px (in the regular or SemiBold face); sp_min when none does (the caller then cuts per line). Names on tiles
// shrink before they lose letters (Home's tiles and the Grid's tool names).
float Tiles_fitWordsSp(const char* text, float sp_max, float sp_min, bool bold, int max_w);
// The widest word of name (split on spaces and tabs; each word cut to 255 bytes) as measured in f (0 wide when f is
// NULL) into out. The Carousel/Backdrop collection slot and the Grid's name tile share it. The Grid's old copy split on
// spaces only and read the name through a 255-byte buffer: the same word for any name a FAT or exFAT card holds within
// 255 bytes (neither allows control characters, so no tabs; every ASCII name, at most 255 characters, qualifies).
void Tiles_longestWord(TTF_Font* f, const char* name, char* out, size_t size);
// A collection name's size (sp) in avail px: from start, Row_collNameSp on the longest word's width at start, then
// down in whole sp while that word still overflows, never below Row_collNameFloor(start, count_sp). A NULL font at a
// size stops the shrink there.
float Tiles_collNameSp(const char* name, float start, float count_sp, int avail);
// Word-wrapped text, each line centred on cx, the block's top at y: at most max_lines (the last one ellipsised; a
// word wider than max_w too). camel_split: a one-word name that doesn't fit breaks at its first lower→upper case
// boundary ("RetroAchievements" → "Retro" / "Achievements"). White tinted to grey level `grey` at `alpha`, with the
// dark shadow (black 60%, SCALE1(1) right and down) when `shadow`. Returns the block's height (lines × line
// height); a NULL dst only measures.
int Tiles_textBlock(SDL_Surface* dst, TTF_Font* f, const char* text, int cx, int y, int max_w, int max_lines,
					bool camel_split, Uint8 grey, Uint8 alpha, bool shadow);
// The same with each line in a line_h px box (the glyphs centred in it; 0 = the font's height): a CSS line height
// (Collections' 1.15). Returns lines × line_h.
int Tiles_textBlockStep(SDL_Surface* dst, TTF_Font* f, const char* text, int cx, int y, int max_w, int max_lines,
						bool camel_split, Uint8 grey, Uint8 alpha, bool shadow, int line_h);
// Tiles_textBlock left-aligned: every line's left edge at x (the game lists' side caption, §8f.4), opaque.
int Tiles_textBlockLeft(SDL_Surface* dst, TTF_Font* f, const char* text, int x, int y, int max_w, int max_lines,
						Uint8 grey, bool shadow);
// ...and right-aligned: every line's right edge at x (the side caption with Vertical alignment Right).
int Tiles_textBlockRight(SDL_Surface* dst, TTF_Font* f, const char* text, int x, int y, int max_w, int max_lines,
						 Uint8 grey, bool shadow);
// Tiles_textBlock in colour c (opaque), aligned by align: -1 every line's left edge at x, 0 centred on x, 1 its right
// edge at x (a Carousel caption's name in the accent).
int Tiles_textBlockColor(SDL_Surface* dst, TTF_Font* f, const char* text, int x, int align, int y, int max_w,
						 int max_lines, SDL_Color c, bool shadow);
// Free the cached shape masks, captions and scratch surface.
void Tiles_quit(void);

#endif // TILES_H
