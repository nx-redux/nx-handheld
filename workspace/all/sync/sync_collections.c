// Device Sync's collections phase: pull the peer's Collections/*.txt, merge each
// both ways, push the changed ones back.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "defines.h"
#include "sync_internal.h"

// mkdtemp() templates: the peer's collections in, the peer's merged ones out.
#define COLLECTIONS_TMP_TEMPLATE "/tmp/sync-collections-XXXXXX"

// Empties and removes a collections temp folder (it only ever holds files).
static void remove_temp_dir(const char* dir) {
	DIR* d = opendir(dir);
	if (d) {
		struct dirent* e;
		while ((e = readdir(d)) != NULL) {
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
				continue;
			char path[MAX_PATH * 2];
			snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
			if (unlink(path) != 0)
				rmdir(path);
		}
		closedir(d);
	}
	rmdir(dir);
}

// The collection files in dir (sync_is_collection_name, regular files). A
// file gone since readdir is skipped; any other failure (the folder can't be
// read, a stat error, out of memory) is false: a collection that only looks
// absent here could otherwise be replaced by the peer's copy.
static bool collection_files(const char* dir, SyncNames* out) {
	DIR* d = opendir(dir);
	if (!d)
		return false;
	bool ok = true;
	struct dirent* e;
	while (ok) {
		errno = 0;
		if (!(e = readdir(d))) {
			if (errno != 0)
				ok = false; // a read error is not the end of the folder
			break;
		}
		if (!sync_is_collection_name(e->d_name))
			continue;
		char path[MAX_PATH * 2];
		struct stat st;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		if (stat(path, &st) != 0)
			ok = errno == ENOENT;
		else if (S_ISREG(st.st_mode))
			ok = sync_names_add(out, e->d_name);
	}
	closedir(d);
	return ok;
}

// The entry of Collections/ named name in any case (FAT and exFAT match names
// that way, so it is the file a write under name would replace): 1 with its
// name in found, 0 when there's none, -1 when the folder can't be read.
static int find_local_ci(const char* name, char* found, size_t size) {
	DIR* d = opendir(COLLECTIONS_PATH);
	if (!d)
		return -1;
	int ret = 0;
	struct dirent* e;
	for (;;) {
		errno = 0;
		if (!(e = readdir(d))) {
			if (errno != 0)
				ret = -1; // a read error is not the end of the folder
			break;
		}
		if (!strcasecmp(e->d_name, name)) {
			snprintf(found, size, "%s", e->d_name);
			ret = 1;
			break;
		}
	}
	closedir(d);
	return ret;
}

enum CollectionRead {
	COLL_READ_OK,
	COLL_READ_ABSENT, // no such file (gone since the listing)
	COLL_READ_NUL,	  // holds a NUL byte (sync_text_is_lines)
	COLL_READ_BIG,	  // over SYNC_COLLECTION_MAX_BYTES
	COLL_READ_FAIL,
};

// dir/name's lines (sync_text_lines).
static enum CollectionRead read_collection(const char* dir, const char* name, SyncNames* out) {
	char path[MAX_PATH * 2];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE* fp = fopen(path, "rb");
	if (!fp)
		return errno == ENOENT ? COLL_READ_ABSENT : COLL_READ_FAIL;
	char* buf = NULL;
	size_t len = 0;
	int r = sync_read_capped(fp, SYNC_COLLECTION_MAX_BYTES, &buf, &len);
	fclose(fp);
	enum CollectionRead ret = COLL_READ_OK;
	if (r != 0)
		ret = r == 1 ? COLL_READ_BIG : COLL_READ_FAIL;
	if (ret == COLL_READ_OK && !sync_text_is_lines(buf, len))
		ret = COLL_READ_NUL;
	if (ret == COLL_READ_OK && !sync_text_lines(buf, len, out))
		ret = COLL_READ_FAIL;
	free(buf);
	return ret;
}

