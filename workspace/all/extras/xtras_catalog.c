// Xtras' catalog: loading ./catalog/<id>/meta.txt, the installed / latest version
// records and the background latest-release check.
#include <dirent.h>
#include <netdb.h>
#include <signal.h> // sig_atomic_t for the check thread's done flag
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h> // mkdir (state dir), stat (latest-cache TTL)
#include <time.h>	  // latest-cache TTL comparison

#include "defines.h"
#include "wget_fetch.h" // latest-release API queries (settings_updater's helper)
#include "xtras_compat.h"
#include "extras_internal.h"

// Per-entry version state lives OUTSIDE the catalog, in this dir: install.sh records the release tag
// it actually installed in <id>.version, and the background check thread below caches each repo's
// latest release tag in <id>.latest. "Update available" is simply installed != latest.
void xtras_state_dir(char* buf, size_t n) {
	snprintf(buf, n, "%s/xtras", SHARED_USERDATA_PATH);
}
// Latest-release cache freshness window: within it the check thread skips
// the GitHub API entirely (rate limit is 60/hr/IP unauthenticated - ample,
// but re-hitting it on every app open is still pointless).
#define LATEST_CACHE_TTL_S 3600

AddonEntry entries[MAX_ENTRIES] = {0};
int entry_count = 0;

// First line of a small state file -> out (newline stripped). false (and an
// empty out) when the file is missing/unreadable/empty.
static bool read_line_file(const char* path, char* out, int out_size) {
	out[0] = '\0';
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	bool ok = fgets(out, out_size, f) != NULL;
	fclose(f);
	if (!ok) {
		out[0] = '\0';
		return false;
	}
	char* nl = strchr(out, '\n');
	if (nl)
		*nl = '\0';
	return out[0] != '\0';
}

// Installed-version record, written by install.sh to the xtras state dir.
// Falls back to the legacy marker (.nx_addon_version inside
// the entry's data dir) and migrates the value forward so cards that only
// have that one keep reading as installed; the legacy file itself is
// left for uninstall.sh to clear (and for an older Xtras.pak to read, if
// the system is ever downgraded).
void read_installed(AddonEntry* e) {
	char state_dir[MAX_PATH];
	xtras_state_dir(state_dir, sizeof(state_dir));
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/%s.version", state_dir, e->id);
	if (read_line_file(path, e->installed, sizeof(e->installed)))
		return;

	char legacy[MAX_PATH];
	snprintf(legacy, sizeof(legacy),
			 "%s/Roms/" EXTRAS_ROMS_DIRNAME "/.data/%s/.nx_addon_version",
			 SDCARD_PATH, e->id);
	if (!read_line_file(legacy, e->installed, sizeof(e->installed)))
		return;

	// One-time forward migration; best-effort (a read-only card just retries
	// next launch). SHARED_USERDATA_PATH itself always exists on a booted card.
	mkdir(state_dir, 0755);
	FILE* out = fopen(path, "w");
	if (out) {
		fprintf(out, "%s\n", e->installed);
		fclose(out);
	}
}

// Latest upstream release tag, cached by the background check thread.
void read_latest(AddonEntry* e) {
	char state_dir[MAX_PATH];
	xtras_state_dir(state_dir, sizeof(state_dir));
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/%s.latest", state_dir, e->id);
	read_line_file(path, e->latest, sizeof(e->latest));
}

// Tag comparison ignores a leading v/V: upstream tagging drifts between
// "v0.2.4" and "0.2.4" (the v is a convention some releases forget), and a
// spelling-only difference must not read as an update. The guard on [1]
// keeps a literal "v" tag intact.
static const char* tag_norm(const char* tag) {
	return (tag[0] == 'v' || tag[0] == 'V') && tag[1] ? tag + 1 : tag;
}

// The one predicate behind the "Update Available" group, the row badge and
// the detail page's UPDATE action: a tracked entry is updatable once both
// tags are known and differ (plain inequality, no semver parsing, but
// v-prefix-insensitive: see tag_norm).
bool entry_update_available(const AddonEntry* e) {
	return e->installed[0] && e->latest[0] &&
		   strcmp(tag_norm(e->installed), tag_norm(e->latest)) != 0;
}

