#include <dirent.h>
#include <sys/stat.h>
#include "recents.h"
#include "defines.h"
#include "utils.h"
#include <stdbool.h>
#include "content.h"
#include "content_internal.h"
#include "shortcuts.h"
#include "config.h"
#include "collname.h"
#include "romkey.h"
#include "emulist_model.h"
#include "entry_names.h"

static bool _simple_mode = false;

static Array* getPinned(void);
static Array* getSimpleTools(void);
static Array* getCollection(char* path);
static Array* getDiscs(char* path);
static Array* getEntries(char* path);
static void addEntries(Array* entries, char* path);

void Content_setSimpleMode(bool mode) {
	_simple_mode = mode;
}

///////////////////////////////////////
// Directory indexing (the naming rules are entry_names.c's)

// The map.txt files a collection's rows take their names from, each read once per build (a collection can list many
// games across consoles; most share a handful of folders).
typedef struct {
	char dir[MAX_PATH];
	Hash* map; // NULL: no map.txt there
} AliasMap;
typedef struct {
	AliasMap* maps;
	int count;
} AliasMaps;

static Hash* aliasMapFor(AliasMaps* maps, const char* dir) {
	for (int i = 0; i < maps->count; i++)
		if (exactMatch(maps->maps[i].dir, dir))
			return maps->maps[i].map;
	char map_path[MAX_PATH];
	snprintf(map_path, sizeof(map_path), "%s/map.txt", dir);
	Hash* map = EntryNames_readMap(map_path);
	AliasMap* grown = realloc(maps->maps, (maps->count + 1) * sizeof(AliasMap));
	if (!grown) {
		if (map)
			Hash_free(map);
		return NULL; // out of memory: this row keeps its file name
	}
	maps->maps = grown;
	snprintf(maps->maps[maps->count].dir, MAX_PATH, "%s", dir);
	maps->maps[maps->count].map = map;
	maps->count++;
	return map;
}

static void aliasMapsFree(AliasMaps* maps) {
	for (int i = 0; i < maps->count; i++)
		if (maps->maps[i].map)
			Hash_free(maps->maps[i].map);
	free(maps->maps);
	maps->maps = NULL;
	maps->count = 0;
}

// A collection row's name from the game's own console list: the alias in the map.txt beside it, keyed as that list
// keys it (a folder game by its folder, see RomKey_aliasSource). NULL when the console list names it from the file.
static char* consoleAlias(AliasMaps* maps, const char* rom_path) {
	char dir[MAX_PATH], key[MAX_PATH];
	RomKey_aliasSource(rom_path, ROMS_PATH, dir, sizeof(dir), key, sizeof(key));
	Hash* map = aliasMapFor(maps, dir);
	return map ? Hash_get(map, key) : NULL;
}

