#include "iv_gameart.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "arcade_names.h"
#include "defines.h" // MAX_PATH, RES_PATH
#include "utils.h"	 // hide, getDisplayName, mkdir_p, ROM_mediaArtVariantPath

// The extensions the launcher reads art under (utils.c ROM_artExists).
static const char* art_exts[] = {".png", ".jpg", ".jpeg", ".webp"};
#define ART_EXT_COUNT (int)(sizeof(art_exts) / sizeof(art_exts[0]))

static char arcade_dir[MAX_PATH] = RES_PATH "/arcade";

void IvGameArt_setArcadeDir(const char* dir) {
	snprintf(arcade_dir, sizeof(arcade_dir), "%s", dir ? dir : "");
}

// The alias map.txt (one "<file name>\t<display name>" line each) gives name, or
// false. The name ends at a further tab or the line end and loses trailing blanks.
static bool map_alias(const char* map, const char* name, char* out, size_t size) {
	size_t name_len = strlen(name);
	for (const char* line = map; line && *line;) {
		const char* end = strchr(line, '\n');
		size_t line_len = end ? (size_t)(end - line) : strlen(line);
		if (line_len > name_len && strncmp(line, name, name_len) == 0 && line[name_len] == '\t') {
			const char* alias = line + name_len + 1;
			size_t len = line_len - name_len - 1;
			const char* tab = memchr(alias, '\t', len);
			if (tab)
				len = (size_t)(tab - alias);
			while (len > 0 && isspace((unsigned char)alias[len - 1]))
				len--;
			if (len > 0) {
				snprintf(out, size, "%.*s", (int)(len < size ? len : size - 1), alias);
				return true;
			}
		}
		line = end ? end + 1 : NULL;
	}
	return false;
}

// The console's arcade title table (dir's folder tag, as content.c arcadeTable), or NULL.
static ArcadeNames* load_arcade_table(const char* dir) {
	char tag[MAX_PATH], table[MAX_PATH];
	getEmuName(dir, tag);
	if (!tag[0] || snprintf(table, sizeof(table), "%s/%s.txt", arcade_dir, ArcadeNames_tableTag(tag)) >= (int)sizeof(table))
		return NULL;
	return ArcadeNames_load(table);
}

void IvGameArt_free(IvGameList* l) {
	if (!l)
		return;
	free(l->rows);
	l->rows = NULL;
	l->count = 0;
}