// --- background latest-release check --------------------------------------
// One sweep per app open (same worker-thread shape as settings_updater.c's
// download thread): for every repo-tracked entry whose <id>.latest cache is
// stale, fetch the repo's latest-release JSON and rewrite the cache with its
// tag_name. The thread only ever touches the cache FILES - never entries[]
// - and raises latest_check_done when the sweep ends; run_list's loop sees
// the flag, re-reads the caches into entries[] and rebuilds its rows. That
// file-based handoff is the whole synchronization story: no locks, no
// shared mutable state beyond one sig_atomic_t flag.
//
// Offline behaviour: a single getaddrinfo() gate skips the entire sweep
// (and each wget_fetch failure just leaves that entry's cache alone), so
// stale-or-missing info degrades to "no update shown" - it never blocks the
// UI or surfaces an error. The flag is raised on every exit path so nothing
// waits forever.
volatile sig_atomic_t latest_check_done = 0;

// The thread's private snapshot of each tracked entry's id+repo, filled by
// main() BEFORE the thread starts. entries[] itself is off-limits to the
// thread: run_detail's post-install path calls catalog_load(), which
// rewrites entries[] while a slow sweep may still be running.
CheckItem check_items[MAX_ENTRIES] = {0};
int check_count = 0;

void* latest_check_thread(void* arg) {
	(void)arg;
	struct addrinfo* res = NULL;
	struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
	if (getaddrinfo("api.github.com", "443", &hints, &res) != 0 || !res) {
		latest_check_done = 1;
		return NULL;
	}
	freeaddrinfo(res);

	char state_dir[MAX_PATH];
	xtras_state_dir(state_dir, sizeof(state_dir));
	mkdir(state_dir, 0755); // best-effort; parent always exists on a booted card

	time_t now = time(NULL);
	for (int i = 0; i < check_count; i++) {
		char cache[MAX_PATH];
		snprintf(cache, sizeof(cache), "%s/%s.latest", state_dir, check_items[i].id);
		struct stat st;
		if (stat(cache, &st) == 0 && now - st.st_mtime < LATEST_CACHE_TTL_S)
			continue;

		char url[256];
		snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest",
				 check_items[i].repo);
		// 64 KB holds any realistic release JSON (asset lists included);
		// wget_fetch truncates beyond that, which at worst loses trailing
		// assets - tag_name sits at the top of the document.
		static uint8_t buf[64 * 1024];
		int n = wget_fetch(url, buf, sizeof(buf) - 1);
		if (n <= 0)
			continue;
		buf[n] = '\0';

		char* tag = strstr((char*)buf, "\"tag_name\"");
		if (!tag)
			continue;
		tag = strchr(tag + 10, '"'); // opening quote of the value
		if (!tag)
			continue;
		tag++;
		char* end = strchr(tag, '"');
		if (!end || end == tag || end - tag >= 64)
			continue;

		FILE* f = fopen(cache, "w");
		if (f) {
			fprintf(f, "%.*s\n", (int)(end - tag), tag);
			fclose(f);
		}
	}
	latest_check_done = 1;
	return NULL;
}

void catalog_load(void) {
	entry_count = 0;
	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s/catalog", pak_dir);
	DIR* d = opendir(dir);
	if (!d)
		return;
	struct dirent* de;
	while ((de = readdir(d)) && entry_count < MAX_ENTRIES) {
		if (de->d_name[0] == '.')
			continue;
		char meta[MAX_PATH];
		snprintf(meta, sizeof(meta), "%s/%s/meta.txt", dir, de->d_name);
		AddonEntry* e = &entries[entry_count];
		memset(e, 0, sizeof(*e));
		snprintf(e->id, sizeof(e->id), "%s", de->d_name);
		if (!xtras_meta_parse(meta, e))
			continue;
		e->compatible = xtras_platform_compatible(e->platforms, PLATFORM);
		// Resolve version_source default: explicit internal wins; else an entry
		// with a repo is external; else (no repo) internal.
		if (!e->version_internal && e->repo[0] == '\0')
			e->version_internal = true;

		read_installed(e);
		if (e->version_internal)
			// Internal entries have no network "latest": our catalog version IS
			// the latest. Reusing e->latest keeps entry_update_available and the
			// list grouping unchanged.
			snprintf(e->latest, sizeof(e->latest), "%s", e->version);
		else
			read_latest(e);
		entry_count++;
	}
	closedir(d);
	qsort(entries, entry_count, sizeof(entries[0]), xtras_entry_cmp);
}
