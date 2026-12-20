#include "iv_picker.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "api.h"
#include "iv_defines.h"
#include "iv_gameart.h"
#include "iv_probe.h"
#include "shot_link.h"
#include "ui_confirmdialog.h"
#include "ui_list.h"
#include "ui_listview.h"
#include "ui_menubar.h"
#include "utils.h"

// Game art is drawn at screen size: a bigger picture only costs the launcher
// decode time on every scroll past it.
#define IV_GAMEART_MAX_PIXELS (4 * 1000 * 1000)

static char src_path[512];
static char cur_dir[512]; // "" = the console list
static char console_label[256];
static IvGameList list;
static ListView view;
static SDL_Surface* folder_icon;
static SDL_Surface* folder_icon_inv;

// Lists dir ("" = consoles) and selects the row whose path is select_path, if any.
static void load_level(const char* dir, const char* select_path) {
	IvGameArt_free(&list);
	snprintf(cur_dir, sizeof(cur_dir), "%s", dir);
	if (dir[0])
		IvGameArt_listGames(dir, &list);
	else
		IvGameArt_listConsoles(ROMS_PATH, &list);
	UI_listViewReset(&view, list.count, list.rows);
	if (select_path)
		for (int i = 0; i < list.count; i++)
			if (strcmp(list.rows[i].path, select_path) == 0) {
				view.selected = i;
				break;
			}
}

// The console folder dir lies in: the first component under ROMS_PATH.
static void console_of(const char* dir, char* out, size_t size) {
	const char* rest = dir + strlen(ROMS_PATH "/");
	const char* slash = strchr(rest, '/');
	snprintf(out, size, "%.*s/%.*s", (int)strlen(ROMS_PATH), ROMS_PATH,
			 slash ? (int)(slash - rest) : (int)strlen(rest), rest);
}

static void set_console_label(const char* dir) {
	char console[512], name[MAX_PATH];
	console_of(dir, console, sizeof(console));
	getDisplayName(console, name);
	snprintf(console_label, sizeof(console_label), "%.*s", (int)sizeof(console_label) - 1, name);
}

static void get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	out->label = list.rows[i].label;
	if (cur_dir[0] && !list.rows[i].is_game)
		out->icon = selected ? folder_icon : folder_icon_inv; // a subfolder, not a game
}

static bool convert_to_png(const char* src, const char* dst_png) {
	SDL_Surface* s = IMG_Load(src);
	if (!s)
		return false;
	bool ok = IMG_SavePNG(s, dst_png) == 0;
	SDL_FreeSurface(s);
	return ok;
}

static bool too_large(const char* path) {
	int w = 0, h = 0;
	if (IvProbe_dimensions(path, &w, &h))
		return (long long)w * h > IV_GAMEART_MAX_PIXELS;
	// no size probe for this format (WebP) or a corrupt header: judge by file size
	struct stat st;
	return stat(path, &st) != 0 || st.st_size > IV_MAX_UNPROBED_FILE_BYTES;
}

void IvPicker_setFolderIcons(SDL_Surface* icon, SDL_Surface* icon_inv) {
	folder_icon = icon;
	folder_icon_inv = icon_inv;
}

bool IvPicker_open(const char* img_path, const char** message) {
	*message = "";
	if (too_large(img_path)) {
		*message = "Picture too large for game art";
		return false;
	}
	snprintf(src_path, sizeof(src_path), "%s", img_path);
	memset(&view, 0, sizeof(view));
	char rom[512], dir[512], row[512];
	if (ShotLink_read(img_path, rom, sizeof(rom)) &&
		IvGameArt_locate(rom, ROMS_PATH, dir, sizeof(dir), row, sizeof(row))) {
		set_console_label(dir);
		load_level(dir, row);
	} else {
		load_level("", NULL);
	}
	return true;
}

// B: up a folder inside a console, else back to the console list (on that console).
static bool go_back(void) {
	if (!cur_dir[0])
		return false;
	char console[512];
	console_of(cur_dir, console, sizeof(console));
	char from[512];
	snprintf(from, sizeof(from), "%s", cur_dir);
	if (strcmp(console, cur_dir) == 0) {
		load_level("", from);
	} else {
		char parent[512];
		snprintf(parent, sizeof(parent), "%s", cur_dir);
		*strrchr(parent, '/') = '\0';
		load_level(parent, from);
	}
	return true;
}

// A on a game: confirm a replace, then write the art.
static const char* pick_game(SDL_Surface* screen, const IvGameRow* r, bool* done) {
	char base[512];
	if (!IvGameArt_targetBase(r->path, base, sizeof(base)))
		return "Couldn't save game art";
	if (IvGameArt_hasArt(base) &&
		!UI_confirmModal(screen, "Replace game art?", r->label, NULL, true, true))
		return ""; // stay on the list
	*done = true;
	return IvGameArt_install(src_path, base, convert_to_png) ? "Game art saved" : "Couldn't save game art";
}

IvPickerStatus IvPicker_update(SDL_Surface* screen, bool* dirty, const char** message) {
	*message = "";
	ListViewAction act = UI_listViewHandleInput(&view);
	switch (act.type) {
	case LISTVIEW_BACK:
		*dirty = true;
		GFX_clearLayers(LAYER_SCROLLTEXT);
		return go_back() ? IV_PICKER_CONTINUE : IV_PICKER_DONE;
	case LISTVIEW_ACTIVATED: {
		if (act.index < 0 || act.index >= list.count)
			break;
		IvGameRow r = list.rows[act.index]; // load_level frees the list
		*dirty = true;
		GFX_clearLayers(LAYER_SCROLLTEXT);
		if (!r.is_game) {
			if (!cur_dir[0])
				snprintf(console_label, sizeof(console_label), "%s", r.label);
			load_level(r.path, NULL);
			break;
		}
		bool done = false;
		*message = pick_game(screen, &r, &done);
		if (done)
			return IV_PICKER_DONE;
		break;
	}
	default:
		break;
	}
	return IV_PICKER_CONTINUE;
}

void IvPicker_render(SDL_Surface* screen) {
	GFX_clear(screen);
	char title[300];
	const char* page = NULL;
	char sub[256];
	if (cur_dir[0]) {
		char console[512];
		console_of(cur_dir, console, sizeof(console));
		if (strcmp(console, cur_dir) == 0) {
			page = console_label;
		} else {
			snprintf(sub, sizeof(sub), "%s", strrchr(cur_dir, '/') + 1);
			page = sub;
		}
	}
	UI_renderMenuBar(screen, UI_pageTitle(title, sizeof(title), "Game Art", page));

	view.title = NULL;
	view.font = font.medium;
	view.count = list.count;
	view.get_row = get_row;
	view.ctx = NULL;
	view.list_id = list.rows;
	view.empty_title = cur_dir[0] ? "No games here" : "No consoles found";
	view.empty_subtitle = cur_dir[0] ? NULL : "Add games to the Roms folder";
	static char* hints[] = {"B", "BACK", "A", "SELECT", NULL};
	view.hint_pairs = hints;
	UI_listViewRender(&view, screen);
}

bool IvPicker_busy(void) {
	return UI_listViewBusy(&view);
}

void IvPicker_tickIdle(void) {
	UI_listViewTickIdle(&view);
}

void IvPicker_close(void) {
	ScrollText_clear(&view.marquee); // its cached surface; IvPicker_open zeroes the view
	IvGameArt_free(&list);
	cur_dir[0] = '\0';
	src_path[0] = '\0';
}
