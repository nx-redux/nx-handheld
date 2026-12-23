#include "collections.h"

#include "api.h"
#include "defines.h"
#include "utils.h"
#include "ui_confirmdialog.h"
#include "ui_keyboard.h"
#include "ui_listdialog.h"
#include "collcount.h"
#include "collname.h"
#include "content.h"
#include "gamelist.h"
#include "gamelist_text.h"
#include "imgloader.h"
#include "launcher.h"
#include "list_window.h"
#include "map_alias.h"
#include "menutabs.h"
#include "shortcuts.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Prune one line across every Collections/*.txt. Lines that exactly match
// old_rel (an SD-relative path in the on-disk format addRomToCollectionFile
// writes: leading '/', no SDCARD_PATH prefix) are dropped. Only files that
// actually change are rewritten, atomically (MapFile_rewriteLines). Used on
// delete — a missing path would make the game silently drop out
// (getCollection filters missing paths).
void Collections_removeGame(const char* old_rel) {
	DIR* d = opendir(COLLECTIONS_PATH);
	if (!d)
		return;
	struct dirent* dp;
	while ((dp = readdir(d)) != NULL) {
		if (!suffixMatch(".txt", dp->d_name))
			continue;
		char coll_path[MAX_PATH];
		snprintf(coll_path, sizeof(coll_path), "%s/%s", COLLECTIONS_PATH, dp->d_name);
		if (MapFile_rewriteLines(coll_path, old_rel, false, NULL, false) == 1)
			CollCount_invalidate(coll_path); // its count and cached stamps are stale
	}
	closedir(d);
}

typedef struct {
	int chosen;
} PickCollectionCtx;

static void pickCollectionModal_render(SDL_Surface* screen, void* vctx) {
	(void)vctx;
	ListDialog_render(screen);
}

static int pickCollectionModal_handle(void* vctx) {
	PickCollectionCtx* ctx = vctx;
	ListDialogResult r = ListDialog_handleInput();
	if (r.action == LISTDIALOG_SELECTED) {
		ctx->chosen = r.index;
		return 1;
	}
	if (r.action == LISTDIALOG_CANCEL)
		return 0;
	// a fresh press, or a held UP/DOWN's repeat, may have moved the selection
	return PAD_anyJustPressed() || PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN) ? UI_MODAL_DIRTY
																						  : UI_MODAL_CONTINUE;
}

// Full-screen blocking collection picker. Returns the chosen collection index
// (0..count-1), COLLECTION_PICK_NEW for "New collection…", or -1 on cancel.
#define COLLECTION_PICK_NEW (-2)
static int pickCollectionModal(Array* collections) {
	// every collection, then "New collection..." (on the heap: the dialog takes any number of rows)
	int n = collections->count;
	ListDialogItem* items = calloc((size_t)n + 1, sizeof(ListDialogItem));
	if (!items)
		return -1;
	for (int i = 0; i < n; i++) {
		Entry* c = collections->items[i];
		GameListText_copyRow(items[i].text, LISTDIALOG_MAX_TEXT, c->name);
		items[i].prepend_icons[0] = -1;
		items[i].append_icons[0] = -1;
	}
	GameListText_copyRow(items[n].text, LISTDIALOG_MAX_TEXT, "New collection...");
	items[n].prepend_icons[0] = -1;
	items[n].append_icons[0] = -1;
	int count = n + 1;

	ListDialog_init("Add to collection");
	ListDialog_setItems(items, count);
	free(items); // the dialog keeps its own copy

	PickCollectionCtx ctx = {.chosen = -1};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = pickCollectionModal_render,
		.handle = pickCollectionModal_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = 0,
		.clear_layers = true,
		.reset_pad = false,
	};
	UI_modalLoop(&opts);
	ListDialog_quit();

	if (ctx.chosen < 0)
		return -1;
	if (ctx.chosen == n)
		return COLLECTION_PICK_NEW;
	return ctx.chosen;
}

// Append the ROM's SD-relative path to a collection .txt (deduped), atomically (MapFile_rewriteLines, which also
// ends a last line that has no newline before appending, so two paths never merge into one line).
// rom_path is a file path: for folder games the caller passes the resolved
// folder-named cue/m3u (getCollection types every non-.pak line ENTRY_ROM,
// so a bare folder line would produce a broken entry).
static void addRomToCollectionFile(const char* collection_path, const char* rom_path) {
	if (!prefixMatch(SDCARD_PATH, rom_path))
		return;
	const char* rel = rom_path + strlen(SDCARD_PATH);
	char line[MAX_PATH + 2];
	snprintf(line, sizeof(line), "%.*s\n", MAX_PATH - 1, rel);
	MapFile_rewriteLines(collection_path, rel, false, line, true);
}

