#ifndef HOMEART_H
#define HOMEART_H

#include "sdl.h"
#include "homeart_model.h" // HOMEART_DRAIN_LEVEL, HOMEART_GREY_LEVEL
#include "types.h"
#include <stdbool.h>

// Home tab and Backdrop pictures, loaded off the UI thread into small LRU caches keyed by kind, paths and size:
// 24 entries for Continue, pin and card pictures, 24 for box arts, 3 for full-screen Backdrop pictures.
// A miss is cached as HOMEART_NONE so a missing picture is not retried every frame. Returned surfaces are ARGB8888,
// owned by the cache, and stay valid until a later HomeArt_* call evicts them: use them within the frame.

#define HOMEART_PICTURE_POOL 24 // Continue, pin and card pictures held at once
// The most card pictures a Carousel's card row asks for in a frame (the items nearest the selection, Car_windowCap):
// the same pool also holds Home's own cards' pictures (All games' four, Most played's one) and the two a step's
// prefetch asks for past the row's ends, so a frame never evicts a picture it is about to draw.
#define HOMEART_CARD_ROW_MAX (HOMEART_PICTURE_POOL - 8)

typedef enum { HOMEART_NONE,
			   HOMEART_LOADING,
			   HOMEART_READY } HomeArtState;

// Continue's picture: resume frame (trimmed) → screenshot → the game's abstract picture (as a pin's). Cropped to fill
// w×h px; a resume frame or screenshot is framed at 40% from the top and zoomed 1.15x about that line, the abstract one
// centred. Corners rounded to radius_px. Async; the returned surface is owned by the cache.
HomeArtState HomeArt_continue(const char* rom_path, const char* preview_path, int w, int h, int radius_px,
							  SDL_Surface** out);
// A pin's screenshot, else its abstract picture, cropped to fill w×h, corners rounded. Same ownership.
HomeArtState HomeArt_pin(const char* rom_path, int w, int h, int radius_px, SDL_Surface** out);
// A Home Grid tile's kind of picture: a square tile, or a landscape one (about 2:1).
typedef enum { HOMEART_TILE_SQUARE,
			   HOMEART_TILE_LANDSCAPE } HomeArtTile;
