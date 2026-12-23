// The rom index (Search, the Games tab) and the Consoles list: scanned from the card, cached with a fingerprint of
// their sources, and read back.

#include "content_internal.h"

#include <dirent.h>
#include <sys/stat.h>
#include <stdint.h>
#include <inttypes.h>
#include "defines.h"
#include "utils.h"
#include <stdbool.h>
#include <unistd.h>
#include "content.h"
#include "arcade_names.h"
#include "emulist_model.h"
#include "entry_cache.h"
#include "entry_names.h"
#include "games_sort.h"
#include "api.h"

///////////////////////////////////////
// The rom caches (the rom index and the Consoles list)

// The caches persist across boots, so they are only trusted while nothing
// they were built from has changed: the console dirs under Roms (rom
// add/remove bumps the dir mtime), Roms/map.txt (console aliases), each
// per-console Roms/<Console>/map.txt (rom aliases), the Emus pak roots
// consulted by hasEmu (pak add/remove), and the res/arcade name tables.
// In-app mutations go through Content_invalidateEmulist and don't rely on
// this check; the fingerprint itself is taken once per process and kept
// until one of them (or Content_sourcesChanged) says a source changed.
//
// Change detection is by EQUALITY of a fingerprint of the source mtimes that
// is recorded in the cache file, not by "source newer than cache": a source
// carrying a bogus future mtime (seen in the wild: an Emus dir dated 2098,
// FAT keeps whatever a copy tool writes) is "newer" forever, which forced a
// full rescan on every boot and left Search permanently empty. The sum is
// order-independent so readdir order does not matter. The fingerprint is also
// seeded with a schema tag (CACHE_SCHEMA_TAG) so a change to the index-building
// logic invalidates stale caches too.

// Bump this whenever the index-building logic changes, so existing caches are
// rebuilt once after an upgrade without users clearing them.
#define CACHE_SCHEMA_TAG "romindex-v8"
static uint64_t fnv1a64(const char* str) {
	uint64_t h = 0xCBF29CE484222325ULL;
	for (; *str; str++)
		h = (h ^ (unsigned char)*str) * 0x100000001B3ULL;
	return h;
}

// st: path's stat, NULL when it is missing, which still contributes (a pak root appearing is a change)
static void fingerprintMixStat(uint64_t* fp, const char* path, const struct stat* st) {
	uint64_t mtime = st ? (uint64_t)st->st_mtime + 1 : 0;
	*fp += fnv1a64(path) ^ (mtime * 0x9E3779B97F4A7C15ULL);
}

static void fingerprintMix(uint64_t* fp, const char* path) {
	struct stat st;
	fingerprintMixStat(fp, path, stat(path, &st) == 0 ? &st : NULL);
}

