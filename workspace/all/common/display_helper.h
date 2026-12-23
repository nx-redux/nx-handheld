#ifndef __DISPLAY_HELPER_H__
#define __DISPLAY_HELPER_H__

// Forward declaration — full type comes from SDL via api.h in callers
struct SDL_Surface;

// TG5050: Release display before launching an external binary (a tool, a player)
// to avoid DRM master conflicts. No-op on non-TG5050 platforms.
void DisplayHelper_prepareForExternal(void);

// TG5050: Restore display after external binary exits.
// No-op on non-TG5050 platforms or if prepareForExternal was not called.
void DisplayHelper_recoverDisplay(void);

// The surface to draw on after an external binary: TG5050's recovery makes a new one, so callers MUST replace
// their screen pointer with this. `screen` itself when nothing was recovered.
struct SDL_Surface* DisplayHelper_currentScreen(struct SDL_Surface* screen);

#endif
