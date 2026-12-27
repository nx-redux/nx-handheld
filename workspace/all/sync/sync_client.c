#define _GNU_SOURCE // cpu_set_t
// Device Sync's client side: the rsync client runs, the peer's folder
// listings, the ROM excludes, and one phase of a sync (sync_client_phase). No
// SDL, so a host test runs the real phases against a real daemon
// (scripts/tests/test-sync-client-daemon.sh).
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "defines.h"
#include "utils.h"
#include "sync_affinity.h"
#include "sync_rsyncd.h"
#include "sync_internal.h"

#define ROMS_EXCLUDES_PATH "/tmp/sync-roms-excludes.txt"
#define RSYNC_EXIT_PARTIAL 23 // some files or folders couldn't be read or sent

static FILE* popen_rsync(const char* cmd) {
	cpu_set_t pinned;
	bool unpinned = unpin_thread(&pinned);
	FILE* fp = popen(cmd, "r");
	if (unpinned)
		repin_thread(&pinned);
	return fp;
}

// Progress tracking for current phase
volatile int phase_files_done = 0;
volatile int phase_files_total = 0;
volatile int phase_files_transferred = 0;
// The phase's rsync said "Unknown module" (an older peer, no [bios] or
// [collections]).
bool phase_unknown_module = false;

// Parse "xfr#N, to-chk=X/Y" from rsync --info=progress2 output.
static void parse_progress2(const char* line) {
	int xfr, done, total;
	int got = sync_parse_progress2(line, &xfr, &done, &total);
	if (got & SYNC_PROGRESS_XFR)
		phase_files_transferred = xfr;
	if (got & SYNC_PROGRESS_CHK) {
		phase_files_total = total;
		phase_files_done = done;
	}
}

// The top-level entries of a local folder (only its folders when dirs_only);
// none when it doesn't exist.
static void local_entries(const char* path, bool dirs_only, SyncNames* out) {
	DIR* dir = opendir(path);
	if (!dir)
		return;
	struct dirent* e;
	while ((e = readdir(dir)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (dirs_only) {
			char full[MAX_PATH * 2];
			struct stat st;
			snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
			if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode))
				continue;
		}
		sync_names_add(out, e->d_name);
	}
	closedir(dir);
}

// The lines rsync explains a failure with.
static bool line_is_error(const char* line) {
	return !strncmp(line, "rsync:", 6) || !strncmp(line, "@ERROR", 6);
}