static uint64_t cacheSourcesFingerprint(void) {
	// one line per walk: a boot into Consoles should log exactly one (the emulist memo), so a second
	// one on a tab switch or a reload is a regression
	LOG_info("content: rom cache fingerprint\n");
	uint64_t fp = fnv1a64(CACHE_SCHEMA_TAG);
	char roms_map_path[MAX_PATH];
	snprintf(roms_map_path, sizeof(roms_map_path), "%s/map.txt", ROMS_PATH);
	char paks_emus_path[MAX_PATH];
	snprintf(paks_emus_path, sizeof(paks_emus_path), "%s/Emus", PAKS_PATH);
	char sdcard_emus_path[MAX_PATH];
	snprintf(sdcard_emus_path, sizeof(sdcard_emus_path), "%s/Emus", SDCARD_PATH);
	char sdcard_emus_plat_path[MAX_PATH];
	snprintf(sdcard_emus_plat_path, sizeof(sdcard_emus_plat_path), "%s/Emus/%s", SDCARD_PATH, PLATFORM);
	const char* const source_paths[] = {
		ROMS_PATH,
		roms_map_path,
		paks_emus_path,
		sdcard_emus_path,
		sdcard_emus_plat_path,
	};
	for (size_t i = 0; i < sizeof(source_paths) / sizeof(source_paths[0]); i++)
		fingerprintMix(&fp, source_paths[i]);

	// arcade name tables: an update that replaces one changes its mtime but
	// not the directory's, so mix each file
	char arcade_path[MAX_PATH];
	snprintf(arcade_path, sizeof(arcade_path), "%s/arcade", RES_PATH);
	DIR* arcade_dh = opendir(arcade_path);
	if (arcade_dh) {
		struct dirent* adp;
		char table_path[MAX_PATH];
		while ((adp = readdir(arcade_dh)) != NULL) {
			if (hide(adp->d_name))
				continue;
			snprintf(table_path, sizeof(table_path), "%s/%s", arcade_path, adp->d_name);
			fingerprintMix(&fp, table_path);
		}
		closedir(arcade_dh);
	}

	DIR* dh = opendir(ROMS_PATH);
	if (!dh)
		return 0; // no Roms dir: never matches a recorded fingerprint
	struct dirent* dp;
	char path[MAX_PATH];
	char map_path[MAX_PATH];
	struct stat st;
	while ((dp = readdir(dh)) != NULL) {
		if (hide(dp->d_name))
			continue;
		snprintf(path, sizeof(path), "%s/%s", ROMS_PATH, dp->d_name);
		if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
			fingerprintMixStat(&fp, path, &st);
			// per-console map.txt: appearing, vanishing, or being edited all
			// change the fingerprint (a missing file is a stable contribution)
			snprintf(map_path, sizeof(map_path), "%s/map.txt", path);
			fingerprintMix(&fp, map_path);
		}
	}
	closedir(dh);
	return fp;
}

// The walk above is a stat per source (the 5 roots, each arcade table, and the folder and its map.txt per Roms
// entry), and the Consoles memo, Search, and Delete (before and after) each need it. It is
// taken once and kept like the memo: out-of-band card edits are picked up at the next nextui start, which follows
// every game, and every in-app write to a source clears it -- Content_sourcesChanged (an edited map.txt: Rename),
// Content_invalidateEmulist (Refresh games), Content_forgetRom (the delete and its map.txt clean-up).
// UI thread only.
static uint64_t src_fp = 0;
static bool src_fp_valid = false;

static uint64_t sourcesFingerprint(void) {
	if (!src_fp_valid) {
		src_fp = cacheSourcesFingerprint();
		src_fp_valid = true;
	}
	return src_fp;
}

void Content_sourcesChanged(void) {
	src_fp_valid = false;
}

#define CACHE_FP_PREFIX ENTRY_CACHE_FP_PREFIX

// Doubles *cap until `need` more bytes (and a NUL) fit after len; false (the buffer freed) when out of memory.
static bool cacheBufReserve(char** buf, size_t* cap, size_t len, size_t need) {
	while (len + need + 1 > *cap) {
		char* grown = realloc(*buf, *cap * 2);
		if (!grown) {
			free(*buf);
			return false;
		}
		*buf = grown;
		*cap *= 2;
	}
	return true;
}

// serialize entries as "path\tname\n" lines and stage via writeFileAtomic so a
// power cut can never leave a truncated cache. Only the rom index uses it, and an empty one is written too (just the
// "#fp=" header): the Consoles cache written beside it may still list consoles (folders holding no game file), and
// refusing would leave the previous scan's index on the card for Search to read back. readEntryCacheFile never trusts an
// empty index, so Search's rebuild finds it empty and shows no results, without a rescan.
static void writeEntryCache(const char* cache_path, Array* entries, uint64_t fp) {
	size_t cap = 16384, len = 0;
	char* buf = malloc(cap);
	if (!buf)
		return;
	len += snprintf(buf, cap, CACHE_FP_PREFIX "%016" PRIx64 "\n", fp);
	for (int i = 0; i < entries->count; i++) {
		Entry* entry = entries->items[i];
		if (!cacheBufReserve(&buf, &cap, len, strlen(entry->path) + strlen(entry->name) + 2))
			return;
		size_t row = len + strlen(entry->path) + 1;
		len += snprintf(buf + len, cap - len, "%s\t%s\n", entry->path, entry->name);
		Emulist_blankField(buf + row, strlen(entry->name)); // a tab or newline in a name would split the row
	}
	writeFileAtomic(cache_path, buf, len);
	free(buf);
}