static void Directory_index(Directory* self) {
	int is_collection = prefixMatch(COLLECTIONS_PATH, self->path);
	// a collection's games (not the Collections tab, whose rows are the collection files Collections/map.txt names)
	bool collection_games = is_collection && !exactMatch(COLLECTIONS_PATH, self->path);
	AliasMaps console_maps = {NULL, 0};
	// not alphabetized: Recents, a collection's games (file order); the Collections tab is sorted, so it gets letter
	// groups (L2/R2 jump)
	int skip_index = exactMatch(FAUX_RECENT_PATH, self->path) || collection_games;
	// the Games tab and Search: ROM index rows, already named (map.txt aliases, arcade titles and clone labels, the
	// console tag) and in their list's order, so no alias pass (an arcade title would drop the alias and the tag) and
	// no resort
	bool games_list = exactMatch(FAUX_GAMES_PATH, self->path) || exactMatch(FAUX_SEARCH_PATH, self->path);

	char map_path[MAX_PATH];
	const char* map_dir = is_collection						  ? COLLECTIONS_PATH
						  : exactMatch(ROMS_PATH, self->path) ? SDCARD_PATH // Consoles tab: the old root's map.txt
															  : self->path;
	snprintf(map_path, sizeof(map_path), "%s/map.txt", map_dir);
	// for a collection's games this is only the legacy Collections/map.txt (keyed by bare file name, which older
	// builds' Rename wrote): still honoured, after the game's own console map.txt
	Hash* map = games_list ? NULL : EntryNames_readMap(map_path);
	// Recents names come from the alias recorded at launch (a Rename or the
	// arcade title it showed then); the arcade table must not override that.
	bool use_arcade = !exactMatch(FAUX_RECENT_PATH, self->path) && !games_list;

	bool resort = false;
	bool filter = false;
	for (int i = 0; i < self->entries->count; i++) {
		Entry* entry = self->entries->items[i];
		char* slash = strrchr(entry->path, '/');
		if (!slash)
			continue;
		char* filename = slash + 1;
		char* alias = collection_games ? consoleAlias(&console_maps, entry->path) : NULL;
		if (!alias && map)
			alias = Hash_get(map, filename);
		bool from_map = alias != NULL;
		if (!alias && use_arcade && entry->type == ENTRY_ROM)
			alias = (char*)arcadeName(entry->path);
		if (alias) {
			free(entry->name);
			entry->name = strdup(alias);
			// collections keep their file order unless map.txt renames
			if (from_map || !is_collection)
				resort = true;
			if (!filter && hide(entry->name))
				filter = true;
		}
	}

	if (filter) {
		Array* entries = Array_new();
		for (int i = 0; i < self->entries->count; i++) {
			Entry* entry = self->entries->items[i];
			if (hide(entry->name)) {
				Entry_free(entry);
			} else {
				EntryArray_push(entries, entry);
			}
		}
		Array_free(self->entries);
		self->entries = entries;
	}
	if (resort)
		EntryArray_sort(self->entries);

	Entry* prior = NULL;
	int alpha = -1;
	int index = 0;
	for (int i = 0; i < self->entries->count; i++) {
		Entry* entry = self->entries->items[i];

		// A "run" is a maximal span of consecutive entries with an identical
		// display name. Game lists collate every sibling Roms/<Console> (<TAG>)/
		// folder into one list, so the same name can arrive from several cores.
		// Disambiguate each row in a run of >= 2 with three label forms:
		//   same file across the run  -> "<name> (<tag>)"     (per-core copies of one rom)
		//   files differ, tags differ -> "<stem> (<tag>)"     (different roms from different cores; the core tag tells them apart)
		//   files differ, same tag    -> "<stem>"             (same folder, e.g. "Tetris" vs "Tetris (1)")
		// except that arcade clones named by the same table title get
		// "<name> (<region>)" or "<name> <qualifier>", the bare "<name>" for
		// a lone unqualified parent set, else "<name> (<stem>)" (arcadeLabelRun).
		// The tag is appended only when filenames differ across cores because
		// without it the user cannot tell which core a row would launch. The stem
		// drops the extension, except when two stems in the run would collide
		// (e.g. "Tetris.gb" vs "Tetris.gbc") — then the whole run keeps filenames.
		Entry* next = (i + 1 < self->entries->count) ? self->entries->items[i + 1] : NULL;
		bool run_start = next != NULL && exactMatch(entry->name, next->name) && (prior == NULL || !exactMatch(prior->name, entry->name));
		if (run_start) {
			int j = i + 1;
			while (j < self->entries->count && exactMatch(entry->name, ((Entry*)self->entries->items[j])->name))
				j++;

			EntryNamesRun run = EntryNames_runInfo(self->entries, i, j);
			if (games_list) {
				// every row of a run shares its console tag ("Tetris (GB)" from Tetris.gb and Tetris.gbc):
				// told apart by file without keeping the tag ("Tetris.gb")
				run.same_file = false;
				run.tags_differ = false;
			}
			bool arcade_labelled = !games_list && !run.same_file && !run.tags_differ && arcadeLabelRun(self, map, i, j);
			if (!arcade_labelled)
				EntryNames_labelRun(self->entries, i, j, run);
		}

		if (!skip_index)
			entry->alpha = EntryNames_alphaStep(&self->alphas, &alpha, &index, i, entry->name);

		prior = entry;
	}

	if (map)
		Hash_free(map);
	aliasMapsFree(&console_maps);
}

///////////////////////////////////////
// Directory construction

static char search_query[256]; // the query FAUX_SEARCH_PATH lists (Content_setSearchQuery)

void Content_setSearchQuery(const char* query) {
	snprintf(search_query, sizeof(search_query), "%s", query ? query : "");
}