static bool is_dir(const char* p) {
	struct stat st;
	return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool has_visible_entry(const char* dir) {
	DIR* dh = opendir(dir);
	if (!dh)
		return false;
	bool has = false;
	struct dirent* dp;
	while (!has && (dp = readdir(dh)) != NULL)
		has = !hide(dp->d_name);
	closedir(dh);
	return has;
}

// A folder holding <folder>.cue or <folder>.m3u (nextui content.c dirGameFile).
static bool is_folder_game(const char* dir) {
	const char* name = strrchr(dir, '/');
	name = name ? name + 1 : dir;
	char p[MAX_PATH];
	if (snprintf(p, sizeof(p), "%s/%s.cue", dir, name) < (int)sizeof(p) && access(p, F_OK) == 0)
		return true;
	return snprintf(p, sizeof(p), "%s/%s.m3u", dir, name) < (int)sizeof(p) && access(p, F_OK) == 0;
}

static bool push(IvGameList* l, int* cap, const char* label, const char* path, bool is_game) {
	if (l->count == *cap) {
		int ncap = *cap ? *cap * 2 : 32;
		IvGameRow* nrows = realloc(l->rows, (size_t)ncap * sizeof(*nrows));
		if (!nrows)
			return false;
		l->rows = nrows;
		*cap = ncap;
	}
	IvGameRow* r = &l->rows[l->count++];
	snprintf(r->label, sizeof(r->label), "%.*s", (int)sizeof(r->label) - 1, label); // display text: cut, not refused
	snprintf(r->path, sizeof(r->path), "%s", path);
	r->is_game = is_game;
	return true;
}

static int cmp_rows(const void* a, const void* b) {
	const IvGameRow* x = a;
	const IvGameRow* y = b;
	if (x->is_game != y->is_game)
		return x->is_game ? 1 : -1; // folders first
	int c = strcasecmp(x->label, y->label);
	return c ? c : strcmp(x->path, y->path);
}

// Fills out with the visible children of dir; consoles = only non-empty folders.
static bool list_dir(const char* dir, bool consoles, IvGameList* out) {
	out->rows = NULL;
	out->count = 0;
	DIR* dh = opendir(dir);
	if (!dh)
		return false;
	int cap = 0;
	bool ok = true;
	char* map = NULL;			// the folder's map.txt aliases, games only
	ArcadeNames* arcade = NULL; // loaded on the first .zip/.7z
	bool arcade_tried = false;
	if (!consoles) {
		char map_path[MAX_PATH];
		if (snprintf(map_path, sizeof(map_path), "%s/map.txt", dir) < (int)sizeof(map_path) && access(map_path, F_OK) == 0)
			map = allocFile(map_path);
	}
	struct dirent* dp;
	while (ok && (dp = readdir(dh)) != NULL) {
		if (hide(dp->d_name))
			continue;
		char p[MAX_PATH];
		if (snprintf(p, sizeof(p), "%s/%s", dir, dp->d_name) >= (int)sizeof(p))
			continue; // a cut path would name another file
		bool folder = is_dir(p);
		if (consoles && (!folder || !has_visible_entry(p)))
			continue;
		bool game = !consoles && (!folder || is_folder_game(p));
		char label[MAX_PATH];
		const char* title = NULL;
		if (!consoles && map_alias(map ? map : "", dp->d_name, label, sizeof(label))) {
			title = label;
		} else if (!consoles && !folder && ArcadeNames_isArcadeFile(dp->d_name)) {
			if (!arcade_tried) {
				arcade = load_arcade_table(dir);
				arcade_tried = true;
			}
			title = arcade ? ArcadeNames_get(arcade, dp->d_name) : NULL;
		}
		if (title && title[0] == '.')
			continue; // hidden by its alias, or a BIOS set
		if (title) {
			if (title != label) // a map.txt alias is already in label
				snprintf(label, sizeof(label), "%s", title);
		} else if (folder && !game && !consoles) {
			snprintf(label, sizeof(label), "%.*s", (int)sizeof(label) - 1, dp->d_name); // a plain folder keeps its name
		} else {
			getDisplayName(dp->d_name, label);
		}
		ok = push(out, &cap, label, p, game);
	}
	closedir(dh);
	free(map);
	ArcadeNames_free(arcade);
	if (!ok) {
		IvGameArt_free(out);
		return false;
	}
	if (consoles) {
		// Two consoles with one label (Sega Genesis (MD) and (GPGX)): name both by folder.
		bool* dup = calloc((size_t)out->count + 1, sizeof(bool));
		if (!dup) {
			IvGameArt_free(out);
			return false;
		}
		for (int i = 0; i < out->count; i++)
			for (int j = i + 1; j < out->count; j++)
				if (strcasecmp(out->rows[i].label, out->rows[j].label) == 0)
					dup[i] = dup[j] = true;
		for (int i = 0; i < out->count; i++)
			if (dup[i])
				snprintf(out->rows[i].label, sizeof(out->rows[i].label), "%s", strrchr(out->rows[i].path, '/') + 1);
		free(dup);
	}
	if (out->count > 1)
		qsort(out->rows, (size_t)out->count, sizeof(*out->rows), cmp_rows);
	return true;
}

bool IvGameArt_listConsoles(const char* roms_root, IvGameList* out) {
	return roms_root && out && list_dir(roms_root, true, out);
}

bool IvGameArt_listGames(const char* dir, IvGameList* out) {
	return dir && out && list_dir(dir, false, out);
}

static bool copy_str(char* out, size_t size, const char* s, size_t len) {
	if (len >= size)
		return false;
	memcpy(out, s, len);
	out[len] = '\0';
	return true;
}

bool IvGameArt_locate(const char* rom, const char* roms_root, char* dir_out, size_t dir_size,
					  char* row_out, size_t row_size) {
	if (!rom || !roms_root || !dir_out || !row_out)
		return false;
	size_t root_len = strlen(roms_root);
	if (root_len == 0 || strncmp(rom, roms_root, root_len) != 0 || rom[root_len] != '/' ||
		access(rom, F_OK) != 0)
		return false;
	const char* slash = strrchr(rom, '/');
	size_t parent_len = (size_t)(slash - rom);
	if (parent_len <= root_len)
		return false; // a file directly in Roms is no console's game
	char parent[MAX_PATH];
	if (!copy_str(parent, sizeof(parent), rom, parent_len))
		return false;
	const char* pslash = strrchr(parent, '/');
	// a disc inside a folder game: the folder is the row, in its own parent
	if ((size_t)(pslash - parent) > root_len && is_folder_game(parent))
		return copy_str(dir_out, dir_size, parent, (size_t)(pslash - parent)) &&
			   copy_str(row_out, row_size, parent, strlen(parent));
	return copy_str(dir_out, dir_size, parent, strlen(parent)) &&
		   copy_str(row_out, row_size, rom, strlen(rom));
}

bool IvGameArt_targetBase(const char* game_path, char* out, size_t size) {
	if (!game_path || !out || size == 0)
		return false;
	char png[MAX_PATH];
	ROM_mediaArtVariantPath(game_path, "screenshot", png, sizeof(png));
	size_t len = strlen(png);
	if (len < 4 || strcmp(png + len - 4, ".png") != 0)
		return false; // too long for ROM_mediaArtVariantPath
	return copy_str(out, size, png, len - 4);
}

bool IvGameArt_hasArt(const char* base) {
	char p[MAX_PATH];
	for (int i = 0; i < ART_EXT_COUNT; i++)
		if (snprintf(p, sizeof(p), "%s%s", base, art_exts[i]) < (int)sizeof(p) && access(p, F_OK) == 0)
			return true;
	return false;
}

static bool copy_file(const char* src, const char* dst) {
	FILE* in = fopen(src, "rb");
	if (!in)
		return false;
	FILE* out = fopen(dst, "wb");
	if (!out) {
		fclose(in);
		return false;
	}
	char buf[64 * 1024];
	size_t n;
	bool ok = true;
	while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0)
		ok = fwrite(buf, 1, n, out) == n;
	ok = ok && !ferror(in) && fflush(out) == 0 && fsync(fileno(out)) == 0;
	fclose(in);
	if (fclose(out) != 0)
		ok = false;
	return ok;
}

