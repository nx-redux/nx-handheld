// Artwork Manager's Settings page: the download preferences, Reset artwork and the
// ScreenScraper / SteamGridDB accounts.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "defines.h"
#include "api.h"
#include "ui_confirmdialog.h"
#include "ui_loadingoverlay.h"
#include "ui_settings_menu.h" // the Settings page: the Settings app's rows (../settings)
#include "utils.h"

#include "scraper_api.h"
#include "scraper_creds.h"
#include "scraper_sources.h"
#include "scraper_internal.h"

// ============================================
// User Credentials (.userdata/shared/scraper.env)
// ============================================

static ScraperCreds creds;

// Settings screen user info cache
static ScraperUserInfo cached_user_info = {0};
static bool user_info_fetched = false;

void loadCredentials(void) {
	ScraperCreds_load(&creds);
	ScraperAPI_setUserCredentials(creds.ss_user, creds.ss_pass);
	ScraperSources_setSgdbKey(creds.sgdb_key);
}

static void saveCredentials(void) {
	ScraperCreds_save(&creds);
	ScraperAPI_setUserCredentials(creds.ss_user, creds.ss_pass);
	ScraperSources_setSgdbKey(creds.sgdb_key);
}

// Fetch and cache ScreenScraper account info when online.
static void fetchUserInfoIfOnline(void) {
	if (ScraperAPI_isOnline()) {
		UI_renderLoadingOverlay(screen, "Loading", "Fetching account info...");
		GFX_flip(screen);
		cached_user_info = ScraperAPI_fetchUserInfo();
		user_info_fetched = true;
	}
}

// Confirm-and-delete all downloaded artwork. Refuses while the scrape queue is
// still working; on confirm, deletes the .media variant folders' PNGs (the root
// .media pictures are the user's own and stay), drops stale "Done" rows,
// and refreshes the cached system/ROM counts so the UI reflects the reset.
static void resetArtworkFlow(void) {
	if (queueIsBusy()) {
		showNotice("Scrape in progress", "Wait for the queue to finish", 1500);
		return;
	}

	if (!UI_confirmModal(screen, "Reset artwork?",
						 "Deletes downloaded images only",
						 &app_quit, false, true))
		return;

	int deleted = deleteAllArtwork();
	queueDropFinished(); // the done count and failures describe art that is gone
	scanSystems();		 // refresh scraped_count badges
	// Reset the loaded ROM list's has_artwork flags too, if one is in memory.
	if (rom_count > 0 && systems_view.selected < system_count)
		scanROMs(&systems[systems_view.selected]);

	char msg[64];
	snprintf(msg, sizeof(msg), "Deleted %d files", deleted);
	showNotice("Reset complete", msg, 1000);
}

// ============================================
// Settings: the Settings app's rows and page engine (settings_menu), as the RetroAchievements tool's Settings
// ============================================

static SettingsPage am_settings_page;
static SettingItem am_settings_items[24];
static SettingItem* am_wheel_item;
static SettingItem* am_sgdb_items[4];	 // Square, Landscape, Portrait, Hero: switchable when SGDB key set
static SettingItem* am_account_items[3]; // Requests today, Max requests, Logout: while logged in
static SettingItem* am_sgdb_remove_item; // Remove API key: while SGDB key is set
static const char* am_on_off_labels[] = {"Off", "On"};
static int am_on_off_values[] = {0, 1};

#define AM_WHEEL_DESC "Also download the game's logo (wheel)"
#define AM_WHEEL_MIX_DESC "Needed by Generate mix"
#define AM_NEEDS_SGDB_DESC "Needs a SteamGridDB API key"

static const char* am_sgdb_descs[4] = {
	"Square art for Grid and Square Carousel (SteamGridDB)",
	"Wide art for Landscape Grid and Carousel (SteamGridDB)",
	"Vertical cover art for Portrait Carousel (SteamGridDB)",
	"Banner art for full-screen backgrounds (SteamGridDB)",
};