Directory* Directory_new(char* path, int selected) {
	char display_name[MAX_PATH];
	getDisplayName(path, display_name);

	static unsigned next_serial = 0;
	Directory* self = malloc(sizeof(Directory));
	if (++next_serial == 0)
		next_serial = 1;
	self->serial = next_serial;
	self->scroll = 0;
	self->path = strdup(path);
	self->name = strdup(display_name);
	if (exactMatch(path, SDCARD_PATH)) {
		self->entries = getPinned();
	} else if (exactMatch(path, FAUX_RECENT_PATH)) {
		self->entries = Recents_getEntries();
	} else if (exactMatch(path, FAUX_SEARCH_PATH)) {
		self->entries = Content_searchRoms(search_query);
		free(self->name);
		char title[MAX_PATH];
		snprintf(title, sizeof(title), "Search: %s", search_query);
		self->name = strdup(title);
	} else if (exactMatch(path, FAUX_GAMES_PATH)) {
		self->entries = Content_allGames();
		free(self->name);
		self->name = strdup("Games");
	} else if (exactMatch(path, ROMS_PATH)) {
		self->entries = getRoms();
	} else if (exactMatch(path, COLLECTIONS_PATH)) {
		self->entries = getCollections(); // the Collections tab: finishes a cut-short rename first
	} else if (prefixMatch(COLLECTIONS_PATH, path) && suffixMatch(".txt", path)) {
		self->entries = getCollection(path);
	} else if (suffixMatch(".m3u", path)) {
		self->entries = getDiscs(path);
	} else if (exactMatch(path, TOOLS_PATH)) {
		self->entries = _simple_mode ? getSimpleTools() : getTools();
	} else {
		self->entries = getEntries(path);
	}
	IntArray_init(&self->alphas);
	self->selected = selected;
	Directory_index(self);
	return self;
}

///////////////////////////////////////
// Content query helpers

// readdir may report DT_UNKNOWN on some filesystems; fall back to stat there
int direntIsDir(const char* parent_path, const struct dirent* dp) {
	if (dp->d_type != DT_UNKNOWN)
		return dp->d_type == DT_DIR;
	char full[MAX_PATH];
	struct stat st;
	snprintf(full, sizeof(full), "%s/%s", parent_path, dp->d_name);
	return stat(full, &st) == 0 && S_ISDIR(st.st_mode);
}

int hasEmu(char* emu_name) {
	char pak_path[MAX_PATH];
	snprintf(pak_path, sizeof(pak_path), "%s/Emus/%s.pak/launch.sh", PAKS_PATH, emu_name);
	if (exists(pak_path))
		return 1;

	snprintf(pak_path, sizeof(pak_path), "%s/Emus/%s.pak/launch.sh", SDCARD_PATH, emu_name);
	if (exists(pak_path))
		return 1;

	// community paks use the MinUI platform-subfolder convention
	snprintf(pak_path, sizeof(pak_path), "%s/Emus/" PLATFORM "/%s.pak/launch.sh", SDCARD_PATH, emu_name);
	return exists(pak_path);
}

int hasCue(char* dir_path, char* cue_path) { // NOTE: dir_path not rom_path
	cue_path[0] = '\0';						 // never leave callers reading an uninitialized buffer
	char* slash = strrchr(dir_path, '/');
	if (!slash)
		return 0;
	char* tmp = slash + 1;
	snprintf(cue_path, MAX_PATH, "%s/%s.cue", dir_path, tmp);
	return exists(cue_path);
}

int hasFolderM3u(char* dir_path, char* m3u_path) { // NOTE: dir_path not rom_path
	m3u_path[0] = '\0';							   // never leave callers reading an uninitialized buffer
	char* slash = strrchr(dir_path, '/');
	if (!slash)
		return 0;
	snprintf(m3u_path, MAX_PATH, "%s/%s.m3u", dir_path, slash + 1);
	return exists(m3u_path);
}

int hasM3u(char* rom_path, char* m3u_path) { // NOTE: rom_path not dir_path
	return M3U_findForRom(rom_path, m3u_path, MAX_PATH);
}

int dirGameFile(const char* dir_path, char* out_path) {
	// A directory is a "folder game" when it contains a folder-named .cue or
	// .m3u, e.g. /Roms/PSX/Game → /Roms/PSX/Game/Game.cue. Cue wins over m3u,
	// matching openDirectory's auto-launch order. out_path (>= MAX_PATH)
	// receives the resolved file — the entry's effective ROM for actions.
	char* dir_name = strrchr(dir_path, '/');
	if (!dir_name)
		return 0;
	snprintf(out_path, MAX_PATH, "%s%s.cue", dir_path, dir_name);
	if (exists(out_path))
		return 1;
	snprintf(out_path, MAX_PATH, "%s%s.m3u", dir_path, dir_name);
	return exists(out_path);
}

