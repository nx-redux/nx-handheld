#ifndef CAROUSEL_PICTURE_H
#define CAROUSEL_PICTURE_H

// The Backdrop picture behind a Carousel: the selected game's picture, full screen and faint over black, crossfading
// as the selection moves. Path-based, so every Carousel (a game list's, Home's) shows it the same way; one shows at a
// time, its owner's.

#include "sdl.h"
#include <stdbool.h>

#define CARPIC_OPACITY 0.15f // the picture over black: the text over it still reads
#define CARPIC_ROW_ALPHA 128 // the top and bottom rows' ground over the picture (else UI_MENU_BAR_ALPHA), so it shows
#define CARPIC_FADE_MS 350	 // the crossfade, and the rows' ground easing between its two alphas (UI_easeStandard)
#define CARPIC_SETTLE_MS 150 // a picture replacing a picture waits this long: scrolling fades only to where it stops

// The picture behind a Carousel: rom_path's screenshot (else its abstract picture), full screen, at CARPIC_OPACITY over
// black. NULL: black (no picture: Backdrop Off, a stat card, a page leaving). owner: who shows it (a list's serial or
// Home's), a change of owner snaps: the new owner's starts from black. Owner 0: nobody, nothing held.
void CarPicture_set(const char* rom_path, unsigned owner);
// The picture as the screen's bottom-most layer: drawn into the whole screen, or with sprites as GPU sprites under
// it (PLAT_spriteAddUnder), the screen's body then left transparent over it by the caller. True while it crossfades
// or settles (keep redrawing).
bool CarPicture_render(SDL_Surface* screen, bool sprites);
bool CarPicture_shown(void); // a picture is up or fading
// The top and bottom rows' ground now: CARPIC_ROW_ALPHA while an owner shows its picture page (whatever its selection
// shows), else UI_MENU_BAR_ALPHA, eased between the two over CARPIC_FADE_MS.
Uint8 CarPicture_rowAlpha(void);
// Between frames: the last render crossfaded or settled, or the rows' ground is still easing (keep redrawing).
bool CarPicture_animating(void);
// The ground at the screen's two side edges as the last render left it (the picture over black): the left edge's
// CarDraw_edgeFadeW columns then the right edge's, the screen's height, opaque; only rows [top, top + h) are sure to
// hold it (a sprite frame mixes the rows the fades cover as they ask). NULL while it is all black. *gen changes
// whenever its pixels do.
SDL_Surface* CarPicture_edges(int top, int h, unsigned* gen);
void CarPicture_quit(void);

#endif // CAROUSEL_PICTURE_H
