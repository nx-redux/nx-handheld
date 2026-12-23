#include "file_ops.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

#define FILEOPS_MAX_DEPTH 64

static bool split_path(const char* path, char* dir_out, size_t dir_sz,
					   char* base_out, size_t base_sz) {
	const char* slash = strrchr(path, '/');
	if (slash) {
		size_t dlen = (size_t)(slash - path);
		if (dlen >= dir_sz)
			return false;
		memcpy(dir_out, path, dlen);
		dir_out[dlen] = '\0';
		int n = snprintf(base_out, base_sz, "%s", slash + 1);
		if (n < 0 || (size_t)n >= base_sz)
			return false;
	} else {
		dir_out[0] = '\0';
		int n = snprintf(base_out, base_sz, "%s", path);
		if (n < 0 || (size_t)n >= base_sz)
			return false;
	}
	return true;
}

static const char* find_ext(const char* basename) {
	const char* dot = strrchr(basename, '.');
	if (!dot || dot == basename)
		return "";
	return dot + 1;
}

static bool do_rename(const char* path, const char* new_name, const char* ext,
					  char* out_path, size_t out_sz) {
	if (!path || !new_name || !out_path || out_sz == 0)
		return false;
	if (new_name[0] == '\0')
		return false;
	if (strchr(new_name, '/'))
		return false;

	char dir[PATH_MAX], base[PATH_MAX];
	if (!split_path(path, dir, sizeof(dir), base, sizeof(base)))
		return false;

	char new_path[PATH_MAX];
	int n = ext[0] ? snprintf(new_path, sizeof(new_path), "%s%s%s.%s",
							  dir, dir[0] ? "/" : "", new_name, ext)
				   : snprintf(new_path, sizeof(new_path), "%s%s%s",
							  dir, dir[0] ? "/" : "", new_name);
	if (n < 0 || (size_t)n >= sizeof(new_path))
		return false;

	if (access(new_path, F_OK) == 0) {
		int on = snprintf(out_path, out_sz, "%s", new_path);
		if (on < 0 || (size_t)on >= out_sz)
			out_path[0] = '\0';
		return false;
	}

	// Validate out_path capacity before mutating the filesystem so we never
	// report failure for a rename that already happened.
	int on = snprintf(out_path, out_sz, "%s", new_path);
	if (on < 0 || (size_t)on >= out_sz) {
		out_path[0] = '\0';
		return false;
	}

	if (rename(path, new_path) != 0) {
		out_path[0] = '\0';
		return false;
	}
	return true;
}

bool FileOps_renameFileKeepExt(const char* path, const char* new_base,
							   char* out_path, size_t out_sz) {
	if (!path)
		return false;

	char dir[PATH_MAX], base[PATH_MAX];
	if (!split_path(path, dir, sizeof(dir), base, sizeof(base)))
		return false;
	const char* ext = find_ext(base);

	char stripped[PATH_MAX];
	if (new_base) {
		int n = snprintf(stripped, sizeof(stripped), "%s", new_base);
		if (n < 0 || (size_t)n >= sizeof(stripped))
			stripped[0] = '\0';
		size_t nl = strlen(stripped), el = strlen(ext);
		if (el > 0 && nl > el + 1 && stripped[nl - el - 1] == '.' &&
			strcasecmp(stripped + nl - el, ext) == 0) {
			stripped[nl - el - 1] = '\0';
		}
	} else {
		stripped[0] = '\0';
	}

	return do_rename(path, stripped, ext, out_path, out_sz);
}

bool FileOps_renameDir(const char* path, const char* new_name,
					   char* out_path, size_t out_sz) {
	if (!path)
		return false;
	return do_rename(path, new_name ? new_name : "", "", out_path, out_sz);
}

bool FileOps_deleteFile(const char* path) {
	if (!path)
		return false;
	return unlink(path) == 0;
}

static bool delete_tree_rec(const char* path, bool allow_missing, int depth) {
	if (depth > FILEOPS_MAX_DEPTH)
		return false;
	struct stat st;
	if (lstat(path, &st) != 0)
		return allow_missing && errno == ENOENT;
	if (!S_ISDIR(st.st_mode))
		return unlink(path) == 0 || (allow_missing && errno == ENOENT);

	DIR* d = opendir(path);
	if (!d)
		return allow_missing && errno == ENOENT;
	bool ok = true;
	struct dirent* ent;
	while ((ent = readdir(d)) != NULL) {
		if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
			continue;
		char child[PATH_MAX];
		int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
		if (n < 0 || (size_t)n >= sizeof(child)) {
			ok = false;
			continue;
		}
		if (!delete_tree_rec(child, allow_missing, depth + 1))
			ok = false;
	}
	closedir(d);
	if (rmdir(path) != 0 && !(allow_missing && errno == ENOENT))
		ok = false;
	return ok;
}

bool FileOps_deleteTree(const char* path) {
	if (!path || !path[0])
		return false;
	return delete_tree_rec(path, false, 0);
}

bool FileOps_removeTree(const char* path) {
	if (!path || !path[0])
		return false;
	return delete_tree_rec(path, true, 0);
}