// A row of the Collections list: a Collections/<name>.txt on the Collections tab, or in its list pushed over a tab
// while the tab is hidden. Simple mode never renames or deletes one (kids can't remove the curated collections), so
// its menu items, hint and actions all key off this.
bool Collections_isRow(Entry* entry) {
	size_t n = strlen(COLLECTIONS_PATH);
	return !GameList_simpleMode() && entry && GameList_lookTab() == MENU_TAB_COLLECTIONS && exactMatch(top->path, COLLECTIONS_PATH) && entry->type == ENTRY_DIR &&
		   suffixMatch(".txt", entry->path) && strncmp(entry->path, COLLECTIONS_PATH, n) == 0 &&
		   entry->path[n] == '/' && !strchr(entry->path + n + 1, '/');
}

// A one-button notice (A or B closes it).
static void collectionNotice(const char* title, const char* subtitle) {
	UI_confirmModalHints(screen, title, subtitle, (char*[]){"A", "OK", NULL}, NULL, true, false);
}

// Move the file. A case-only change goes old -> <new>.txt.part -> <new>.txt: on case-insensitive storage (the FAT
// card) a direct rename to the same name may do nothing. getCollections finishes a .part left by a cut-short rename.
static bool moveCollectionFile(const char* old_path, const char* new_path, bool case_only) {
	if (!case_only) {
		if (exists((char*)new_path))
			return false; // a file the list doesn't show (the validator saw only the listed names)
		return rename(old_path, new_path) == 0;
	}
	char part_path[MAX_PATH];
	snprintf(part_path, sizeof(part_path), "%s.part", new_path);
	if (exists(part_path) || rename(old_path, part_path) != 0)
		return false;
	if (rename(part_path, new_path) != 0) {
		rename(part_path, old_path); // put it back; else the next listing finishes it
		return false;
	}
	return true;
}

// The row of `list` showing `path` (after a reload), or -1.
static int rowFor(Directory* list, const char* path) {
	for (int i = 0; i < list->entries->count; i++)
		if (exactMatch(((Entry*)list->entries->items[i])->path, path))
			return i;
	return -1;
}

// After a collection changed: the tabs (MenuTabs_reload), and the Collections list when it is pushed over a tab
// (the hidden tab's), keeping its row `sel`. Returns the Collections list.
static Directory* reloadCollections(int root_sel, int sel) {
	MenuTabs_reload(root_sel, MENU_RELOAD_PINS | MENU_RELOAD_COLLECTIONS);
	if (stack->count > 1)
		reloadDirectoryAt(stack->count - 1, sel);
	return stack->items[stack->count - 1];
}

// Every collection's name, for CollName_validate: names[i] points into stems. Returns the count (0 when memory ran
// out); the caller frees stems and names.
static int collectionNames(char (**stems_out)[MAX_PATH], const char*** names_out) {
	Array* colls = getCollections();
	int n = colls->count;
	char (*stems)[MAX_PATH] = n ? malloc((size_t)n * MAX_PATH) : NULL;
	const char** names = n ? malloc((size_t)n * sizeof(char*)) : NULL;
	if (n && (!stems || !names))
		n = 0;
	for (int i = 0; i < n; i++) {
		GameListText_collectionStem(((Entry*)colls->items[i])->path, stems[i], MAX_PATH);
		names[i] = stems[i];
	}
	EntryArray_free(colls);
	*stems_out = stems;
	*names_out = names;
	return n;
}

// Ask for a collection's name on the keyboard, prefilled with old_stem (NULL: empty, a new collection); a rejected name
// says why and reopens the keyboard with it. The caller frees the result: NULL when backed out, emptied or unchanged.
static char* promptCollectionName(const char* title, const char* old_stem) {
	char (*stems)[MAX_PATH];
	const char** names;
	int n = collectionNames(&stems, &names);
	char* attempt = old_stem ? strdup(old_stem) : NULL;
	char* name;
	for (;;) {
		name = UIKeyboard_openWith(title, attempt);
		requestBackgroundReupload(); // the keyboard cleared the layers
		free(attempt);
		if (!name) // B, or an emptied line
			break;
		CollNameResult r = CollName_validate(old_stem, name, names, n);
		if (r == COLLNAME_OK)
			break;
		if (r == COLLNAME_SAME) {
			free(name);
			name = NULL;
			break;
		}
		collectionNotice("Can't use that name", CollName_reason(r));
		attempt = name; // back to the keyboard with what was typed
	}
	free(stems);
	free(names);
	return name;
}

