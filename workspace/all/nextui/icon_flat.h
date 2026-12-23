#ifndef ICON_FLAT_H
#define ICON_FLAT_H
#include <stdbool.h>
#include <stdint.h>
// Turns a colour icon into a flat white shape on a transparent background, as the bundled tool icons are drawn, so the
// menu's tint suits it:
//   - an icon of one colour keeps its shape;
//   - a square tile (an app icon) loses its background and keeps what is drawn on it;
//   - anything else keeps its main colour's area, with the rest cut out of it.
// px: straight-alpha ARGB8888, stride in pixels, changed in place. False (px untouched) when nothing recognisable would
// be left, or out of memory. Keeps no state: safe on any thread.
bool IconFlat_argb(uint32_t* px, int w, int h, int stride);
// The rect an icon's pixels cover (alpha over 1/16), its empty margins left out. False when it's all clear.
bool IconFlat_bounds(const uint32_t* px, int w, int h, int stride, int* bx, int* by, int* bw, int* bh);
// Icons are brought down to this longer side first: larger than any view draws one
#define ICON_FLAT_MAX_SIDE 256
#endif
