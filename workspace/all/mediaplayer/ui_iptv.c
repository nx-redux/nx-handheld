#include <stdio.h>
#include <string.h>

#include "ui_list.h"
#include "api.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_iptv.h"
#include "ui_listview.h"
#include "ui_toast.h"
#include "iptv.h"
#include "iptv_curated.h"

// Full-mode ListViews (the widget owns selection, scroll, glide and marquee;
// module_iptv drives input through the accessors below).
static ListView iptv_user_channels_view;
static ListView iptv_curated_countries_view;
static ListView iptv_curated_channels_view;

ListView* IPTVUserChannels_view(void) {
	return &iptv_user_channels_view;
}
ListView* IPTVCuratedCountries_view(void) {
	return &iptv_curated_countries_view;
}
ListView* IPTVCuratedChannels_view(void) {
	return &iptv_curated_channels_view;
}

static void iptv_user_get_row(void* ctx, int i, bool selected,
							  ListViewRow* out) {
	const IPTVChannel* channels = ctx;
	out->label = channels[i].name;
	(void)selected;
}

static void iptv_countries_get_row(void* ctx, int i, bool selected,
								   ListViewRow* out) {
	// Channel counts are unknown until a country is fetched (lazy per-country
	// loading), so country rows show just the name.
	const CuratedTVCountry* countries = ctx;
	out->label = countries[i].name;
	(void)selected;
}

// The curated-channels list's rows, in display order.
static struct {
	const CuratedTVChannel* channels;
	const int* sorted_indices;
} iptv_channel_rows;

static void iptv_channels_get_row(void* ctx, int i, bool selected,
								  ListViewRow* out) {
	(void)ctx;
	(void)selected;
	const CuratedTVChannel* channel = &iptv_channel_rows.channels[iptv_channel_rows.sorted_indices[i]];
	// "[+]" marks a channel already in the user's list; L1/R1 still go by its name
	static char label[IPTV_MAX_NAME + 8];
	if (IPTV_userChannelExists(channel->url)) {
		snprintf(label, sizeof(label), "[+] %s", channel->name);
		out->label = label;
		out->jump_label = channel->name;
	} else {
		out->label = channel->name;
	}
	out->annotation = channel->category;
}

void IPTVCuratedChannels_setRows(const CuratedTVChannel* channels, const int* sorted_indices, int count) {
	iptv_channel_rows.channels = channels;
	iptv_channel_rows.sorted_indices = sorted_indices;
	// wired here, not at render: input asks for rows before the first draw
	iptv_curated_channels_view.get_row = iptv_channels_get_row;
	UI_listViewReset(&iptv_curated_channels_view, count, sorted_indices);
}

// Render user's channel list (main screen). The widget absorbs the empty
// state when count == 0.
void render_iptv_user_channels(SDL_Surface* screen, IndicatorType show_setting,
							   const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	GFX_clear(screen);

	UI_renderMenuBar(screen, "Media Player | Online TV");

	int channel_count = IPTV_getUserChannelCount();
	const IPTVChannel* channels = IPTV_getUserChannels();

	ListView* v = &iptv_user_channels_view;
	v->title = NULL; // menu bar drawn above (caller-owned chrome)
	v->font = font.medium;
	v->count = channel_count;
	v->get_row = iptv_user_get_row;
	v->ctx = (void*)channels;
	v->list_id = (const void*)channels;
	v->empty_title = "No channels saved";
	v->empty_subtitle = "Press A to browse channels";
	// Empty state carries its own centered buttons; the bottom hint bar only
	// appears with content. Browse/remove otherwise live in the MENU menu.
	v->empty_btn_pairs = (char*[]){"B", "BACK", "A", "MANAGE", NULL};
	v->hint_pairs = (channel_count > 0)
						? (char*[]){"B", "BACK", "A", "PLAY", NULL}
						: NULL;
	UI_listViewRender(v, screen);

	// Playback failure / status feedback set by module_iptv.
	UI_renderToast(screen, toast_message, toast_time);
}

// Render curated country list for browsing
void render_iptv_curated_countries(SDL_Surface* screen, IndicatorType show_setting,
								   const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	GFX_clear(screen);

	UI_renderMenuBar(screen, "Media Player | Browse Channels");

	int country_count = IPTV_curated_get_country_count();
	const CuratedTVCountry* countries = IPTV_curated_get_countries();

	ListView* v = &iptv_curated_countries_view;
	v->title = NULL; // menu bar drawn above (caller-owned chrome)
	v->font = font.medium;
	v->count = country_count;
	v->get_row = iptv_countries_get_row;
	v->ctx = (void*)countries;
	v->list_id = (const void*)countries;
	// Catalog is fetched from iptv-org; an empty list means the fetch failed.
	v->empty_title = "Couldn't load channel list";
	v->empty_subtitle = "Press MENU to refresh, or check Wi-Fi";
	v->hint_pairs = (char*[]){"B", "BACK", "A", "SELECT", NULL};
	UI_listViewRender(v, screen);

	// Disclaimer / error feedback set by module_iptv.
	UI_renderToast(screen, toast_message, toast_time);
}

// Render curated channels for a country
void render_iptv_curated_channels(SDL_Surface* screen, IndicatorType show_setting,
								  const char* country_code,
								  const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	GFX_clear(screen);

	// Get country name for title
	const char* country_name = "Channels";
	const CuratedTVCountry* countries = IPTV_curated_get_countries();
	int country_count = IPTV_curated_get_country_count();
	for (int i = 0; i < country_count; i++) {
		if (strcmp(countries[i].code, country_code) == 0) {
			country_name = countries[i].name;
			break;
		}
	}

	UI_renderMenuBarPage(screen, "Media Player", country_name);

	ListView* v = &iptv_curated_channels_view;
	bool selected_exists = false;
	if (v->selected >= 0 && v->selected < v->count) {
		int idx = iptv_channel_rows.sorted_indices[v->selected];
		selected_exists = IPTV_userChannelExists(iptv_channel_rows.channels[idx].url);
	}

	v->title = NULL; // menu bar drawn above (caller-owned chrome)
	v->font = font.medium;
	v->hint_pairs = (char*[]){"B", "BACK", "A", selected_exists ? "REMOVE" : "ADD", NULL};
	UI_listViewRender(v, screen);

	// Load / add / remove feedback set by module_iptv.
	UI_renderToast(screen, toast_message, toast_time);
}
