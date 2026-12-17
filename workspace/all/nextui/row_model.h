#ifndef ROW_MODEL_H
#define ROW_MODEL_H

// row_model.h — the Carousel row's kinds, a collection name's size and its slot's text layout, and the shadow blur.
// SDL-free. The rows place themselves: a main-menu tab's on its slot (cutout_place.h, Cut_menuRow), a game list's
// cards and cut-outs (carousel_place.h, cutout_place.h). LOGO: Consoles, COLL: Collections, TOOL: Tools and the Tools
// listing.
typedef enum { ROW_CAROUSEL,
			   ROW_BACKDROP_BOX,
			   ROW_BACKDROP_LOGO,
			   ROW_BACKDROP_TOOL,
			   ROW_BACKDROP_COLL } RowKind;

// A collection name on the Grid's tile shrinks until its longest word fits, never below 0.75 × its start nor 1.25 ×
// its count, so it reads larger than its count. A Carousel slot's collection name: ROW_COLL_LINES lines at most.
#define ROW_COLL_NAME_FLOOR 0.75f
#define ROW_COLL_NAME_OVER_COUNT 1.25f
#define ROW_COLL_LINES 2
// The collection name's floor (sp): max(0.75 × start_sp, 1.25 × count_sp).
float Row_collNameFloor(float start_sp, float count_sp);
// A collection name's size (sp): start_sp itself, then whole-sp steps down, until the longest word fits avail px
// (word_w: its width at start_sp; widths scale with the size); Row_collNameFloor when nothing above it fits (the floor
// itself, even above start_sp). Only then does the name wrap.
float Row_collNameSp(float start_sp, float word_w, float avail, float count_sp);
// A line step of `line` × the font size px, rounded.
int Row_lineStep(int font_px, float line);
// A Carousel slot's collection: a name of `lines` lines (clamped to 1..ROW_COLL_LINES) line_h apart in a font_h px
// font, then gap, then the count line's reserved count_h, as one group centred in a slot_h slot. The name's block is
// trimmed to its glyphs: (lines - 1) steps plus one font height, its first glyph box at its top. The count line is
// reserved whether or not it shows, so the name sits at the same y on every item (px; tops from the slot's top).
typedef struct {
	int name_y, name_h, count_y, block_h;
} RowCollText;
RowCollText Row_collText(int slot_h, int lines, int line_h, int font_h, int gap, int count_h);
// Separable box blur of an 8-bit alpha buffer, `passes` times with radius r (in px). In place via tmp (same size).
void Row_boxBlurAlpha(unsigned char* a, unsigned char* tmp, int w, int h, int r, int passes);

#endif