// Writes lines to dir/name, one per line, through a temp file in the same
// folder renamed over it: a cut write never leaves a truncated collection.
static bool write_collection(const char* dir, const char* name, const SyncNames* lines) {
	char path[MAX_PATH * 2];
	char tmp[MAX_PATH * 2 + 16];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	snprintf(tmp, sizeof(tmp), "%s/.%s.sync-tmp", dir, name);
	FILE* fp = fopen(tmp, "w");
	if (!fp)
		return false;
	bool ok = true;
	for (int i = 0; i < lines->count && ok; i++)
		ok = fputs(lines->items[i], fp) >= 0 && fputc('\n', fp) != EOF;
	if (fflush(fp) != 0 || fsync(fileno(fp)) != 0)
		ok = false;
	if (fclose(fp) != 0)
		ok = false;
	if (ok && rename(tmp, path) != 0)
		ok = false;
	if (!ok) {
		unlink(tmp);
		return false;
	}
	// The rename itself to the card too (best effort: not every file system
	// syncs a folder).
	int dfd = open(dir, O_RDONLY);
	if (dfd >= 0) {
		fsync(dfd);
		close(dfd);
	}
	return true;
}

// One collection both ways: local is its name here, peer its name in in_dir
// (either NULL when that side has none; the two may differ in case). This
// device's merge is written under the local name, the peer's is staged in
// out_dir under the peer's name. Nothing is ever replaced: before a copy here
// the folder is checked again for the name in any case, and a file found is
// merged instead. False fails the phase.
static bool merge_collection(const char* local, const char* peer, const char* in_dir, const char* out_dir,
							 int* touched, int* pushed) {
	SyncNames a = {0}, b = {0}, merged = {0};
	enum CollectionRead ra = COLL_READ_ABSENT, rb = COLL_READ_ABSENT;
	char found[MAX_PATH] = "";
	char msg[LOG_LINE_LEN];
	bool ok = false;
	if (peer && (rb = read_collection(in_dir, peer, &b)) == COLL_READ_ABSENT)
		peer = NULL;
	if (local && (ra = read_collection(COLLECTIONS_PATH, local, &a)) == COLL_READ_ABSENT)
		local = NULL; // gone since the listing
	if (!local && peer) {
		int f = find_local_ci(peer, found, sizeof(found));
		struct stat st;
		char path[MAX_PATH * 2];
		snprintf(path, sizeof(path), "%s/%s", COLLECTIONS_PATH, found);
		if (f < 0) {
			snprintf(msg, sizeof(msg), "ERROR: Couldn't list %s", COLLECTIONS_PATH);
			log_add(msg);
			goto done;
		} else if (f > 0 && (stat(path, &st) != 0 || !S_ISREG(st.st_mode))) {
			snprintf(msg, sizeof(msg), "  %s: skipped (not a file here)", found);
			log_add(msg);
			ok = true;
			goto done;
		} else if (f > 0 && (ra = read_collection(COLLECTIONS_PATH, found, &a)) != COLL_READ_ABSENT) {
			local = found;
		}
	}
	const char* shown = local ? local : peer;
	if (!shown) {
		ok = true;
		goto done;
	}
	if (ra == COLL_READ_FAIL || rb == COLL_READ_FAIL) {
		snprintf(msg, sizeof(msg), "ERROR: Couldn't read %s", shown);
		log_add(msg);
		goto done;
	}
	if (ra == COLL_READ_NUL || rb == COLL_READ_NUL) {
		snprintf(msg, sizeof(msg), "  %s: skipped (a NUL byte in it)", shown);
		log_add(msg);
		ok = true;
		goto done;
	}
	if (ra == COLL_READ_BIG || rb == COLL_READ_BIG) {
		snprintf(msg, sizeof(msg), "  %s: skipped (over 1 MB)", shown);
		log_add(msg);
		ok = true;
		goto done;
	}

	// This device's version: written only when it gains a line or is new.
	int added = sync_merge_lines(&a, &b, &merged);
	if (added < 0)
		goto done;
	bool here_changed = !local || added > 0;
	if (here_changed) {
		if (!write_collection(COLLECTIONS_PATH, local ? local : peer, &merged)) {
			snprintf(msg, sizeof(msg), "ERROR: Couldn't write %s", shown);
			log_add(msg);
			goto done;
		}
		if (local)
			snprintf(msg, sizeof(msg), "  %s: %d added here", shown, added);
		else
			snprintf(msg, sizeof(msg), "  %s: copied here", shown);
		log_add(msg);
	}
	sync_names_free(&merged);

	// The peer's version, pushed only when it gains a line or is new.
	added = sync_merge_lines(&b, &a, &merged);
	if (added < 0)
		goto done;
	bool there_changed = !peer || added > 0;
	if (there_changed) {
		if (!write_collection(out_dir, peer ? peer : local, &merged)) {
			snprintf(msg, sizeof(msg), "ERROR: Couldn't stage %s", shown);
			log_add(msg);
			goto done;
		}
		if (peer)
			snprintf(msg, sizeof(msg), "  %s: %d added there", peer, added);
		else
			snprintf(msg, sizeof(msg), "  %s: copied there", shown);
		log_add(msg);
		(*pushed)++;
	}
	if (here_changed || there_changed)
		(*touched)++;
	ok = true;

done:
	sync_names_free(&a);
	sync_names_free(&b);
	sync_names_free(&merged);
	return ok;
}