typedef struct {
	Array* entries;
	int type;
	const char* query; // only the rows matching it are kept (NULL or "": all)
} EntryCacheRead;

static void readEntryCacheCb(char* path, char* name, void* ctx) {
	EntryCacheRead* read = ctx;
	// match the label ("Metal Slug (Arcade)") or the raw filename ("mslug"), so an aliased rom still surfaces under
	// its on-disk name
	if (read->query && read->query[0] && !containsString(name, (char*)read->query) &&
		!containsString((char*)baseName(path), (char*)read->query))
		return;
	EntryArray_push(read->entries, Entry_newNamed(path, read->type, name));
}

// Shared reader for the "path\tname\n" caches writeEntryCache emits. Returns
// NULL when the cache is missing, malformed, or empty; otherwise an Array of
// Entry_newNamed(path, type, name). With expect_fp set, the recorded source
// fingerprint must match it (else NULL — stale, or a pre-fingerprint file);
// NULL expect_fp skips the check, for callers that just (re)built the file.
// With a query, only its matches come back: an empty Array when a good cache has none.
static Array* readEntryCacheFile(const char* cache_path, int type, const uint64_t* expect_fp, const char* query) {
	EntryCacheRead read = {Array_new(), type, query};
	int count = EntryCache_forEachLine(cache_path, expect_fp, readEntryCacheCb, &read);
	if (count <= 0) { // missing/stale/malformed; an empty cache is never trusted either: force rescan
		EntryArray_free(read.entries);
		return NULL;
	}
	return read.entries;
}

///////////////////////////////////////
// The Consoles list memo and its cache (emulist_model.h)

// The Consoles rows, validated against the card once per process: the fingerprint walks every Roms folder, too
// much for each tab switch onto Consoles and every MenuTabs_reload. In-app changes clear the memo
// (Content_invalidateEmulist, Content_forgetRom, a stale Search index); out-of-band card edits are picked up at the
// next nextui start, which follows every game. A rename keeps the rows (its labels are read from map.txt as each list
// is built) but clears the fingerprint (sourcesFingerprint), so Search sees its index is stale.
// UI thread only.
static Array* emu_memo = NULL; // Entries as the Consoles tab lists them (path, type, name)
static int* emu_counts = NULL; // per memo row: the games opening it lists (the cache's third column)
static uint64_t emu_fp = 0;	   // the fingerprint the rows were read or scanned against
static bool emu_valid = false;
static unsigned lib_gen = 0; // bumped on every drop and refill, so cached Consoles roots know they are stale
static char library_fp[32] = "";

static void dropEmulistMemo(void) {
	if (emu_valid)
		lib_gen++; // a Consoles root built on these rows is stale from now, refilled or not
	if (emu_memo)
		EntryArray_free(emu_memo);
	emu_memo = NULL;
	free(emu_counts);
	emu_counts = NULL;
	emu_fp = 0;
	emu_valid = false;
	library_fp[0] = '\0';
}

static void ensureEmulist(void);

// "path\tname\tcount\n" rows after the "#fp=" header. It refuses an empty list: readEmulistCache never trusts
// one, so no consoles rescans each start (and finds any that appear).
static void writeEmulistCache(Array* entries, const int* counts, uint64_t fp) {
	if (entries->count == 0)
		return;
	size_t cap = 16384, len = 0;
	char* buf = malloc(cap);
	if (!buf)
		return;
	len += snprintf(buf, cap, CACHE_FP_PREFIX "%016" PRIx64 "\n", fp);
	for (int i = 0; i < entries->count; i++) {
		Entry* entry = entries->items[i];
		if (!cacheBufReserve(&buf, &cap, len, strlen(entry->path) + strlen(entry->name) + 16))
			return;
		len += Emulist_formatRow(entry->path, entry->name, counts[i], buf + len, cap - len);
	}
	writeFileAtomic(EMULIST_CACHE_PATH, buf, len);
	free(buf);
}

typedef struct {
	Array* entries;
	int* counts;
	int cap;
	bool bad;
} EmulistRead;