int canPinEntry(Entry* entry) {
	// PAK and ROM can always be pinned
	if (entry->type == ENTRY_PAK || entry->type == ENTRY_ROM) {
		return 1;
	}
	// ENTRY_DIR can be pinned only if it has a .cue or .m3u file (multi-disc game)
	if (entry->type == ENTRY_DIR) {
		char game_path[MAX_PATH];
		return dirGameFile(entry->path, game_path);
	}
	return 0;
}

// The folder holds at least one non-hidden entry.
static int hasVisibleEntry(const char* dir_path) {
	DIR* dh = opendir(dir_path);
	if (!dh)
		return 0;
	int has = 0;
	struct dirent* dp;
	while (!has && (dp = readdir(dh)) != NULL)
		has = !hide(dp->d_name);
	closedir(dh);
	return has;
}

int hasCollections(void) {
	return hasVisibleEntry(COLLECTIONS_PATH);
}

// The console folder has its emulator pak and something in it (taken for a rom).
int hasRoms(char* dir_name) {
	char emu_name[MAX_PATH];
	getEmuName(dir_name, emu_name);
	if (!hasEmu(emu_name))
		return 0;
	char rom_path[MAX_PATH];
	snprintf(rom_path, sizeof(rom_path), "%s/%s/", ROMS_PATH, dir_name);
	return hasVisibleEntry(rom_path);
}

int hasTools(void) {
	char sys_path[MAX_PATH];
	snprintf(sys_path, sizeof(sys_path), "%s/Tools", PAKS_PATH);
	return exists(TOOLS_PATH) || exists(sys_path);
}

int isConsoleDir(char* path) {
	char parent_dir[MAX_PATH];
	strncpy(parent_dir, path, MAX_PATH - 1);
	parent_dir[MAX_PATH - 1] = '\0';
	char* tmp = strrchr(parent_dir, '/');
	if (!tmp)
		return 0;
	tmp[0] = '\0';

	return exactMatch(parent_dir, ROMS_PATH);
}

///////////////////////////////////////
// Content retrieval

// A case-only collection rename goes old -> <new>.txt.part -> <new>.txt (collections.c). A "<name>.txt.part" left by a
// cut-short rename is finished here, when its "<name>.txt" doesn't exist; otherwise it stays (and is never listed).
static void recoverCollectionParts(void) {
	DIR* dh = opendir(COLLECTIONS_PATH);
	if (!dh)
		return;
	struct dirent* dp;
	while ((dp = readdir(dh)) != NULL) {
		char target[MAX_PATH];
		if (dp->d_name[0] == '.' || !CollName_partTarget(dp->d_name, target, sizeof(target)))
			continue;
		char part_path[MAX_PATH], txt_path[MAX_PATH];
		snprintf(part_path, sizeof(part_path), "%s/%s", COLLECTIONS_PATH, dp->d_name);
		snprintf(txt_path, sizeof(txt_path), "%s/%s", COLLECTIONS_PATH, target);
		if (!exists(txt_path))
			rename(part_path, txt_path);
	}
	closedir(dh);
}

Array* getCollections(void) {
	Array* collections = Array_new();
	recoverCollectionParts();
	DIR* dh = opendir(COLLECTIONS_PATH);
	if (dh) {
		struct dirent* dp;
		char full_path[MAX_PATH];
		snprintf(full_path, sizeof(full_path), "%s/", COLLECTIONS_PATH);
		char* tmp = full_path + strlen(full_path);

		size_t remaining = sizeof(full_path) - (tmp - full_path);
		while ((dp = readdir(dh)) != NULL) {
			char part_target[MAX_PATH];
			if (hide(dp->d_name) || CollName_partTarget(dp->d_name, part_target, sizeof(part_target)))
				continue;
			strncpy(tmp, dp->d_name, remaining - 1);
			full_path[MAX_PATH - 1] = '\0';
			EntryArray_push(collections, Entry_new(full_path, ENTRY_DIR));
		}
		closedir(dh);
		EntryArray_sort(collections);
	}
	return collections;
}

// The Home tab's pins: the pinned games, folders and tools, in stored order.
static Array* getPinned(void) {
	Array* root = Array_new();

	if (Shortcuts_getCount() > 0) {
		Shortcuts_validate();
		for (int i = 0; i < Shortcuts_getCount(); i++) {
			char* path = Shortcuts_getPath(i);
			char* name = Shortcuts_getName(i);
			char sd_path[MAX_PATH];
			snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, path);

			int type;
			if (suffixMatch(".pak", sd_path)) {
				type = ENTRY_PAK;
			} else {
				DIR* dh = opendir(sd_path);
				if (dh) {
					closedir(dh);
					type = ENTRY_DIR;
				} else {
					type = ENTRY_ROM;
				}
			}

			Entry* entry = name ? Entry_newNamed(sd_path, type, name) : Entry_new(sd_path, type);
			EntryArray_push(root, entry);
		}
	}

	return root;
}

