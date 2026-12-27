// Device Sync's copies of replaced saves and states: one session folder per
// sync, <root>/<session>/<module>/<path as in the module>, under a size limit.
// They stay on the client: the daemon keeps nothing of what a push replaces, so
// the peer's files are fetched before it.
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "defines.h"
#include "file_ops.h"
#include "file_util.h"
#include "utils.h"
#include "sync_internal.h"

// Per device: Device Sync carries nothing of .userdata/<platform>/.
#define BACKUP_ROOT USERDATA_PATH "/sync-backup"
#define REPLACED_LIST_PATH "/tmp/sync-replaced.txt"
// The times come over with the copies; the files keep the paths they have in
// the module.
#define BACKUP_FETCH_OPTS                                                                      \
	"-t --no-perms --omit-dir-times --info=progress2 --from0 --files-from=" REPLACED_LIST_PATH \
	" " SYNC_RSYNC_TIMEOUT_ARGS

// A fetch that fails with less than this free is put down to a full card.
#define BACKUP_LOW_SPACE_BYTES (16ULL * 1024 * 1024)

static char session[64]; // this sync's folder name, "" outside one

// Adds the size and number of the files under path. False when part of it
// can't be read: the totals are then too low.
static bool tree_totals(const char* path, long long* bytes, int* files) {
	DIR* d = opendir(path);
	if (!d)
		return errno == ENOENT;
	bool ok = true;
	struct dirent* e;
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		char child[MAX_PATH * 2];
		struct stat st;
		int n = snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
		if (n < 0 || (size_t)n >= sizeof(child) || lstat(child, &st) != 0) {
			ok = false;
		} else if (S_ISDIR(st.st_mode)) {
			ok = tree_totals(child, bytes, files) && ok;
		} else {
			*bytes += st.st_size;
			(*files)++;
		}
	}
	closedir(d);
	return ok;
}

static int by_number(const void* a, const void* b) {
	int na = sync_backup_session_number(*(char* const*)a), nb = sync_backup_session_number(*(char* const*)b);
	return na != nb ? (na > nb) - (na < nb) : strcmp(*(char* const*)a, *(char* const*)b);
}

// The session folders, oldest first. Other names in the backup folder are left
// alone.
static void list_sessions(SyncNames* out) {
	DIR* d = opendir(BACKUP_ROOT);
	if (!d)
		return;
	struct dirent* e;
	while ((e = readdir(d)) != NULL)
		if (sync_backup_session_number(e->d_name) >= 0)
			sync_names_add(out, e->d_name);
	closedir(d);
	if (out->count)
		qsort(out->items, out->count, sizeof(*out->items), by_number);
}

// Deletes the oldest sessions until the rest fits the limit, and returns the
// newest one's number (0 for none). A cancel stops it between two sessions; the
// next sync's start goes on.
static int prune(void) {
	SyncNames sessions = {0};
	list_sessions(&sessions);
	int newest = sessions.count ? sync_backup_session_number(sessions.items[sessions.count - 1]) : 0;
	long long* sizes = calloc(sessions.count + 1, sizeof(*sizes));
	if (sizes) {
		char path[MAX_PATH];
		for (int i = 0; i < sessions.count && !sync_cancel; i++) {
			int files = 0;
			snprintf(path, sizeof(path), BACKUP_ROOT "/%s", sessions.items[i]);
			tree_totals(path, &sizes[i], &files);
		}
		int old = sync_backup_prune_count(sizes, sessions.count, SYNC_BACKUP_MAX_BYTES);
		for (int i = 0; i < old && !sync_cancel; i++) {
			snprintf(path, sizeof(path), BACKUP_ROOT "/%s", sessions.items[i]);
			FileOps_removeTree(path);
		}
	}
	free(sizes);
	sync_names_free(&sessions);
	return newest;
}

void sync_backup_begin(void) {
	time_t now = time(NULL);
	struct tm local = {0};
	localtime_r(&now, &local);
	if (sync_backup_session_name(session, sizeof(session), prune() + 1, &local) < 0)
		session[0] = '\0';
}