static void readEmulistCb(char* path, char* name, void* ctx) {
	EmulistRead* read = ctx;
	if (read->bad)
		return;
	// EntryCache_forEachLine split at the first tab, so `name` is "name\tcount": rejoin and parse the row
	char line[MAX_PATH * 2 + 24];
	char *row_path, *row_name;
	int count;
	if ((size_t)snprintf(line, sizeof(line), "%s\t%s", path, name) >= sizeof(line) ||
		!Emulist_parseRow(line, &row_path, &row_name, &count)) {
		read->bad = true; // a pre-count cache or a damaged row: rescan
		return;
	}
	if (read->entries->count == read->cap) {
		int cap = read->cap ? read->cap * 2 : 64;
		int* grown = realloc(read->counts, cap * sizeof(int));
		if (!grown) {
			read->bad = true;
			return;
		}
		read->counts = grown;
		read->cap = cap;
	}
	read->counts[read->entries->count] = count;
	EntryArray_push(read->entries, Entry_newNamed(row_path, ENTRY_DIR, row_name));
}

// The emulist rows recorded against fp, or NULL (forcing a rescan) when the file is missing, stale,
// empty, or has any row that isn't "path\tname\tcount".
static Array* readEmulistCache(uint64_t fp, int** counts_out) {
	EmulistRead read = {Array_new(), NULL, 0, false};
	int rows = EntryCache_forEachLine(EMULIST_CACHE_PATH, &fp, readEmulistCb, &read);
	if (rows <= 0 || read.bad) {
		EntryArray_free(read.entries);
		free(read.counts);
		return NULL;
	}
	*counts_out = read.counts;
	return read.entries;
}

const char* Content_libraryFingerprint(void) {
	ensureEmulist();
	if (!library_fp[0]) {
		// an empty library is still a library, so counts of pak-only collections stay cacheable
		if (emu_memo->count == 0)
			snprintf(library_fp, sizeof(library_fp), "empty");
		else
			snprintf(library_fp, sizeof(library_fp), "%016" PRIx64, emu_fp);
	}
	return library_fp;
}

int Content_consoleGameCount(const Entry* console_row) {
	if (!console_row || !console_row->path || !isConsoleDir(console_row->path))
		return -1;
	ensureEmulist();
	for (int i = 0; i < emu_memo->count; i++) {
		if (exactMatch(((Entry*)emu_memo->items[i])->path, console_row->path))
			return emu_counts ? emu_counts[i] : 0;
	}
	// a console folder that lost the display-name dedupe (a pinned "(MD)" beside a listed "(GPGX)") opens
	// the same merged list as the row that won it: getEntries collates by prefix (Emulist_collates)
	char want[MAX_PATH], have[MAX_PATH];
	Emulist_collatedPrefix(console_row->path, want, sizeof(want));
	for (int i = 0; i < emu_memo->count; i++) {
		Emulist_collatedPrefix(((Entry*)emu_memo->items[i])->path, have, sizeof(have));
		if (strcasecmp(want, have) == 0)
			return emu_counts ? emu_counts[i] : 0;
	}
	return 0; // not listed under Consoles: no emulator, or no roms
}

// readEntryCacheFile plus the staleness gate: NULL (forcing a rescan) when any
// cache source changed since the file was written.
static Array* readRomIndexCache(const char* query) {
	uint64_t fp = sourcesFingerprint();
	return readEntryCacheFile(ROMINDEX_CACHE_PATH, ENTRY_ROM, &fp, query);
}

void Content_invalidateEmulist(void) {
	unlink(EMULIST_CACHE_PATH);
	unlink(ROMINDEX_CACHE_PATH);
	Content_sourcesChanged(); // Refresh games also picks up card edits made over SFTP since the start
	dropEmulistMemo();
}

bool Content_romCachesFresh(void) {
	uint64_t now = sourcesFingerprint(), index_fp = 0, emulist_fp = 0;
	return now && EntryCache_readFp(ROMINDEX_CACHE_PATH, &index_fp) && index_fp == now &&
		   EntryCache_readFp(EMULIST_CACHE_PATH, &emulist_fp) && emulist_fp == now;
}

