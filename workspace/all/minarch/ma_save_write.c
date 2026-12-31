#include "ma_save_write.h"
#include "file_util.h"
#include "streams/file_stream.h"
#include "streams/rzip_stream.h"

#define CHUNK_SIZE (64 * 1024)

bool SaveWrite_verifyRzip(const char* path, const void* data, size_t size) {
	rzipstream_t* file = rzipstream_open(path, RETRO_VFS_FILE_ACCESS_READ);
	if (!file)
		return false;
	uint8_t* chunk = malloc(CHUNK_SIZE);
	// a file shorter than the rzip header opens as raw data
	bool ok = chunk && rzipstream_is_compressed(file);
	size_t done = 0;
	while (ok && done < size) {
		size_t want = size - done < CHUNK_SIZE ? size - done : CHUNK_SIZE;
		ok = rzipstream_read(file, chunk, want) == (int64_t)want &&
			 memcmp(chunk, (const uint8_t*)data + done, want) == 0;
		done += want;
	}
	ok = ok && rzipstream_read(file, chunk, 1) == 0; // nothing may follow
	free(chunk);
	rzipstream_close(file);
	return ok;
}

int SaveWrite_file(const char* path, const void* data, size_t size, int compressed) {
	if (!data)
		return 0;
	if (!compressed)
		return file_write_atomic(path, data, size) ? 1 : 0;

	char tmp[PATH_MAX + 8];
	int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if (n < 0 || (size_t)n >= sizeof(tmp))
		return 0;
	// rzipstream reports success even when its last buffer never reached a full
	// card, so only the file itself tells whether it is complete
	int ok = rzipstream_write_file(tmp, data, size) && SaveWrite_verifyRzip(tmp, data, size);
	if (ok) {
		// rzipstream closes without syncing; flush the data before the
		// rename makes it the live file
		int fd = open(tmp, O_RDONLY);
		ok = fd >= 0 && fsync(fd) == 0;
		if (fd >= 0)
			close(fd);
	}
	if (!ok || rename(tmp, path) != 0) {
		remove(tmp);
		return 0;
	}
	return 1;
}

int64_t SaveWrite_load(const char* path, void* data, size_t size, bool* damaged) {
	struct stat st;
	bool has_data = stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
	*damaged = false;

	// Always read through rzipstream, regardless of the save-format setting: it
	// detects the #RZIPv# magic and falls back to a raw read when absent, so it
	// handles both compressed and uncompressed .srm files. Both share the same
	// filename, so a reader picked from the *setting* would load a compressed
	// save as raw data, and SRAM_write() would then destroy the original. The
	// write side is setting-driven on purpose: the first save after a format
	// switch converts the file losslessly.
	rzipstream_t* file = rzipstream_open(path, RETRO_VFS_FILE_ACCESS_READ);
	if (!file) {
		*damaged = has_data; // a broken rzip header fails here
		return -1;
	}
	int64_t total = rzipstream_get_size(file);
	int64_t want = total >= 0 && (uint64_t)total < size ? total : (int64_t)size;
	int64_t got = rzipstream_read(file, data, size);
	rzipstream_close(file);
	*damaged = has_data && got < want;
	return got;
}

#define BACKUP_PATH_MAX 512 // what mkdir_parent_mode takes

// <root>/<tag>/<file name of path>, with its folder made
static bool backup_path(const char* path, const char* root, const char* tag, char* out, size_t size) {
	const char* slash = strrchr(path, '/');
	int n = snprintf(out, size, "%s/%s/%s", root, tag, slash ? slash + 1 : path);
	if (n < 0 || (size_t)n >= size || n >= BACKUP_PATH_MAX)
		return false;
	mkdir_parent_mode(out, 0777);
	return true;
}

bool SaveWrite_moveAside(const char* path, const char* root, const char* tag, char* moved, size_t size) {
	return access(path, F_OK) == 0 && backup_path(path, root, tag, moved, size) && rename(path, moved) == 0;
}

bool SaveWrite_keepCopy(const char* path, const char* root, const char* tag) {
	char copy[BACKUP_PATH_MAX];

	FILE* in = fopen(path, "rb");
	if (!in)
		return false;
	if (!backup_path(path, root, tag, copy, sizeof(copy))) {
		fclose(in);
		return false;
	}
	char tmp[sizeof(copy) + 8];
	FILE* out = file_atomic_open(copy, tmp, sizeof(tmp));
	bool ok = out != NULL;
	char buf[4096];
	size_t got;
	while (ok && (got = fread(buf, 1, sizeof(buf), in)) > 0)
		ok = fwrite(buf, 1, got, out) == got;
	ok = ok && !ferror(in);
	fclose(in);
	return file_atomic_finish(out, tmp, copy, ok);
}