// Simple mode's Tools tab: Settings only. Simple mode hides the other tools,
// but Settings must stay reachable (the game list PIN-gates it) or parents
// get locked out of the device.
static Array* getSimpleTools(void) {
	Array* entries = Array_new();
	char settings_path[MAX_PATH];
	snprintf(settings_path, sizeof(settings_path), "%s/Tools/Settings.pak", PAKS_PATH); // the shipped pak wins
	if (!exists(settings_path))
		snprintf(settings_path, sizeof(settings_path), "%s/Settings.pak", TOOLS_PATH);
	if (exists(settings_path))
		EntryArray_push(entries, Entry_newNamed(settings_path, ENTRY_PAK, "Settings"));
	return entries;
}

int Content_forEachCollectionGame(const char* path, bool (*cb)(const char* sd_path, void* ctx), void* ctx) {
	FILE* file = fopen(path, "r");
	if (!file)
		return -1;
	int n = 0;
	char line[MAX_PATH];
	while (fgets(line, sizeof(line), file) != NULL) {
		normalizeNewline(line);
		trimTrailingNewlines(line);
		if (strlen(line) == 0)
			continue;

		char sd_path[MAX_PATH];
		snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, line);
		if (exists(sd_path)) {
			n++;
			if (cb && !cb(sd_path, ctx))
				break;
		}
	}
	fclose(file);
	return n;
}

static bool getCollectionCb(const char* sd_path, void* ctx) {
	int type = suffixMatch(".pak", sd_path) ? ENTRY_PAK : ENTRY_ROM;
	EntryArray_push((Array*)ctx, Entry_new(sd_path, type));
	return true;
}
static Array* getCollection(char* path) {
	Array* entries = Array_new();
	Content_forEachCollectionGame(path, getCollectionCb, entries);
	return entries;
}

static bool getDiscsCb(const char* disc_path, int index, void* ctx) {
	Array* entries = (Array*)ctx;
	char name[16];
	snprintf(name, sizeof(name), "Disc %i", index + 1);
	EntryArray_push(entries, Entry_newNamed(disc_path, ENTRY_ROM, name));
	return true;
}
static Array* getDiscs(char* path) {
	Array* entries = Array_new();
	M3U_forEachDisc(path, getDiscsCb, entries);
	return entries;
}

static bool firstDiscCb(const char* disc_path, int index, void* ctx) {
	(void)index;
	char* out = (char*)ctx;
	strncpy(out, disc_path, MAX_PATH - 1);
	out[MAX_PATH - 1] = '\0';
	return false; // first existing disc wins
}
int getFirstDisc(char* m3u_path, char* disc_path) {
	disc_path[0] = '\0';
	M3U_forEachDisc(m3u_path, firstDiscCb, disc_path);
	return disc_path[0] != '\0';
}

static void addEntries(Array* entries, char* path) {
	DIR* dh = opendir(path);
	if (dh != NULL) {
		struct dirent* dp;
		char* tmp;
		char full_path[MAX_PATH];
		snprintf(full_path, sizeof(full_path), "%s/", path);
		tmp = full_path + strlen(full_path);
		size_t remaining = sizeof(full_path) - (tmp - full_path);
		while ((dp = readdir(dh)) != NULL) {
			if (hide(dp->d_name))
				continue;
			strncpy(tmp, dp->d_name, remaining - 1);
			full_path[MAX_PATH - 1] = '\0';
			int is_dir = direntIsDir(path, dp);
			int type;
			if (is_dir) {
				if (suffixMatch(".pak", dp->d_name)) {
					type = ENTRY_PAK;
				} else {
					type = ENTRY_DIR;
				}
			} else {
				if (prefixMatch(COLLECTIONS_PATH, full_path)) {
					type = ENTRY_DIR;
				} else {
					type = ENTRY_ROM;
				}
			}
			EntryArray_push(entries, Entry_new(full_path, type));
		}
		closedir(dh);
	}
}