// Lists the peer's roms/<folder> ("" = roms/ itself) from its daemon.
// --8-bit-output: names raw, not with each non-ASCII byte as \#ooo. rsync's
// exit code, or -1; reason gets its first error line, or "".
static int list_peer(const char* folder, bool dirs_only, SyncNames* out, char* reason, size_t reason_size) {
	char cmd[MAX_PATH * 8 + 256];
	char bin_q[MAX_PATH * 4];
	char dir_q[MAX_PATH * 4];
	reason[0] = '\0';
	if (shellEscapeQuotes(bin_q, sizeof(bin_q), sync_rsyncd_bin()) < 0 ||
		shellEscapeQuotes(dir_q, sizeof(dir_q), folder) < 0)
		return -1;
	snprintf(cmd, sizeof(cmd), "'%s' --list-only --8-bit-output --timeout=30 'rsync://%s:%d/roms/%s%s' 2>&1",
			 bin_q, peer_ip, SYNC_RSYNC_PORT, dir_q,
			 folder[0] ? "/" : "");
	FILE* fp = popen_rsync(cmd);
	if (!fp)
		return -1;
	char line[MAX_PATH * 2];
	char name[MAX_PATH];
	while (fgets(line, sizeof(line), fp)) {
		bool is_dir = false;
		if (sync_list_line_name(line, name, sizeof(name), &is_dir)) {
			if (is_dir || !dirs_only)
				sync_names_add(out, name);
		} else if (!reason[0] && line_is_error(line)) {
			snprintf(reason, reason_size, "%.*s", (int)reason_size - 1, line);
		}
	}
	int status = pclose(fp);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// The top-level entries of the peer's roms/<folder> ("" = roms/ itself).
// False when rsync fails; its reason goes to the log.
bool sync_peer_entries(const char* folder, bool dirs_only, SyncNames* out) {
	char reason[LOG_LINE_LEN];
	bool ok = list_peer(folder, dirs_only, out, reason, sizeof(reason)) == 0;
	if (!ok && reason[0] && !sync_cancel)
		log_add(reason);
	return ok;
}

// rsync exits 23 for a folder that isn't there. The daemon matches a name with
// a wildcard in it as a pattern, so the name goes there made literal.
int sync_peer_has_folder(const char* folder, bool* has_map) {
	char literal[MAX_PATH * 2];
	char reason[LOG_LINE_LEN];
	SyncNames entries = {0};
	*has_map = false;
	if (sync_escape_pattern(folder, literal, sizeof(literal)) < 0)
		return -1;
	int ret = list_peer(literal, false, &entries, reason, sizeof(reason));
	for (int i = 0; i < entries.count && !*has_map; i++)
		*has_map = sync_is_map_name(entries.items[i]);
	sync_names_free(&entries);
	if (ret == 0 || ret == RSYNC_EXIT_PARTIAL)
		return ret == 0;
	if (reason[0] && !sync_cancel)
		log_add(reason);
	return -1;
}

// A folder's entries on this device (local) or the peer.
static bool side_entries(bool local, const char* folder, SyncNames* out) {
	if (!local)
		return sync_peer_entries(folder, false, out);
	char path[MAX_PATH * 2];
	snprintf(path, sizeof(path), "%s/%s", ROMS_PATH, folder);
	local_entries(path, false, out);
	return true;
}

// One side's folders, each listed at most once per phase (a folder is the
// sibling of several others).
typedef struct {
	bool local;
	const SyncNames* folders;
	SyncNames* lists;
	bool* listed;
} FolderListings;

// The entries of folders->items[i], or NULL when listing fails.
static const SyncNames* folder_listing(FolderListings* c, int i) {
	if (!c->listed[i]) {
		if (!side_entries(c->local, c->folders->items[i], &c->lists[i]))
			return NULL;
		c->listed[i] = true;
	}
	return &c->lists[i];
}

static bool append_names(SyncNames* to, const SyncNames* from) {
	for (int i = 0; i < from->count; i++)
		if (!sync_names_add(to, from->items[i]))
			return false;
	return true;
}

// No second copy across a console's emulator folders: writes the ROM run's
// --exclude-from file for SYNC_PHASE_ROMS_PUSH (we send) or _PULL (the peer
// sends). For each sending folder with a sibling on the receiving side, the
// games the receiver keeps in a sibling but not in that folder stay out
// (sync_proto.c). Then the rules that keep the alias maps out: sync_maps merges
// them. Returns the number of games left out, or -1 when a listing
// or the file fails.
static int write_roms_excludes(int phase) {
	bool push = phase == SYNC_PHASE_ROMS_PUSH;
	SyncNames mine = {0}, theirs = {0}, excludes = {0}, ports = {0};
	FolderListings recv = {!push, NULL, NULL, NULL};
	int ret = -1;
	local_entries(ROMS_PATH, true, &mine);
	if (!sync_peer_entries("", true, &theirs))
		goto done;
	const SyncNames* senders = push ? &mine : &theirs;
	recv.folders = push ? &theirs : &mine;
	recv.lists = calloc(recv.folders->count + 1, sizeof(*recv.lists));
	recv.listed = calloc(recv.folders->count + 1, sizeof(*recv.listed));
	if (!recv.lists || !recv.listed)
		goto done;
	for (int i = 0; i < senders->count && !sync_cancel; i++) {
		const char* folder = senders->items[i];
		SyncNames siblings = {0}, sent = {0};
		const SyncNames* kept = NULL;
		static const SyncNames none = {0};
		bool ok = true;
		for (int j = 0; j < recv.folders->count && ok; j++) {
			const SyncNames* list = NULL;
			if (sync_is_sibling(folder, recv.folders->items[j]))
				ok = (list = folder_listing(&recv, j)) && append_names(&siblings, list);
		}
		if (ok && siblings.count) {
			ok = side_entries(push, folder, &sent);
			int x = sync_names_find(recv.folders, folder);
			if (ok && x >= 0)
				ok = (kept = folder_listing(&recv, x)) != NULL;
			if (ok)
				ok = sync_sibling_excludes(folder, &sent, kept ? kept : &none, &siblings, &excludes) >= 0;
		}
		sync_names_free(&siblings);
		sync_names_free(&sent);
		if (!ok)
			goto done;
	}
	if (sync_cancel)
		goto done;
	int games = excludes.count;
	if (!sync_ports_folders(&mine, &ports) || !sync_ports_folders(&theirs, &ports) ||
		sync_roms_map_rules(&ports, &excludes) < 0)
		goto done;

	FILE* fp = fopen(ROMS_EXCLUDES_PATH, "w");
	if (!fp)
		goto done;
	for (int i = 0; i < excludes.count; i++)
		fprintf(fp, "%s\n", excludes.items[i]);
	ret = fclose(fp) == 0 ? games : -1;

done:
	if (recv.lists)
		for (int i = 0; i < recv.folders->count; i++)
			sync_names_free(&recv.lists[i]);
	free(recv.lists);
	free(recv.listed);
	sync_names_free(&mine);
	sync_names_free(&theirs);
	sync_names_free(&excludes);
	sync_names_free(&ports);
	return ret;
}

static int run_rsync_cmd(const char* cmd, SyncLineFn fn, void* ctx);

int run_rsync_copy_lines(bool push, const char* module, const char* dir, const char* opts, const char* extra,
						 SyncLineFn fn, void* ctx) {
	char cmd[MAX_PATH * 8 + 2048]; // two quoted runtime paths + rsync options
	char bin_q[MAX_PATH * 4];
	char dir_q[MAX_PATH * 4];
	if (shellEscapeQuotes(bin_q, sizeof(bin_q), sync_rsyncd_bin()) < 0 ||
		shellEscapeQuotes(dir_q, sizeof(dir_q), dir) < 0)
		return -1;
	int n;
	if (push)
		n = snprintf(cmd, sizeof(cmd), "'%s' %s %s '%s'/ rsync://%s:%d/%s/ 2>&1",
					 bin_q, opts, extra, dir_q, peer_ip, SYNC_RSYNC_PORT, module);
	else
		n = snprintf(cmd, sizeof(cmd), "'%s' %s %s rsync://%s:%d/%s/ '%s'/ 2>&1",
					 bin_q, opts, extra, peer_ip, SYNC_RSYNC_PORT, module, dir_q);
	if (n < 0 || (size_t)n >= sizeof(cmd))
		return -1; // a cut command could name another folder
	return run_rsync_cmd(cmd, fn, ctx);
}

int run_rsync_copy(bool push, const char* module, const char* dir, const char* opts, const char* extra) {
	return run_rsync_copy_lines(push, module, dir, opts, extra, NULL, NULL);
}

// Run one phase's rsync; the collections phase has its own.
// extra: options the BIOS and ROM phases add, "" for the others.
static int run_rsync_phase(int phase, const char* extra) {
	// --modify-window=1: FAT32 cards keep mtimes at 2-second resolution, so a
	// received file's timestamp rounds down and would otherwise count as
	// changed (and be re-sent) on every later run.
	// No --inplace: a cut transfer would leave a truncated file with a fresh
	// mtime, which --update then prefers over the good copy on both devices.
	// The receiver writes a temp file beside it and renames it when complete.
	const char* rsync_opts = "-rtv --update --no-perms --omit-dir-times --modify-window=1 --info=progress2 " SYNC_RSYNC_TIMEOUT_ARGS " " SYNC_JUNK_CLIENT_ARGS;
	// Of .userdata/shared only the save states and their slot pictures and
	// markers travel (sync_proto.c); settings, recents and RA data stay put.
	char shared_filter[1024];
	if (sync_shared_client_args(shared_filter, sizeof(shared_filter)) < 0)
		return -1;

	// What a save or state run replaces is kept on this device: the peer's files
	// are fetched before a push, this device's own moved aside by the pull.
	if (phase >= 1 && phase <= 4) {
		bool push = phase <= 2;
		bool states = phase % 2 == 1;
		const char* module = states ? "shared" : "saves";
		const char* dir = states ? SHARED_DATA_PATH : SAVES_PATH;
		const char* filter = states ? shared_filter : "";
		if (push) {
			int kept = sync_backup_keep_peer(module, dir, rsync_opts, filter);
			return kept != 0 ? kept : run_rsync_copy(true, module, dir, rsync_opts, filter);
		}
		char backup[MAX_PATH], backup_q[MAX_PATH], args[sizeof(shared_filter) + MAX_PATH + 64];
		if (!sync_backup_dir(module, backup, sizeof(backup)) || shellEscapeQuotes(backup_q, sizeof(backup_q), backup) < 0)
			return -1;
		snprintf(args, sizeof(args), "%s --backup --backup-dir='%s'", filter, backup_q);
		return run_rsync_copy(false, module, dir, rsync_opts, args);
	}

	switch (phase) {
	case SYNC_PHASE_BIOS_PUSH:
		return run_rsync_copy(true, "bios", BIOS_PATH, rsync_opts, extra);
	case SYNC_PHASE_BIOS_PULL:
		return run_rsync_copy(false, "bios", BIOS_PATH, rsync_opts, extra);
	case SYNC_PHASE_ROMS_PUSH:
		return run_rsync_copy(true, "roms", ROMS_PATH, rsync_opts, extra);
	case SYNC_PHASE_ROMS_PULL:
		return run_rsync_copy(false, "roms", ROMS_PATH, rsync_opts, extra);
	default:
		return -1;
	}
}

// Run one rsync command line and capture its output line by line
// into the log buffer (or fn, run_rsync_copy_lines), the progress into the phase
// counters. rsync's exit code.
static int run_rsync_cmd(const char* cmd, SyncLineFn fn, void* ctx) {
	phase_files_done = 0;
	phase_files_total = 0;
	phase_files_transferred = 0;
	phase_unknown_module = false;

	FILE* fp = popen_rsync(cmd);
	if (!fp)
		return -1;

	char line[SYNC_LINE_MAX];
	while (sync_read_line_cr(line, sizeof(line), fp) != NULL) {
		if (sync_cancel)
			break;

		if (sync_line_is_unknown_module(line))
			phase_unknown_module = true;

		if (fn) {
			fn(line, ctx);
			if (line_is_error(line))
				log_add(line);
			continue;
		}

		// Skip blank lines and rsync noise
		if (line[0] == '\0')
			continue;
		if (strncmp(line, "sending incremental", 19) == 0)
			continue;
		if (strncmp(line, "receiving incremental", 20) == 0)
			continue;
		if (strncmp(line, "sent ", 5) == 0)
			continue;
		if (strncmp(line, "total size", 10) == 0)
			continue;

		// Check for progress2 info (contains "to-chk=" or "xfr#")
		if (strstr(line, "to-chk=") || strstr(line, "to-check=")) {
			parse_progress2(line);
			continue; // don't add raw progress lines to log
		}

		// Skip lines that are just progress percentages (e.g. "  1,234,567  50%  ...")
		if (line[0] == ' ' && strstr(line, "%"))
			continue;

		log_add(line);
	}

	int status = pclose(fp);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int sync_client_phase(int phase, int* transferred, int* scanned, bool* skipped) {
	*transferred = 0;
	*scanned = 0;
	*skipped = false;
	bool roms_phase = sync_is_roms_phase(phase);
	bool bios_phase = sync_is_bios_phase(phase);
	int result = 0;
	// A game the receiving side keeps in another emulator folder of
	// the console isn't copied again (no second copy).
	if (roms_phase) {
		int kept = write_roms_excludes(phase);
		if (kept < 0 && sync_cancel) {
			// B during the listing: end as a cancel between phases does.
			unlink(ROMS_EXCLUDES_PATH);
			return 0;
		} else if (kept < 0) {
			log_add("ERROR: Couldn't list the ROM folders");
			result = -1;
		} else if (kept > 0) {
			char msg[LOG_LINE_LEN];
			snprintf(msg, sizeof(msg), "  %d games already in another emulator folder", kept);
			log_add(msg);
		}
	}
	const char* extra = "";
	if (roms_phase)
		extra = SYNC_ROMS_NO_ART_ARGS " --exclude-from=" ROMS_EXCLUDES_PATH;
	else if (bios_phase)
		extra = SYNC_BIOS_ARGS;
	int coll_changed = 0, coll_scanned = 0;
	if (phase == SYNC_PHASE_COLLECTIONS) {
		result = sync_collections(&coll_changed, &coll_scanned);
		// B mid-merge: end as a cancel between phases does.
		if (sync_cancel)
			return 0;
	} else if (result == 0)
		result = run_rsync_phase(phase, extra);
	unlink(ROMS_EXCLUDES_PATH);
	// An older peer has no [bios] or [collections] module (rsync exit
	// 5, "Unknown module"): go on without them rather than fail the
	// sync.
	if (!sync_cancel && sync_phase_skippable(phase, result, phase_unknown_module)) {
		log_add(phase == SYNC_PHASE_COLLECTIONS ? "Collections skipped: update the other device"
												: "BIOS skipped: update the other device");
		*skipped = true;
		return 0;
	}
	int phase_transferred = phase_files_transferred;
	int phase_scanned = phase_files_total;
	if (phase == SYNC_PHASE_COLLECTIONS) {
		phase_transferred = coll_changed;
		phase_scanned = coll_scanned;
	}
	// Then the art this side or the peer has none of (never replaced).
	if (result == 0 && roms_phase && !sync_cancel) {
		log_add(phase == SYNC_PHASE_ROMS_PUSH ? "  Pushing missing art" : "  Pulling missing art");
		result = run_rsync_phase(phase, SYNC_ROMS_ART_ARGS);
		phase_transferred += phase_files_transferred;
		phase_scanned += phase_files_total;
	}
	// Both ROM runs are over: every folder a map can belong to is in place.
	if (result == 0 && phase == SYNC_PHASE_ROMS_PULL && !sync_cancel) {
		int maps_changed = 0, maps_scanned = 0;
		log_add("  Merging game names");
		result = sync_maps(&maps_changed, &maps_scanned);
		phase_transferred += maps_changed;
		phase_scanned += maps_scanned;
	}
	*transferred = phase_transferred;
	*scanned = phase_scanned;
	return result;
}
