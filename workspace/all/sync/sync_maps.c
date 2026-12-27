// Device Sync's alias maps: pull the peer's map.txt files, merge each both ways
// name by name, push the changed ones back.
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "defines.h"
#include "file_ops.h"
#include "utils.h"
#include "sync_internal.h"

// mkdtemp() templates: the peer's maps in, the peer's merged ones out.
#define MAPS_TMP_TEMPLATE "/tmp/sync-maps-XXXXXX"
#define MAPS_RULES_DIR "/tmp"
#define MAPS_RULES_NAME "sync-maps-rules.txt"

// A map's path under Roms/ is shorter than this, so that no path built from it
// is ever cut; a longer one is left alone on both devices.
#define MAP_REL_MAX (MAX_PATH - 64)

// "<root>/<rel>", or root when rel is "". False when it doesn't fit.
static bool join_path(char* out, size_t size, const char* root, const char* rel) {
	int n = snprintf(out, size, "%s%s%s", root, rel[0] ? "/" : "", rel);
	return n >= 0 && (size_t)n < size;
}

// The alias maps under root/rel ("" = root), as paths under root: map.txt in any
// case, a regular file. Skips what the pull filter skips (junk, a console's
// .media, a port's own folder). depth: rel's folders. False when a folder
// can't be read, when out of memory, or on a cancel: a map that only looks
// absent here could otherwise be replaced by the peer's.
static bool map_files(const char* root, const char* rel, int depth, SyncNames* out) {
	char path[MAX_PATH * 2];
	if (!join_path(path, sizeof(path), root, rel))
		return false;
	DIR* d = opendir(path);
	if (!d)
		return depth > 0 && errno == ENOENT; // gone since its parent was listed
	bool ports = depth == 1 && sync_is_ports_folder(rel);
	bool ok = true;
	while (ok && !sync_cancel) {
		errno = 0;
		struct dirent* e = readdir(d);
		if (!e) {
			ok = errno == 0; // a read error is not the end of the folder
			break;
		}
		const char* name = e->d_name;
		if (!strcmp(name, ".") || !strcmp(name, "..") || !strncmp(name, "._", 2) || !strcmp(name, ".DS_Store"))
			continue;
		char child[MAP_REL_MAX];
		int n = snprintf(child, sizeof(child), "%s%s%s", rel, rel[0] ? "/" : "", name);
		if (n < 0 || (size_t)n >= sizeof(child))
			continue;
		bool is_dir = e->d_type == DT_DIR;
		bool is_file = e->d_type == DT_REG;
		if (e->d_type == DT_UNKNOWN) {
			struct stat st;
			if (!join_path(path, sizeof(path), root, child) || lstat(path, &st) != 0)
				continue;
			is_dir = S_ISDIR(st.st_mode);
			is_file = S_ISREG(st.st_mode);
		}
		if (is_file && sync_is_map_name(name))
			ok = sync_names_add(out, child);
		else if (is_dir && !ports && !(depth == 1 && !strcmp(name, ".media")))
			ok = map_files(root, child, depth + 1, out);
	}
	closedir(d);
	return ok && !sync_cancel;
}