// Rename: the games and their order stay (the file is moved, not rewritten).
void Collections_rename(Entry* entry, int root_sel) {
	int sel = top->selected;
	char old_path[MAX_PATH], old_stem[MAX_PATH];
	snprintf(old_path, sizeof(old_path), "%s", entry->path);
	GameListText_collectionStem(old_path, old_stem, sizeof(old_stem));

	char* newname = promptCollectionName("Rename collection", old_stem);
	if (!newname)
		return;

	char new_path[MAX_PATH];
	snprintf(new_path, sizeof(new_path), "%s/%s.txt", COLLECTIONS_PATH, newname);
	if (!moveCollectionFile(old_path, new_path, CollName_isCaseOnly(old_stem, newname))) {
		LOG_warn("Collections: rename %s -> %s failed\n", old_path, new_path);
		collectionNotice("Couldn't rename the collection", newname);
		free(newname);
		return;
	}

	// The old name's alias in Collections/map.txt would hide the new name (an alias is the shown name): drop it.
	char coll_map[MAX_PATH];
	snprintf(coll_map, sizeof(coll_map), "%s/map.txt", COLLECTIONS_PATH);
	MapFile_dropKey(coll_map, strrchr(old_path, '/') + 1);
	// a pin of the collection follows it, in its place
	char new_name[MAX_PATH];
	getDisplayName(new_path, new_name);
	Shortcuts_replacePath(old_path + strlen(SDCARD_PATH), new_path + strlen(SDCARD_PATH), new_name);
	CollCount_invalidate(old_path);
	CollCount_invalidate(new_path);

	// the highlight follows the renamed row (the list is sorted by name, so it can move)
	Directory* list = reloadCollections(root_sel, sel);
	int row = rowFor(list, new_path);
	if (row >= 0 && row != list->selected) { // windowed as reloadDirectoryAt
		list->selected = row;
		ListWindow_reveal(list->entries->count, GameList_bodyRows(), row, &list->start,
						  &list->end);
	}
	free(newname);
}

// Delete: only Collections/<name>.txt goes (the games stay), with its alias, pins and count. The highlight lands on
// the next row (the same index), else the previous one; deleting the last collection drops the tab.
void Collections_delete(Entry* entry, int root_sel) {
	int sel = top->selected;
	char title[MAX_PATH + 16];
	snprintf(title, sizeof(title), "Delete '%s'?", entry->name);
	if (!UI_confirmModalHints(screen, title, "The games stay in your library.",
							  (char*[]){"B", "CANCEL", "A", "DELETE", NULL}, NULL, true, false))
		return;
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s", entry->path);
	if (unlink(path) != 0) {
		LOG_warn("Collections: delete %s failed\n", path);
		collectionNotice("Couldn't delete the collection", entry->name);
		return;
	}
	char coll_map[MAX_PATH];
	snprintf(coll_map, sizeof(coll_map), "%s/map.txt", COLLECTIONS_PATH);
	MapFile_dropKey(coll_map, strrchr(path, '/') + 1);
	Shortcuts_remove(entry);
	CollCount_invalidate(path);
	reloadCollections(root_sel, sel); // entry is freed from here on
}

// Add to collection: the picker, or "New collection..." and its name on the keyboard (a rejected name says why and
// reopens the keyboard with it, as Rename does). A new collection rebuilds the tabs: the Collections tab (or the
// root menu's Collections item) may appear with it.
void Collections_addGame(const char* rom_path, int root_sel, int sel) {
	Array* collections = getCollections();
	int pick = pickCollectionModal(collections);

	if (pick == COLLECTION_PICK_NEW) {
		char* name = promptCollectionName("New collection name", NULL);
		if (name) {
			mkdir_p(COLLECTIONS_PATH);
			char coll_path[MAX_PATH];
			snprintf(coll_path, sizeof(coll_path), "%s/%s.txt", COLLECTIONS_PATH, name);
			addRomToCollectionFile(coll_path, rom_path);
			CollCount_invalidate(coll_path);
			// the first collection shows the Collections tab (or its root menu item); a list pushed over the root may
			// be the Collections one
			MenuTabs_reload(root_sel, MENU_RELOAD_COLLECTIONS);
			if (stack->count > 1)
				reloadDirectoryAt(stack->count - 1, sel);
			free(name);
		}
	} else if (pick >= 0 && pick < collections->count) {
		Entry* coll = collections->items[pick];
		addRomToCollectionFile(coll->path, rom_path);
		CollCount_invalidate(coll->path); // the stamps would catch it too; FAT mtime is 2 s coarse
	}

	EntryArray_free(collections);
}