static bool am_logged_in(void) {
	return creds.ss_user[0] && creds.ss_pass[0];
}

static bool am_has_sgdb_key(void) {
	return creds.sgdb_key[0] != '\0';
}

// The rows that follow the state: Wheel stays on (a value, not a switch) while Generate mix needs it; SteamGridDB art
// toggles are static "Needs key" until a SteamGridDB API key is set; account rows follow login/key state.
static void am_sync_rows(void) {
	if (am_wheel_item) {
		bool locked = scraper_prefs.mix;
		am_wheel_item->type = locked ? ITEM_STATIC : ITEM_CYCLE;
		am_wheel_item->desc = locked ? AM_WHEEL_MIX_DESC : AM_WHEEL_DESC;
	}
	bool has_sgdb = am_has_sgdb_key();
	for (int i = 0; i < 4; i++) {
		if (am_sgdb_items[i]) {
			am_sgdb_items[i]->type = has_sgdb ? ITEM_CYCLE : ITEM_STATIC;
			am_sgdb_items[i]->desc = has_sgdb ? am_sgdb_descs[i] : AM_NEEDS_SGDB_DESC;
		}
	}
	for (int i = 0; i < 3; i++)
		if (am_account_items[i])
			am_account_items[i]->visible = am_logged_in() ? 1 : 0;
	if (am_sgdb_remove_item)
		am_sgdb_remove_item->visible = has_sgdb ? 1 : 0;
	for (int i = 0; i < am_settings_page.item_count; i++)
		settings_item_sync(&am_settings_page.items[i]);
	settings_page_settle(&am_settings_page);
}