bool IvGameArt_install(const char* src, const char* base, IvGameArtConvertFn convert) {
	if (!src || !base || access(src, R_OK) != 0)
		return false;
	const char* dot = strrchr(src, '.');
	if (!dot || strchr(dot, '/'))
		return false;
	char ext[8];
	if (strlen(dot) >= sizeof(ext))
		return false;
	for (size_t i = 0; i <= strlen(dot); i++)
		ext[i] = (char)tolower((unsigned char)dot[i]);
	bool needs_convert = strcmp(ext, ".bmp") == 0 || strcmp(ext, ".gif") == 0;
	const char* out_ext = needs_convert				  ? ".png"
						  : strcmp(ext, ".jpeg") == 0 ? ".jpg"
													  : ext;
	if (!needs_convert && strcmp(out_ext, ".png") != 0 && strcmp(out_ext, ".jpg") != 0 &&
		strcmp(out_ext, ".webp") != 0)
		return false;
	if (needs_convert && !convert)
		return false;

	const char* slash = strrchr(base, '/');
	if (!slash)
		return false;
	char dir[MAX_PATH], dst[MAX_PATH], tmp[MAX_PATH];
	if (!copy_str(dir, sizeof(dir), base, (size_t)(slash - base)) ||
		snprintf(dst, sizeof(dst), "%s%s", base, out_ext) >= (int)sizeof(dst) ||
		// dot-named so no browser lists it; same extension so the converter writes that format
		snprintf(tmp, sizeof(tmp), "%s/.%s.gameart%s", dir, slash + 1, out_ext) >= (int)sizeof(tmp))
		return false;
	mkdir_p(dir);
	bool ok = needs_convert ? convert(src, tmp) : copy_file(src, tmp);
	if (!ok || rename(tmp, dst) != 0) {
		unlink(tmp);
		return false;
	}
	for (int i = 0; i < ART_EXT_COUNT; i++) {
		char other[MAX_PATH];
		if (strcmp(art_exts[i], out_ext) != 0 &&
			snprintf(other, sizeof(other), "%s%s", base, art_exts[i]) < (int)sizeof(other))
			unlink(other);
	}
	return true;
}
