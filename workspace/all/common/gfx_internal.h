#ifndef __GFX_INTERNAL_H__
#define __GFX_INTERNAL_H__

// Private cross-TU interface shared among the 9 modules decomposed from api.c
// (gfx_core, gfx_text, gfx_assets, gfx_hud, snd, pad, pwr_vib, leds, plat_fallbacks).
// Not part of the public api.h contract.

#include "api.h"

typedef struct GFX_AssetSheet {
	SDL_Surface* surface;
	SDL_Rect rects[ASSET_COUNT];
	float scale;
} GFX_AssetSheet;

extern uint32_t gfx_asset_rgbs[ASSET_COLORS];

// gfx_core.c -> gfx_assets.c / gfx_hud.c / snd.c
SDL_Surface* GFX_loadScaledSheet(const char* stem, float scale);
const GFX_AssetSheet* GFX_getAssetSheet(void);
const GFX_AssetSheet* GFX_getIndicatorAssetSheet(void);
int GFX_getMode(void);
double GFX_getMeasuredFps(void);
void GFX_resetFpsCounter(void);

// gfx_text.c -> gfx_core.c (CFG_init callbacks & GFX_quit teardown)
int GFX_loadSystemFont(const char* fontPath);
int GFX_updateColors(void);
void GFX_quitFonts(void);

// gfx_assets.c -> gfx_core.c (GFX_quit teardown) & gfx_hud.c (explicit-sheet blits)
void GFX_quitAssets(void);
void GFX_blitAssetColorFromSheet(const GFX_AssetSheet* sheet, int asset, SDL_Rect* src_rect,
								 SDL_Surface* dst, SDL_Rect* dst_rect, uint32_t asset_color);
void GFX_blitPillColorFromSheet(const GFX_AssetSheet* sheet, int asset, SDL_Surface* dst,
								SDL_Rect* dst_rect, uint32_t asset_color, uint32_t fill_color);

// snd.c -> pwr_vib.c (PWR_exitSleep)
void SND_reinitAfterSleep(void);

// pwr_vib.c -> gfx_hud.c / leds.c / plat_fallbacks.c
bool PWR_isInitialized(void);
int PWR_isCharging(void);
int PWR_getCharge(void);
bool PWR_consumeRequestedWake(void);

#endif // __GFX_INTERNAL_H__
