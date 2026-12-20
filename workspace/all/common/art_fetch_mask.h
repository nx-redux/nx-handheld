#ifndef ART_FETCH_MASK_H
#define ART_FETCH_MASK_H

// Bitmask of artwork/metadata slots requested by layout-aware browsing fetch
// (shared between nextui's AutoArt controller and scraper.elf --worker).
#define ARTMASK_SQUARE (1u << 0)	 // square -> boxart2d -> screenshot
#define ARTMASK_LANDSCAPE (1u << 1)	 // landscape -> hero -> screenshot
#define ARTMASK_PORTRAIT (1u << 2)	 // portrait -> boxart2d -> screenshot
#define ARTMASK_BACKGROUND (1u << 3) // hero -> landscape -> screenshot
#define ARTMASK_BOX3D (1u << 4)		 // boxart (3D -> 2D) -> boxart2d
#define ARTMASK_BOX2D (1u << 5)		 // boxart2d -> boxart
#define ARTMASK_WHEEL (1u << 6)		 // wheel (ScreenScraper -> SGDB logo)
#define ARTMASK_MIX (1u << 7)		 // mix (screenshot + box + wheel)
#define ARTMASK_INFO (1u << 8)		 // .media/info/<base>.json

#endif // ART_FETCH_MASK_H