void Content_forgetRom(const char* removed_path, bool caches_were_fresh) {
	// the delete and its map.txt clean-up both changed fingerprint sources: the restamp below takes it anew
	Content_sourcesChanged();
	if (removed_path && exists((char*)removed_path)) {
		// the delete failed (a read-only card) or only half-removed a folder game: the rom is still on the
		// card, so its rows must not be dropped. The map.txt/collection clean-up still ran, so the caches
		// can't be restamped as fresh either: invalidate, and the next getRoms rescans what is really there.
		Content_invalidateEmulist();
		return;
	}
	size_t root_len = strlen(ROMS_PATH);
	if (!caches_were_fresh || !removed_path || strncmp(removed_path, ROMS_PATH, root_len) != 0 ||
		removed_path[root_len] != '/') {
		// a stale index is rebuilt by the next getRoms (its fingerprint no longer matches)
		dropEmulistMemo();
		return;
	}
	// the console folder: a deletion that empties it changes what the Consoles tab lists, so rescan
	char folder[MAX_PATH];
	snprintf(folder, sizeof(folder), "%s", removed_path + root_len + 1);
	folder[strcspn(folder, "/")] = '\0';
	if (!folder[0] || !hasRoms(folder)) {
		Content_invalidateEmulist();
		return;
	}
	// Both caches were current before the delete and the delete (plus its map.txt clean-up) is the only
	// change since, so the index minus the removed rows, stamped with today's fingerprint, is what a
	// rescan would produce. The index goes first: a crash in between leaves the emulist stale, and a
	// stale emulist forces the full rescan.
	// The emulist's count column drops by the index rows removed, on every row that collates the folder
	// (Emulist_adjustCount), so the counts stay what a rescan would write.
	uint64_t fp = sourcesFingerprint();
	char folder_path[MAX_PATH];
	snprintf(folder_path, sizeof(folder_path), "%s/%s", ROMS_PATH, folder);
	int dropped = 0;
	if (!fp || EntryCache_rewrite(ROMINDEX_CACHE_PATH, fp, removed_path, &dropped, NULL, 0) <= 0 ||
		EntryCache_rewrite(EMULIST_CACHE_PATH, fp, NULL, NULL, folder_path, dropped) <= 0) {
		Content_invalidateEmulist();
		return;
	}
	dropEmulistMemo(); // the next read takes the restamped emulist against fp, kept (lib_gen moves on)
}

Array* Content_searchRoms(const char* query) {
	Array* results = readRomIndexCache(query);
	if (!results) {
		// Force a build by calling getRoms() (which populates both caches). The memo must go first: it
		// was validated earlier this process, and an in-app ROM rename since (an edited map.txt, part of
		// the fingerprint, which Content_sourcesChanged made us retake) leaves it looking valid while the
		// index is stale -- getRoms would then return the memo, never rescan, and Search would keep the
		// old label.
		dropEmulistMemo();
		Array* consoles = getRoms();
		EntryArray_free(consoles);
		// just written: no staleness gate
		results = readEntryCacheFile(ROMINDEX_CACHE_PATH, ENTRY_ROM, NULL, query);
		if (!results)
			return Array_new();
	}
	return results;
}

// A Games row with its label split for Content_compareGames (name and tag share one allocation).
typedef struct {
	Entry* entry;
	char* name;
	char* tag;
} GameKey;

static int compareGameKey(const void* a, const void* b) {
	const GameKey* x = a;
	const GameKey* y = b;
	int c = Content_compareGames(x->name, x->tag, y->name, y->tag);
	if (c)
		return c;
	// a total order, so qsort is deterministic (as EntryArray_sort): same-name rows stay adjacent for Directory_index's
	// run labels and keep one order from boot to boot
	c = strcmp(x->entry->name, y->entry->name);
	return c ? c : strcmp(x->entry->path, y->entry->path);
}

Array* Content_allGames(void) {
	Array* games = Content_searchRoms("");
	int n = games->count;
	if (n < 2)
		return games;
	GameKey* keys = calloc((size_t)n, sizeof(GameKey));
	if (!keys)
		return games; // out of memory: the index's own order
	int made = 0;
	for (; made < n; made++) {
		Entry* e = games->items[made];
		size_t len = strlen(e->name) + 1;
		char* buf = malloc(len * 2);
		if (!buf)
			break;
		keys[made] = (GameKey){e, buf, buf + len};
		Content_splitGameLabel(e->name, keys[made].name, len, keys[made].tag, len);
	}
	if (made == n) {
		qsort(keys, (size_t)n, sizeof(GameKey), compareGameKey);
		for (int i = 0; i < n; i++)
			games->items[i] = keys[i].entry;
	}
	for (int i = 0; i < made; i++)
		free(keys[i].name);
	free(keys);
	return games;
}