// Roms/<rel>'s folder on this device, each part matched in any case: 1 with the
// folder as it is spelled here in found, 0 when there's none, -1 when a folder
// can't be read.
static int find_folder_here(const char* rel, char* found, size_t size) {
	char rest[MAP_REL_MAX];
	snprintf(rest, sizeof(rest), "%s", rel);
	found[0] = '\0';
	char* save = NULL;
	for (char* part = strtok_r(rest, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
		char path[MAX_PATH * 2], name[MAX_PATH], next[MAP_REL_MAX];
		if (!join_path(path, sizeof(path), ROMS_PATH, found))
			return -1;
		int f = sync_find_ci(path, part, name, sizeof(name));
		if (f <= 0)
			return f;
		struct stat st;
		if (!join_path(next, sizeof(next), found, name) || !join_path(path, sizeof(path), ROMS_PATH, next))
			return -1;
		if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
			return 0;
		snprintf(found, size, "%s", next);
	}
	return 1;
}

// Splits "<dir>/<name>" (dir "" for a name alone).
static const char* split_rel(const char* rel, char* dir, size_t size) {
	const char* slash = strrchr(rel, '/');
	snprintf(dir, size, "%.*s", slash ? (int)(slash - rel) : 0, rel);
	return slash ? slash + 1 : rel;
}

// Writes lines to root/<dir>/<name>, making the folder first when make_dir.
static bool write_map(const char* root, const char* dir, const char* name, bool make_dir, const SyncNames* lines) {
	char path[MAX_PATH]; // as long as mkdir_p takes
	if (!join_path(path, sizeof(path), root, dir))
		return false;
	if (make_dir)
		mkdir_p(path);
	return sync_write_lines(path, name, lines);
}

// root/rel's time, 0 when it has none.
static time_t map_time(const char* root, const char* rel) {
	char path[MAX_PATH * 2];
	struct stat st;
	return join_path(path, sizeof(path), root, rel) && stat(path, &st) == 0 ? st.st_mtime : 0;
}

// Reads root/rel; a file gone since the listing counts as absent (*rel NULL).
static enum SyncRead read_map(const char* root, const char** rel, SyncNames* out) {
	if (!*rel)
		return SYNC_READ_ABSENT;
	char dir[MAP_REL_MAX], path[MAX_PATH * 2];
	const char* name = split_rel(*rel, dir, sizeof(dir));
	if (!join_path(path, sizeof(path), root, dir))
		return SYNC_READ_FAIL;
	enum SyncRead ret = sync_read_lines(path, name, out);
	if (ret == SYNC_READ_ABSENT)
		*rel = NULL;
	return ret;
}

// One map both ways: local is its path under Roms/ here, peer its path in
// in_dir (either NULL when that side has none; the two may differ in case). Both
// sides get the same lines, the later file's name for a game both renamed (this
// device's on equal times). A side is written only when its lines change, and
// only where it has the folder: the peer's version is staged in out_dir. A map
// the pull brought no counterpart for isn't pushed into a folder that holds one:
// a card that ignores the case of all letters finds "Pokémon" under "POKÉMON",
// which don't pair here. False fails the phase.
static bool merge_map(const char* local, const char* peer, const char* in_dir, const char* out_dir,
					  int* touched, int* pushed) {
	const char* shown = local ? local : peer;
	SyncNames a = {0}, b = {0}, merged = {0};
	char dir[MAP_REL_MAX], here[MAP_REL_MAX];
	char msg[LOG_LINE_LEN];
	const char* fault = NULL; // the log line's end when this map stops here
	bool ok = false;
	bool here_changed = false, there_changed = false;

	enum SyncRead ra = read_map(ROMS_PATH, &local, &a);
	enum SyncRead rb = read_map(in_dir, &peer, &b);
	if (ra == SYNC_READ_FAIL || rb == SYNC_READ_FAIL) {
		fault = "couldn't be read";
		goto done;
	}
	if (ra == SYNC_READ_NUL || rb == SYNC_READ_NUL || ra == SYNC_READ_BIG || rb == SYNC_READ_BIG) {
		fault = ra == SYNC_READ_NUL || rb == SYNC_READ_NUL ? "skipped (a NUL byte in it)" : "skipped (over 1 MB)";
		ok = true;
		goto done;
	}
	if ((!local && !peer) || (local && peer && sync_lines_equal(&a, &b))) {
		ok = true;
		goto done;
	}

	bool peer_newer = !local || (peer && map_time(in_dir, peer) > map_time(ROMS_PATH, local));
	if (sync_map_merge(peer_newer ? &b : &a, peer_newer ? &a : &b, &merged) < 0)
		goto done;

	if (!local) {
		const char* name = split_rel(peer, dir, sizeof(dir));
		int f = find_folder_here(dir, here, sizeof(here));
		if (f < 0) {
			fault = "couldn't be written";
			goto done;
		}
		here_changed = f > 0;
		if (here_changed && !write_map(ROMS_PATH, here, name, false, &merged)) {
			fault = "couldn't be written";
			goto done;
		}
	} else if (!sync_lines_equal(&a, &merged)) {
		const char* name = split_rel(local, dir, sizeof(dir));
		here_changed = true;
		if (!write_map(ROMS_PATH, dir, name, false, &merged)) {
			fault = "couldn't be written";
			goto done;
		}
	}

	if (!peer || !sync_lines_equal(&b, &merged)) {
		const char* name = split_rel(peer ? peer : local, dir, sizeof(dir));
		bool has_map = false;
		int f = peer || !dir[0] ? 1 : sync_peer_has_folder(dir, &has_map);
		if (f < 0)
			goto done;
		if (f > 0 && has_map) {
			fault = "skipped (another one is there)";
			ok = true;
			goto done;
		}
		there_changed = f > 0;
		if (there_changed) {
			if (!write_map(out_dir, dir, name, true, &merged)) {
				fault = "couldn't be staged";
				goto done;
			}
			(*pushed)++;
		}
	}
	if (here_changed || there_changed) {
		(*touched)++;
		fault = "merged";
	}
	ok = true;

done:
	if (fault) {
		snprintf(msg, sizeof(msg), "%s%.88s: %s", ok ? "  " : "ERROR: ", shown, fault);
		log_add(msg);
	}
	sync_names_free(&a);
	sync_names_free(&b);
	sync_names_free(&merged);
	return ok;
}

// The Ports folders of both sides (the pull's filter needs the peer's too).
static bool ports_folders(SyncNames* ports) {
	SyncNames folders = {0};
	DIR* d = opendir(ROMS_PATH);
	bool ok = d != NULL;
	struct dirent* e;
	while (ok && (e = readdir(d)) != NULL)
		ok = sync_names_add(&folders, e->d_name);
	if (d)
		closedir(d);
	ok = ok && sync_peer_entries("", true, &folders) && sync_ports_folders(&folders, ports);
	sync_names_free(&folders);
	return ok;
}

int sync_maps(int* changed, int* scanned) {
	char in_dir[] = MAPS_TMP_TEMPLATE;
	char out_dir[] = MAPS_TMP_TEMPLATE;
	bool have_in = mkdtemp(in_dir) != NULL;
	bool have_out = mkdtemp(out_dir) != NULL;
	SyncNames ports = {0}, rules = {0}, mine = {0}, theirs = {0};
	bool* paired = NULL;
	int touched = 0, pushed = 0, seen = 0;
	int ret = -1;
	*changed = 0;
	*scanned = 0;
	if (!have_in || !have_out) {
		log_add("ERROR: Couldn't make a temp folder");
		goto done;
	}

	if (!ports_folders(&ports) || sync_maps_pull_rules(&ports, &rules) < 0 ||
		!sync_write_lines(MAPS_RULES_DIR, MAPS_RULES_NAME, &rules)) {
		if (!sync_cancel)
			log_add("ERROR: Couldn't list the ROM folders");
		goto done;
	}
	if (sync_cancel)
		goto done;
	ret = run_rsync_copy(false, "roms", in_dir, SYNC_MAPS_RSYNC_OPTS,
						 "-m --exclude-from=" MAPS_RULES_DIR "/" MAPS_RULES_NAME);
	if (ret != 0 || sync_cancel)
		goto done;
	ret = -1;

	if (!map_files(ROMS_PATH, "", 0, &mine) || !map_files(in_dir, "", 0, &theirs)) {
		if (!sync_cancel)
			log_add("ERROR: Couldn't list the game name files");
		goto done;
	}
	paired = calloc(theirs.count + 1, sizeof(*paired));
	if (!paired)
		goto done;
	// A path here pairs with the peer's in any case (FAT matches names so).
	for (int i = 0; i < mine.count; i++, seen++) {
		if (sync_cancel)
			goto done;
		int j = sync_names_find_ci(&theirs, mine.items[i]);
		if (j >= 0)
			paired[j] = true;
		if (!merge_map(mine.items[i], j >= 0 ? theirs.items[j] : NULL, in_dir, out_dir, &touched, &pushed))
			goto done;
	}
	for (int j = 0; j < theirs.count; j++) {
		if (paired[j])
			continue;
		if (sync_cancel)
			goto done;
		if (!merge_map(NULL, theirs.items[j], in_dir, out_dir, &touched, &pushed))
			goto done;
		seen++;
	}

	if (sync_cancel)
		goto done;
	if (pushed) {
		ret = run_rsync_copy(true, "roms", out_dir, SYNC_MAPS_RSYNC_OPTS, "");
		if (ret != 0)
			goto done;
	}
	ret = 0;
	*changed = touched;
	*scanned = seen;

done:
	free(paired);
	sync_names_free(&ports);
	sync_names_free(&rules);
	sync_names_free(&mine);
	sync_names_free(&theirs);
	unlink(MAPS_RULES_DIR "/" MAPS_RULES_NAME);
	if (have_in)
		FileOps_removeTree(in_dir);
	if (have_out)
		FileOps_removeTree(out_dir);
	return ret;
}