// A Home Grid tile's picture (and the Most played card's), cropped to fill w×h with square corners: the screenshot,
// else the game's abstract picture, as a pin's, for both kinds (the card holds no square, landscape or hero art). Every
// Grid tile's picture goes through here, so a kind's own art is looked up in this one place. Same ownership.
HomeArtState HomeArt_tile(const char* rom_path, HomeArtTile tile, int w, int h, SDL_Surface** out);
// A Carousel card's picture for a CAROUSEL_ART_* card type, cropped to fill w×h: Square and Landscape the screenshot
// (else the abstract picture), Portrait the 2D box art (.media/boxart2d) cropped to fill, else the abstract picture.
// Square corners at radius_px 0, else cut clear round that radius (anti-aliased, as Tiles_roundCorners). Same ownership
// and async rules as HomeArt_tile.
HomeArtState HomeArt_card(const char* rom_path, int car_art, int w, int h, int radius_px, SDL_Surface** out);
// A cut-out Carousel item's picture for its Art type (`art`, CAROUSEL_ART_*), fitted (contain, aspect kept) into w×h
// px, down the type's chain: 3D box art (.media/boxart) → 2D box art (.media/boxart2d) → wheel (.media/wheel); 2D →
// 3D → wheel; Wheel → 3D → 2D; Mix (.media/mix) → 3D → 2D; any other value as 3D. A 3D box with its soft shadow
// baked in, a 2D box in a case of its own shape (a dark ground, a faint 1 dp border) over the same shadow, a wheel or
// a Mix whole without one. The returned surface is the fitted picture plus the same padding `pad` on every side (room
// for the 4 dp offset and the 8 dp blur; 0 without a shadow), and *ox = *oy = pad is where the picture's own top-left
// sits: its size = (surface->w - 2 * *ox) × (surface->h - 2 * *oy). NONE when the game has none of the chain (the
// caller draws the placeholder case). ox/oy may be NULL; they are 0 unless READY.
HomeArtState HomeArt_boxart(const char* rom_path, int art, int w, int h, SDL_Surface** out, int* ox, int* oy);
// Which picture the most recent READY HomeArt_boxart call returned: a CAROUSEL_ART_* cut-out (BOX3D, BOX2D, WHEEL or
// MIX). UI thread only; read it right after that call.
int HomeArt_boxartKind(void);
// The Backdrop placeholder case's plate for a game without box art: its abstract picture (portrait, the same seed as
// the tiles' placeholder) cropped to fill w×h, generated once and kept on disk. Same ownership.
HomeArtState HomeArt_boxPlaceholder(const char* rom_path, int w, int h, SDL_Surface** out);
// The full-screen Backdrop picture: the screenshot (else the game's abstract picture, as a pin's) cropped (centred) to
// fill screen_w×screen_h, at CARPIC_OPACITY over black baked in, evenly. Opaque (blend mode NONE).
HomeArtState HomeArt_backdrop(const char* rom_path, int screen_w, int screen_h, SDL_Surface** out);
// The generation of the cache slot the most recent HomeArt_continue/pin/card/boxart/boxPlaceholder/backdrop call
// returned, 0 when it returned no slot. Fresh for every new slot, so it changes after HomeArt_forget even when the new
// surface reuses the old pointer: put it in render-cache keys. UI thread only; read it right after the call it
// describes.
unsigned HomeArt_lastGen(void);
// pic drained (HomeArt_drain: grey at level/256), for an unselected picture drawn as a GPU sprite: a copy made once
// per picture, its generation `gen` (HomeArt_lastGen of its lookup) and level, and kept in a small LRU (UI thread
// only). Owned by that cache; valid until a later HomeArt_drained call evicts it: use it within the frame.
SDL_Surface* HomeArt_drained(SDL_Surface* pic, unsigned gen, int level);
// True once after any load finished since the last call (the caller redraws).
bool HomeArt_checkAsyncLoaded(void);
// A count of the finished loads and HomeArt_forget calls (never reset, any thread): a render cache that skips its
// lookups while it is unchanged still sees every picture arrive or go.
unsigned HomeArt_changes(void);
// Drop every cached picture of rom_path (after its art was fetched): the next request loads it afresh.
void HomeArt_forget(const char* rom_path);
// Drop every cached picture (Refresh games: art copied onto the card since must show).
void HomeArt_forgetAll(void);
// Delete: remove the abstract pictures generated for rom_path (tile and box). They are keyed by the file name's
// stem, so a same-named game elsewhere gets the identical picture made again on its next view.
void HomeArt_dropPlaceholders(const char* rom_path);
// Stop the worker and free the cache. Safe to call when nothing was loaded.
void HomeArt_quit(void);

// Home's List draws the selected game's picture behind the rows as a game list's List does (imgloader.c
// startLoadThumb): HomeArt_listPath gives the loader's path for it: Continue's resume frame (preview_path, NULL or ""
// for none), else the screenshot's own path, else the game's abstract picture. A resume frame or an abstract picture is
// a path of its own ("" when it doesn't fit size) that only HomeArt_loadListPath reads: the loader's thread calls it
// (any thread: no cache, no state) for a path HomeArt_isListPath, and gets the picture (ARGB8888, the caller's) or NULL.
void HomeArt_listPath(const char* rom_path, const char* preview_path, char* out, size_t size);
bool HomeArt_isListPath(const char* path);
SDL_Surface* HomeArt_loadListPath(const char* path);

// Continue's entry: the first ROM in recents as a fresh Entry (the caller Entry_free()s it), or NULL.
Entry* Home_continueEntry(void);

#endif // HOMEART_H