// Scan one console folder and push one search-index Entry per rom, each named
// "<rom label> (<TAG>)". The TAG is the folder's parenthesised emulator tag
// (getEmuName), or the folder name itself when it has none; it is used instead
// of the console's display name because it is short (so long console names
// never truncate) and because sibling folders differ only by their tag, so it
// disambiguates the same ROM indexed from several cores.
// Per-console Roms/<Console>/map.txt aliases and folder sort prefixes (e.g.
// "001)Game Boy (GB)") are resolved here at index time, so Search matches and
// shows the same names as the folder views.
static void indexRomDir(Array* rom_index, const char* dir_path) {
	DIR* rom_dh = opendir(dir_path);
	if (!rom_dh)
		return;

	// the suffix for every rom in this folder: its emulator tag, sort prefix
	// stripped (getEmuName already returns the folder name when there's no tag)
	char tag_buf[MAX_PATH];
	getEmuName(dir_path, tag_buf);
	char* tag = tag_buf;
	trimSortingMeta(&tag);

	// per-console aliases: the same map.txt the folder view honours
	char map_path[MAX_PATH];
	snprintf(map_path, sizeof(map_path), "%s/map.txt", dir_path);
	Hash* rom_map = EntryNames_readMap(map_path);

	ArcadeIndexRow* arcade_rows = NULL;
	int arcade_count = 0;
	int arcade_cap = 0;

	struct dirent* rom_dp;
	char rom_path[MAX_PATH];
	while ((rom_dp = readdir(rom_dh)) != NULL) {
		if (hide(rom_dp->d_name))
			continue;

		snprintf(rom_path, sizeof(rom_path), "%s/%s", dir_path, rom_dp->d_name);

		// Directory_index keys aliases by the entry's last path component,
		// which for a folder game is the directory name — so this matches.
		const char* alias = rom_map ? Hash_get(rom_map, rom_dp->d_name) : NULL;
		bool from_arcade = false;
		if (!alias) {
			alias = arcadeName(rom_path); // same fallback as Directory_index
			from_arcade = alias != NULL;
		}
		if (alias && hide((char*)alias))
			continue; // folder view filters hidden aliases; search must too

		if (direntIsDir(dir_path, rom_dp)) {
			// folder game (e.g. Game/Game.m3u): index the resolved
			// cue/m3u so multi-disc games are searchable too
			char resolved[MAX_PATH];
			if (!dirGameFile(rom_path, resolved))
				continue;
			snprintf(rom_path, sizeof(rom_path), "%s", resolved);
		}

		char display_name[MAX_PATH];
		char* rom_label;
		if (alias) {
			rom_label = (char*)alias;
		} else {
			getDisplayName(rom_path, display_name);
			rom_label = display_name;
		}
		trimSortingMeta(&rom_label);
		char full_display[MAX_PATH];
		snprintf(full_display, sizeof(full_display), "%s (%s)", rom_label, tag);

		Entry* entry = Entry_newNamed(rom_path, ENTRY_ROM, full_display);
		if (!EntryArray_push(rom_index, entry))
			continue; // out of memory: the row is left out (and freed)

		if (from_arcade) {
			if (arcade_count == arcade_cap) {
				int cap = arcade_cap ? arcade_cap * 2 : 64;
				ArcadeIndexRow* grown = realloc(arcade_rows, cap * sizeof(ArcadeIndexRow));
				if (!grown)
					continue; // out of memory: this row just keeps its plain title
				arcade_rows = grown;
				arcade_cap = cap;
			}
			arcade_rows[arcade_count].title = alias;
			arcade_rows[arcade_count].qualifier = ArcadeNames_getQualifier(arcadeTable(rom_path), rom_dp->d_name);
			arcade_rows[arcade_count].entry = entry;
			arcade_count++;
		}
	}
	closedir(rom_dh);
	if (arcade_count > 1)
		labelArcadeIndexRows(arcade_rows, arcade_count, tag);
	free(arcade_rows);
	if (rom_map)
		Hash_free(rom_map);
}