static Array* getEntries(char* path) {
	Array* entries = Array_new();

	if (isConsoleDir(path)) { // top-level console folder, might collate (Emulist_collates)
		DIR* dh = opendir(ROMS_PATH);
		if (dh != NULL) {
			struct dirent* dp;
			char full_path[MAX_PATH];
			snprintf(full_path, sizeof(full_path), "%s/", ROMS_PATH);
			char* tmp = full_path + strlen(full_path);
			size_t remaining = sizeof(full_path) - (tmp - full_path);
			while ((dp = readdir(dh)) != NULL) {
				if (hide(dp->d_name))
					continue;
				if (!direntIsDir(ROMS_PATH, dp))
					continue;
				strncpy(tmp, dp->d_name, remaining - 1);
				full_path[MAX_PATH - 1] = '\0';

				if (!Emulist_collates(path, full_path))
					continue;
				addEntries(entries, full_path);
			}
			closedir(dh);
		}
	} else
		addEntries(entries, path);

	EntryArray_sort(entries);
	return entries;
}

// platform subfolders (MinUI community pak convention, e.g. Tools/tg5040)
// get their paks merged into the Tools list instead of appearing as folders
static int isPlatformDirName(const char* name) {
	return strcmp(name, "tg5040") == 0 || strcmp(name, "tg5050") == 0 || strcmp(name, "shared") == 0;
}

Array* getTools(void) {
	Array* entries = Array_new();

	// A shipped pak always wins: an SD pak with a shipped pak's name (an old
	// copy, a community pak under a shipped name) is left out of the menu.
	char sys_path[MAX_PATH];
	snprintf(sys_path, sizeof(sys_path), "%s/Tools", PAKS_PATH);
	char shadow[MAX_PATH];

	// SD layer (may not exist; opendir just fails). Only directories belong in
	// the Tools menu (paks and plain folders) -- plain files like the
	// README.txt the release ships in /Tools are excluded.
	DIR* sd = opendir(TOOLS_PATH);
	if (sd != NULL) {
		struct dirent* dp;
		while ((dp = readdir(sd)) != NULL) {
			if (hide(dp->d_name))
				continue;
			if (!direntIsDir(TOOLS_PATH, dp))
				continue;
			if (isPlatformDirName(dp->d_name))
				continue;
			int type = suffixMatch(".pak", dp->d_name) ? ENTRY_PAK : ENTRY_DIR;
			snprintf(shadow, sizeof(shadow), "%s/%s", sys_path, dp->d_name);
			if (type == ENTRY_PAK && exists(shadow))
				continue;
			char full_path[MAX_PATH];
			snprintf(full_path, sizeof(full_path), "%s/%s", TOOLS_PATH, dp->d_name);
			EntryArray_push(entries, Entry_new(full_path, type));
		}
		closedir(sd);
	}

	// platform-subfolder paks not shadowed by a shipped or flat SD pak of the same name
	char plat_path[MAX_PATH];
	snprintf(plat_path, sizeof(plat_path), "%s/" PLATFORM, TOOLS_PATH);
	DIR* pd = opendir(plat_path);
	if (pd != NULL) {
		struct dirent* dp;
		while ((dp = readdir(pd)) != NULL) {
			if (hide(dp->d_name))
				continue;
			if (!direntIsDir(plat_path, dp) || !suffixMatch(".pak", dp->d_name))
				continue;
			snprintf(shadow, sizeof(shadow), "%s/%s", sys_path, dp->d_name);
			if (exists(shadow))
				continue;
			snprintf(shadow, sizeof(shadow), "%s/%s", TOOLS_PATH, dp->d_name);
			if (exists(shadow))
				continue;
			char full_path[MAX_PATH];
			snprintf(full_path, sizeof(full_path), "%s/%s", plat_path, dp->d_name);
			EntryArray_push(entries, Entry_new(full_path, ENTRY_PAK));
		}
		closedir(pd);
	}

	// every shipped pak
	DIR* dh = opendir(sys_path);
	if (dh != NULL) {
		struct dirent* dp;
		while ((dp = readdir(dh)) != NULL) {
			if (hide(dp->d_name))
				continue;
			if (!direntIsDir(sys_path, dp) || !suffixMatch(".pak", dp->d_name))
				continue;
			char full_path[MAX_PATH];
			snprintf(full_path, sizeof(full_path), "%s/%s", sys_path, dp->d_name);
			EntryArray_push(entries, Entry_new(full_path, ENTRY_PAK));
		}
		closedir(dh);
	}
	EntryArray_sort(entries);
	return entries;
}