// The collections phase against a handheld peer: pull its Collections/*.txt
// into a temp folder, pair names case-insensitively, merge each collection
// both ways (merge_collection) and push the peer's changed ones from a second
// temp folder. Never deletes. Returns 0, rsync's exit code when a transfer
// fails (phase_unknown_module set against an older peer), or -1.
// *changed: collections that changed on either side; *scanned: all seen.
int sync_collections(int* changed, int* scanned) {
	char in_dir[] = COLLECTIONS_TMP_TEMPLATE;
	char out_dir[] = COLLECTIONS_TMP_TEMPLATE;
	bool have_in = mkdtemp(in_dir) != NULL;
	bool have_out = mkdtemp(out_dir) != NULL;
	SyncNames mine = {0}, theirs = {0};
	bool* paired = NULL;
	int touched = 0, pushed = 0, seen = 0;
	int ret = -1;
	*changed = 0;
	*scanned = 0;
	if (!have_in || !have_out) {
		log_add("ERROR: Couldn't make a temp folder");
		goto done;
	}

	ret = run_rsync_copy(false, "collections", in_dir, SYNC_COLLECTIONS_RSYNC_OPTS, SYNC_COLLECTIONS_PULL_ARGS);
	if (ret != 0 || sync_cancel)
		goto done;
	ret = -1;

	if (!collection_files(COLLECTIONS_PATH, &mine) || !collection_files(in_dir, &theirs)) {
		log_add("ERROR: Couldn't list the collections");
		goto done;
	}
	paired = calloc(theirs.count + 1, sizeof(*paired));
	if (!paired)
		goto done;
	// A name here pairs with the peer's in any case (FAT matches names so).
	for (int i = 0; i < mine.count; i++, seen++) {
		if (sync_cancel)
			goto done;
		int j = sync_names_find_ci(&theirs, mine.items[i]);
		if (j >= 0)
			paired[j] = true;
		if (!merge_collection(mine.items[i], j >= 0 ? theirs.items[j] : NULL, in_dir, out_dir, &touched, &pushed))
			goto done;
	}
	for (int j = 0; j < theirs.count; j++) {
		if (paired[j])
			continue;
		if (sync_cancel)
			goto done;
		if (!merge_collection(NULL, theirs.items[j], in_dir, out_dir, &touched, &pushed))
			goto done;
		seen++;
	}

	if (pushed) {
		ret = run_rsync_copy(true, "collections", out_dir, SYNC_COLLECTIONS_RSYNC_OPTS, "");
		if (ret != 0)
			goto done;
	}
	ret = 0;
	*changed = touched;
	*scanned = seen;

done:
	free(paired);
	sync_names_free(&mine);
	sync_names_free(&theirs);
	if (have_in)
		remove_temp_dir(in_dir);
	if (have_out)
		remove_temp_dir(out_dir);
	return ret;
}