// Records how many rom-index rows one indexRomDir call added for a folder (scanRoms' count tally).
typedef struct {
	const char** paths;
	int* counts;
	int len, cap;
} FolderTally;

// False when out of memory (the folder isn't tallied): scanRoms then writes no counts, so the next start rescans
// rather than trusting a count that is too low.
static bool tallyFolder(FolderTally* tally, const char* path, int added) {
	if (tally->len == tally->cap) {
		int cap = tally->cap ? tally->cap * 2 : 64;
		// each array grows on its own, and keeps its old block when its realloc fails: cap only moves once both
		// hold cap rows
		const char** paths = realloc(tally->paths, cap * sizeof(*paths));
		if (!paths)
			return false;
		tally->paths = paths;
		int* counts = realloc(tally->counts, cap * sizeof(*counts));
		if (!counts)
			return false;
		tally->counts = counts;
		tally->cap = cap;
	}
	tally->paths[tally->len] = path;
	tally->counts[tally->len] = added;
	tally->len++;
	return true;
}

// The full filesystem scan behind a stale emulist: builds the Consoles rows, rewrites both caches stamped
// with fp and returns the rows; *counts_out (caller frees) gets each row's game count, aligned with the rows.
// fp must be taken BEFORE the scan, so anything that changes mid-scan mismatches on the next read.
static Array* scanRoms(uint64_t fp, int** counts_out) {
	Array* entries = Array_new();
	// declared outside the if so it survives an opendir failure; freed after
	// the ROM-index block below
	Array* sibling_dirs = Array_new();
	DIR* dh = opendir(ROMS_PATH);
	if (dh) {
		struct dirent* dp;
		char full_path[MAX_PATH];
		snprintf(full_path, sizeof(full_path), "%s/", ROMS_PATH);
		char* tmp = full_path + strlen(full_path);

		Array* emus = Array_new();
		size_t remaining = sizeof(full_path) - (tmp - full_path);
		while ((dp = readdir(dh)) != NULL) {
			if (hide(dp->d_name))
				continue;
			if (hasRoms(dp->d_name)) {
				strncpy(tmp, dp->d_name, remaining - 1);
				full_path[MAX_PATH - 1] = '\0';
				EntryArray_push(emus, Entry_new(full_path, ENTRY_DIR));
			}
		}
		closedir(dh);

		EntryArray_sort(emus);
		Entry* prev_entry = NULL;
		for (int i = 0; i < emus->count; i++) {
			Entry* entry = emus->items[i];
			if (prev_entry && exactMatch(prev_entry->name, entry->name)) {
				// siblings that lose the display-name dedupe (e.g. Sega Genesis
				// (MD) when Sega Genesis (GPGX) survived) are still scanned for
				// the search index under the survivor's label, mirroring
				// getEntries' collation
				EntryArray_push(sibling_dirs, entry);
				continue;
			}
			if (EntryArray_push(entries, entry))
				prev_entry = entry;
		}
		Array_free(emus);
	}

	char map_path[MAX_PATH];
	snprintf(map_path, sizeof(map_path), "%s/map.txt", ROMS_PATH);
	Hash* map = entries->count > 0 ? EntryNames_readMap(map_path) : NULL;
	if (map) {
		bool resort = false;
		for (int i = 0; i < entries->count; i++) {
			Entry* entry = entries->items[i];
			char* slash = strrchr(entry->path, '/');
			if (!slash)
				continue;
			char* filename = slash + 1;
			char* alias = Hash_get(map, filename);
			if (alias) {
				free(entry->name);
				entry->name = strdup(alias);
				resort = true;
			}
		}
		if (resort)
			EntryArray_sort(entries);
		Hash_free(map);
	}

	// one count per row, written as the emulist's third column (never NULL, even for no rows)
	int* counts = calloc(entries->count + 1, sizeof(int));
	*counts_out = counts;
	bool counts_ok = counts != NULL;

	// Build ROM index: scan every console dir for individual ROMs. indexRomDir
	// pushes one entry per rom, named "<rom label> (<TAG>)".
	{
		Array* rom_index = Array_new();
		// rows added per indexed folder; a sibling indexed under two survivors is tallied twice, so the
		// collated counts match the index rows exactly
		FolderTally tally = {NULL, NULL, 0, 0};
		bool tallied = true;
		for (int i = 0; i < entries->count; i++) {
			Entry* console_entry = entries->items[i];

			int before = rom_index->count;
			indexRomDir(rom_index, console_entry->path);
			tallied = tallyFolder(&tally, console_entry->path, rom_index->count - before) && tallied;

			// Sibling folders that lost the display-name dedupe belong to this
			// console in the game list too, so index them under the same label.
			// This is the same rule the game list uses to merge sibling folders
			// (getEntries): share the path prefix up to and including the last
			// '('. Doing it here keeps search and the list agreeing on which
			// ROMs belong to a console. (A loser folder matches at most one
			// survivor prefix in practice, so no marking is needed.)
			for (int j = 0; j < sibling_dirs->count; j++) {
				Entry* sib = sibling_dirs->items[j];
				if (Emulist_collates(console_entry->path, sib->path)) {
					before = rom_index->count;
					indexRomDir(rom_index, sib->path);
					tallied = tallyFolder(&tally, sib->path, rom_index->count - before) && tallied;
				}
			}
		}
		// a folder that missed the tally (out of memory) would read too low: the rows stay at 0 for this run and the
		// emulist is left unwritten (below), so the next start rescans
		if (!tallied)
			counts_ok = false;
		if (counts_ok && entries->count > 0) {
			const char** console_paths = malloc(entries->count * sizeof(*console_paths));
			if (console_paths) {
				for (int i = 0; i < entries->count; i++)
					console_paths[i] = ((Entry*)entries->items[i])->path;
				Emulist_collateCounts(console_paths, entries->count, tally.paths, tally.counts, tally.len, counts);
				free(console_paths);
			} else {
				counts_ok = false; // rows at 0: not worth caching
			}
		}
		free(tally.paths);
		free(tally.counts);
		EntryArray_sort(rom_index);
		writeEntryCache(ROMINDEX_CACHE_PATH, rom_index, fp);
		EntryArray_free(rom_index);
	}
	EntryArray_free(sibling_dirs);

	// Write cache for next launch (refused for an empty scan — see writeEmulistCache); without counts
	// (out of memory) it is left unwritten, so the next start rescans
	if (counts_ok)
		writeEmulistCache(entries, counts, fp);

	return entries;
}

