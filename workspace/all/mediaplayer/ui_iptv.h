#ifndef __UI_IPTV_H__
#define __UI_IPTV_H__

#include <SDL2/SDL.h>
#include "api.h"
#include "iptv_curated.h"
#include "ui_listview.h"

// Full-mode ListViews: ui_iptv.c owns/renders them, module_iptv.c drives
// their input through these accessors.
ListView* IPTVUserChannels_view(void);
ListView* IPTVCuratedCountries_view(void);
ListView* IPTVCuratedChannels_view(void);

// The curated-channels list's rows: channels in the order of sorted_indices (count entries). Resets the view, so the
// caller restores the cursor afterwards. Both arrays must stay valid until the next call.
void IPTVCuratedChannels_setRows(const CuratedTVChannel* channels, const int* sorted_indices, int count);

// Render user's channel list (main screen). The widget absorbs the empty
// state (count == 0), so there is no separate empty-state renderer.
void render_iptv_user_channels(SDL_Surface* screen, IndicatorType show_setting,
							   const char* toast_message, uint32_t toast_time);

// Render curated country list for browsing
void render_iptv_curated_countries(SDL_Surface* screen, IndicatorType show_setting,
								   const char* toast_message, uint32_t toast_time);

// Render curated channels for a country
void render_iptv_curated_channels(SDL_Surface* screen, IndicatorType show_setting,
								  const char* country_code,
								  const char* toast_message, uint32_t toast_time);

#endif
