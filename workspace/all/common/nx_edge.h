#ifndef NX_EDGE_H
#define NX_EDGE_H

// The screen's side margin, the one value for both sides of every screen: where text, tab words, tiles, hints and icons
// start and end (Home's cards, the tab row's first label, the hints' first button, a List row's text); only a highlight
// (the selection ring, a List row's pill) reaches outside it. A handheld's screen sits in a frame: the frame's 5, a
// highlight's room (14) and 1 more. In dp; Home's layouts take it in their own units, rounded to a whole one
// (home_layout.h HOME_EDGE: 64), the same px: 43 on the Brick, 36 on the Brick Pro, 32 on the Smart Pro S. SDL-free,
// for the host-tested models too.
#define NX_EDGE_DP 20.0f

// The room between the content's last row and the bottom bar (the tab row): the Grid's tiles (and their room at the
// top of the body), and Home's layouts with the bottom row dropped (with it, NX_EMPTY_ROW_EDGE_DP off the screen's
// bottom). In dp.
#define NX_BOTTOM_GAP_DP 4.0f

// Where a page's content ends over the screen's bottom edge when the bottom row is dropped: the frame's empty-row edge,
// not the side margin (a framed screen's top and bottom edges are narrower than its sides). In dp.
#define NX_EMPTY_ROW_EDGE_DP 12.0f

#endif // NX_EDGE_H