static void ensureEmulist(void) {
	if (emu_valid)
		return;
	dropEmulistMemo();
	uint64_t fp = sourcesFingerprint();
	// Both caches are written together by scanRoms; a missing rom index with a valid emulist would
	// satisfy the menu but leave Search permanently empty, so force the full rebuild that restores both.
	int* counts = NULL;
	Array* entries = exists(ROMINDEX_CACHE_PATH) ? readEmulistCache(fp, &counts) : NULL;
	if (!entries)
		entries = scanRoms(fp, &counts); // the fingerprint just taken, before the scan
	if (!counts)
		counts = calloc(entries->count + 1, sizeof(int)); // out of memory in the scan: counts read 0
	emu_memo = entries;
	emu_counts = counts;
	emu_fp = fp;
	emu_valid = true;
	lib_gen++;
}

Array* getRoms(void) {
	ensureEmulist();
	// a deep copy: the caller owns (and Directory_index annotates) its Entries; unique/alpha are
	// recomputed by Directory_index, so only what the cache holds is copied
	Array* entries = Array_new();
	for (int i = 0; i < emu_memo->count; i++) {
		Entry* entry = emu_memo->items[i];
		EntryArray_push(entries, Entry_newNamed(entry->path, entry->type, entry->name));
	}
	return entries;
}

int Content_consoleCount(void) {
	ensureEmulist();
	return emu_memo->count;
}

unsigned Content_libraryGen(void) {
	return lib_gen;
}

int Content_hasConsoles(void) {
	return Content_consoleCount() > 0;
}
