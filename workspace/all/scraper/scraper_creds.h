#ifndef SCRAPER_CREDS_H
#define SCRAPER_CREDS_H

#include <stdbool.h>
#include <stddef.h>

// Artwork Manager credentials stored as KEY=value lines in
// .userdata/shared/scraper.env (editable on the SD card or in the app).
// Kept in its own TU so host tests can link it without SDL or HTTP.
typedef struct {
	char ss_user[64];
	char ss_pass[128];
	char sgdb_key[128];
} ScraperCreds;

// Path to the shared credentials file (.userdata/shared/scraper.env).
void ScraperCreds_path(char* out, size_t out_size);

// Create an empty template file at `path` (with key definitions) if it does
// not already exist. Never overwrites an existing file. Returns true if the
// file now exists.
bool ScraperCreds_ensureFile(const char* path);

// Parse KEY=value lines from `path` into `out` (zeroed first). Ignores blank
// lines and '#' comments; trims whitespace and optional matching surrounding
// single or double quotes; handles LF and CRLF.
void ScraperCreds_loadFrom(const char* path, ScraperCreds* out);

// Write `c` atomically to `path` as the canonical scraper.env template.
bool ScraperCreds_saveTo(const char* path, const ScraperCreds* c);

// Ensure .userdata/shared/scraper.env exists and load it into `out`.
// If ScreenScraper credentials are blank in scraper.env, migrates legacy
// .userdata/shared/.scraper/ss_user.txt and ss_pass.txt when present.
void ScraperCreds_load(ScraperCreds* out);

// Save `c` to .userdata/shared/scraper.env (creating parent dirs if needed).
bool ScraperCreds_save(const ScraperCreds* c);

#endif // SCRAPER_CREDS_H