const char* sync_backup_dir(const char* module, char* buf, size_t size) {
	int n = snprintf(buf, size, BACKUP_ROOT "/%s/%s", session, module);
	return session[0] && n >= 0 && (size_t)n < size ? buf : NULL;
}

// Whether the card holding the backup folder (or the nearest folder above it
// that exists) is nearly out of space.
static bool card_full(void) {
	char path[] = BACKUP_ROOT;
	uint64_t avail;
	while (!fs_avail_bytes(path, &avail)) {
		char* slash = strrchr(path, '/');
		if (!slash || slash == path)
			return false;
		*slash = '\0';
	}
	return avail < BACKUP_LOW_SPACE_BYTES;
}

typedef struct {
	FILE* list;
	int count;
	bool cut; // a line too long to hold the whole name
} ReplacedList;

// One line of the dry run: a file the push would replace goes to the list.
static void add_replaced(const char* line, void* ctx) {
	ReplacedList* r = ctx;
	char name[SYNC_LINE_MAX];
	if (strlen(line) >= SYNC_LINE_MAX - 1)
		r->cut = true;
	if (!sync_itemize_replaced(line, name, sizeof(name)))
		return;
	fprintf(r->list, "%s%c", name, '\0');
	r->count++;
}

int sync_backup_keep_peer(const char* module, const char* dir, const char* opts, const char* extra) {
	char args[2048];
	char to[MAX_PATH];
	ReplacedList r = {0};
	bool full = false;
	int ret = -1;
	int n = snprintf(args, sizeof(args), "%s %s", extra, SYNC_ITEMIZE_ARGS);
	if (!sync_backup_dir(module, to, sizeof(to)) || n < 0 || (size_t)n >= sizeof(args) || !(r.list = fopen(REPLACED_LIST_PATH, "w")))
		goto done;
	ret = run_rsync_copy_lines(true, module, dir, opts, args, add_replaced, &r);
	bool listed = !ferror(r.list) && !r.cut;
	if (fclose(r.list) != 0)
		listed = false;
	if (ret == 0 && (!listed || sync_cancel))
		ret = -1;
	if (ret == 0 && r.count) {
		mkdir_p(to);
		ret = run_rsync_copy(false, module, to, BACKUP_FETCH_OPTS, "");
		if (ret == 0 && sync_cancel)
			ret = -1;
		if (ret != 0) {
			// The push doesn't run, so these copies are of nothing replaced; left
			// here they would take the space the next try needs. Only this fetch
			// has written the folder: the pulls run in later phases. The session's
			// other module stays, its push did replace files. The space is
			// measured with the copies still there.
			full = card_full();
			FileOps_removeTree(to);
		}
	}

done:
	unlink(REPLACED_LIST_PATH);
	if (ret != 0 && !sync_cancel)
		log_add(full ? "ERROR: SD card is full" : "ERROR: Couldn't back up the replaced files");
	return ret;
}

int sync_backup_end(void) {
	if (!session[0])
		return 0;
	char path[MAX_PATH];
	long long bytes = 0;
	int files = 0;
	snprintf(path, sizeof(path), BACKUP_ROOT "/%s", session);
	bool read = tree_totals(path, &bytes, &files);
	if (files > 0) {
		char msg[LOG_LINE_LEN];
		// Two lines: together they are too wide for the Brick's screen.
		snprintf(msg, sizeof(msg), "  %d replaced file%s kept in", files, files == 1 ? "" : "s");
		log_add(msg);
		snprintf(msg, sizeof(msg), "  sync-backup/%s", session);
		log_add(msg);
	} else if (read) {
		FileOps_removeTree(path); // the empty folders of a fetch that failed
	}
	session[0] = '\0';
	// A cancel is waited for on the UI thread; the next session deletes them.
	if (!sync_cancel)
		prune();
	return files;
}