static int am_get_box2d(void) {
	return scraper_prefs.box2d ? 1 : 0;
}
static void am_set_box2d(int v) {
	scraper_prefs.box2d = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_wheel(void) {
	return ScraperPrefs_wantWheel(&scraper_prefs) ? 1 : 0;
}
static void am_set_wheel(int v) {
	scraper_prefs.wheel = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static const char* am_wheel_locked_display(void) {
	return "On";
}
static int am_get_mix(void) {
	return scraper_prefs.mix ? 1 : 0;
}
static void am_set_mix(int v) {
	scraper_prefs.mix = v != 0;
	ScraperPrefs_save(&scraper_prefs);
	am_sync_rows();
}
static int am_get_square(void) {
	return scraper_prefs.square ? 1 : 0;
}
static void am_set_square(int v) {
	scraper_prefs.square = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_landscape(void) {
	return scraper_prefs.landscape ? 1 : 0;
}
static void am_set_landscape(int v) {
	scraper_prefs.landscape = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_portrait(void) {
	return scraper_prefs.portrait ? 1 : 0;
}
static void am_set_portrait(int v) {
	scraper_prefs.portrait = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_hero(void) {
	return scraper_prefs.hero ? 1 : 0;
}
static void am_set_hero(int v) {
	scraper_prefs.hero = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_browse(void) {
	return scraper_prefs.browse_fetch ? 1 : 0;
}
static void am_set_browse(int v) {
	scraper_prefs.browse_fetch = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static const char* am_needs_key_display(void) {
	return "Needs key";
}
static const char* am_always_display(void) {
	return "Always";
}

// A credential from the keyboard: saved to scraper.env, the account's numbers fetched again once both are set
static void am_credential_set(char* field, size_t size, const char* text) {
	snprintf(field, size, "%s", text ? text : "");
	saveCredentials();
	user_info_fetched = false;
	if (am_logged_in())
		fetchUserInfoIfOnline();
	am_sync_rows();
}
static const char* am_username_display(void) {
	return creds.ss_user[0] ? creds.ss_user : "Not set";
}
static void am_username_set(const char* text) {
	am_credential_set(creds.ss_user, sizeof(creds.ss_user), text);
}
static const char* am_password_display(void) {
	return creds.ss_pass[0] ? "********" : "Not set";
}
static void am_password_set(const char* text) {
	am_credential_set(creds.ss_pass, sizeof(creds.ss_pass), text);
}
static const char* am_sgdb_key_display(void) {
	static char buf[24];
	size_t len = strlen(creds.sgdb_key);
	if (len == 0)
		return "Not set";
	if (len > 4) {
		snprintf(buf, sizeof(buf), "****%s", creds.sgdb_key + len - 4);
		return buf;
	}
	return "Set";
}
static void am_sgdb_key_set(const char* text) {
	if (!text)
		return;
	// Trim surrounding whitespace
	while (*text == ' ' || *text == '\t')
		text++;
	char clean[sizeof(creds.sgdb_key)];
	snprintf(clean, sizeof(clean), "%s", text);
	size_t len = strlen(clean);
	while (len > 0 && (clean[len - 1] == ' ' || clean[len - 1] == '\t' ||
					   clean[len - 1] == '\r' || clean[len - 1] == '\n'))
		clean[--len] = '\0';

	if (len == 0) {
		creds.sgdb_key[0] = '\0';
		saveCredentials();
		am_sync_rows();
		return;
	}

	if (ScraperAPI_isOnline()) {
		UI_renderLoadingOverlay(screen, "SteamGridDB", "Checking API key...");
		GFX_flip(screen);
		SgdbKeyResult r = ScraperSources_checkSgdbKey(clean);
		if (r == SGDB_KEY_BAD) {
			showNotice("Invalid key", "SteamGridDB refused this API key", 1500);
			return;
		}
		snprintf(creds.sgdb_key, sizeof(creds.sgdb_key), "%s", clean);
		saveCredentials();
		showNotice("SteamGridDB",
				   r == SGDB_KEY_OK ? "API key verified and saved"
									: "API key saved (could not verify now)",
				   1000);
	} else {
		snprintf(creds.sgdb_key, sizeof(creds.sgdb_key), "%s", clean);
		saveCredentials();
		showNotice("SteamGridDB", "API key saved", 800);
	}
	am_sync_rows();
}
static void am_sgdb_remove(void) {
	creds.sgdb_key[0] = '\0';
	saveCredentials();
	am_sync_rows();
}
static const char* am_requests_display(void) {
	static char buf[32];
	if (user_info_fetched && cached_user_info.valid)
		snprintf(buf, sizeof(buf), "%d", cached_user_info.requests_today);
	else
		snprintf(buf, sizeof(buf), "—");
	return buf;
}
static const char* am_max_requests_display(void) {
	static char buf[32];
	if (user_info_fetched && cached_user_info.valid)
		snprintf(buf, sizeof(buf), "%d", cached_user_info.max_requests_per_day);
	else
		snprintf(buf, sizeof(buf), "—");
	return buf;
}
static void am_reset_artwork(void) {
	resetArtworkFlow();
}
static void am_logout(void) {
	creds.ss_user[0] = '\0';
	creds.ss_pass[0] = '\0';
	saveCredentials();
	user_info_fetched = false;
	cached_user_info = (ScraperUserInfo){0};
	am_sync_rows(); // the account's rows go; the cursor settles on a row still shown
}

static void am_build_settings_page(void) {
	int idx = 0;
	SettingItem* it = am_settings_items;
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("Downloads");
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("3D box art", "Always downloaded", am_always_display);
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("2D box art", "Also download the flat 2D box art", am_on_off_labels, 2,
											 am_on_off_values, am_get_box2d, am_set_box2d, NULL);
	am_wheel_item = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Wheel", AM_WHEEL_DESC, am_on_off_labels, 2, am_on_off_values,
											 am_get_wheel, am_set_wheel, NULL);
	am_wheel_item->get_display = am_wheel_locked_display; // its value while locked on (ITEM_STATIC)
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Generate mix",
		"Build a screenshot + box art + wheel picture on the device for the List layout. Scraping takes longer and uses "
		"more storage",
		am_on_off_labels, 2, am_on_off_values, am_get_mix, am_set_mix, NULL);
	it[idx - 1].desc_short = "One combined picture for the List layout.";

	am_sgdb_items[0] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Square art", am_sgdb_descs[0], am_on_off_labels, 2,
											 am_on_off_values, am_get_square, am_set_square, NULL);
	am_sgdb_items[0]->get_display = am_needs_key_display;

	am_sgdb_items[1] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Landscape art", am_sgdb_descs[1], am_on_off_labels, 2,
											 am_on_off_values, am_get_landscape, am_set_landscape, NULL);
	am_sgdb_items[1]->get_display = am_needs_key_display;

	am_sgdb_items[2] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Portrait art", am_sgdb_descs[2], am_on_off_labels, 2,
											 am_on_off_values, am_get_portrait, am_set_portrait, NULL);
	am_sgdb_items[2]->get_display = am_needs_key_display;

	am_sgdb_items[3] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Hero art", am_sgdb_descs[3], am_on_off_labels, 2,
											 am_on_off_values, am_get_hero, am_set_hero, NULL);
	am_sgdb_items[3]->get_display = am_needs_key_display;

	it[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Fetch while browsing",
		"Automatically download needed art and details for the highlighted game and its neighbors when idle on WiFi",
		am_on_off_labels, 2, am_on_off_values, am_get_browse, am_set_browse, NULL);
	it[idx - 1].desc_short = "Auto-fetch needed art while browsing on WiFi.";

	it[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset artwork", "Delete every image the scraper downloaded (your own .media pictures are kept)",
		am_reset_artwork);
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("ScreenScraper account");
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"Username", "ScreenScraper username (or edit .userdata/shared/scraper.env)", am_username_display,
		am_username_set);
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"Password", "ScreenScraper password (or edit .userdata/shared/scraper.env)", am_password_display,
		am_password_set);
	am_account_items[0] = &it[idx];
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("Requests today", "API requests used today", am_requests_display);
	am_account_items[1] = &it[idx];
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("Max requests", "Daily request limit", am_max_requests_display);
	am_account_items[2] = &it[idx];
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT("Logout", "Clear saved ScreenScraper credentials", am_logout);

	it[idx++] = (SettingItem)ITEM_SECTION_INIT("SteamGridDB account");
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"API key", "SteamGridDB API key (or edit .userdata/shared/scraper.env)", am_sgdb_key_display,
		am_sgdb_key_set);
	am_sgdb_remove_item = &it[idx];
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT("Remove API key", "Clear saved SteamGridDB key", am_sgdb_remove);

	memset(&am_settings_page, 0, sizeof(am_settings_page));
	am_settings_page.title = "Artwork Manager | Settings";
	am_settings_page.items = am_settings_items;
	am_settings_page.item_count = idx;
	am_settings_page.dynamic_start = -1;
	am_settings_page.max_items = idx;
}

// The Settings page until B: the account's numbers fetched first when logged in; Generate mix or SteamGridDB key
// changes on the way can change which games/systems count as scraped or supported, so rescan on exit.
void runSettingsPage(void) {
	static bool built = false;
	if (!built) {
		settings_menu_init();
		settings_menu_set_root_back("BACK"); // B returns to Artwork Manager's menu
		am_build_settings_page();
		built = true;
	}
	bool mix_on_entry = scraper_prefs.mix;
	bool sgdb_on_entry = am_has_sgdb_key();
	if (ScraperAPI_hasUserCredentials() && !user_info_fetched)
		fetchUserInfoIfOnline();
	am_settings_page.selected = 0;
	am_settings_page.scroll = 0;
	am_sync_rows();
	UI_settingsMenuRunModal(screen, &am_settings_page, &app_quit);

	if (scraper_prefs.mix != mix_on_entry || am_has_sgdb_key() != sgdb_on_entry) {
		scanSystems();
		if (rom_count > 0 && systems_view.selected < system_count)
			scanROMs(&systems[systems_view.selected]);
	}
}
