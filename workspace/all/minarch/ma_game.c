#include "ma_internal.h"
#include "utils.h"
#include "config.h"
#include "ma_game.h"
#include "ma_saves.h"
#include "ma_archive_cache.h"
#include "ma_menu.h"
#include "ra_integration.h"
#include <zip.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <libgen.h>
#include <sys/wait.h>
#include <SDL2/SDL_image.h>

void Game_open(char* path) {
	memset(&game, 0, sizeof(game));

	strcpy((char*)game.path, path);
	strcpy((char*)game.name, baseName(path));
	strcpy((char*)game.alt_name, game.name); // default it

	// if we have an archive
	const char* archive_ext = NULL;
	if (suffixMatch(".zip", game.path))
		archive_ext = "zip";
	else if (suffixMatch(".7z", game.path))
		archive_ext = "7z";

	if (archive_ext) {
		int supports_archive = 0;
		int i = 0;
		char* ext;
		char exts[128];
		char* extensions[32];
		strcpy(exts, core.extensions);
		while (i < 31 && (ext = strtok(i ? NULL : exts, "|"))) {
			extensions[i++] = ext;
			if (!strcmp(archive_ext, ext)) {
				supports_archive = 1;
				break;
			}
		}
		extensions[i] = NULL;

		// if the core doesn't support this archive type natively
		if (!supports_archive) {
			// extract the rom inside game.path into this archive's own folder
			// in /tmp/nextarch, setting game.tmp_path; the files are kept there
			// so a relaunch skips the unpacking
			char core_dirname[MAX_PATH];
			char tmp_dirname[MAX_PATH];
			snprintf(core_dirname, sizeof(core_dirname), "/tmp/nextarch/%s", core.tag);
			mkdir("/tmp/nextarch", 0777);
			mkdir(core_dirname, 0777);
			if (ArchiveCache_dir(tmp_dirname, sizeof(tmp_dirname), core_dirname, game.path) != 0) {
				LOG_error("can't stat archive `%s'\n", game.path);
				return;
			}
			mkdir(tmp_dirname, 0777);
			// /tmp is RAM: drop every other game's unpacked rom first
			int evicted = ArchiveCache_evictOthers("/tmp/nextarch", tmp_dirname);
			if (evicted)
				LOG_info("Removed %i old unpacked rom folder(s) from /tmp/nextarch\n", evicted);

			int extracted;
			if (!strcmp("zip", archive_ext)) {
				// reuses an already extracted file of the right size
				extracted = extract_zip(tmp_dirname, extensions);
			} else if (ArchiveCache_find(tmp_dirname, extensions, game.tmp_path, sizeof(game.tmp_path))) {
				printf("Reusing extracted rom: %s\n", game.tmp_path);
				extracted = 1;
			} else {
				extracted = extract_7z(tmp_dirname, extensions);
			}
			if (!extracted) {
				rmdir(tmp_dirname); // a refused or failed unpack leaves nothing behind
				return;
			}
			// Update the game name to the extracted file name instead of the archive name
			if (CFG_getUseExtractedFileName())
				strcpy((char*)game.alt_name, strrchr(game.tmp_path, '/') + 1);
		}
	}

	// some cores handle opening files themselves, eg. pcsx_rearmed
	// if the frontend tries to load a 500MB file itself bad things happen
	if (!core.need_fullpath) {
		path = game.tmp_path[0] == '\0' ? game.path : game.tmp_path;

		FILE* file = fopen(path, "r");
		if (file == NULL) {
			LOG_error("Error opening game: %s\n\t%s\n", path, strerror(errno));
			return;
		}

		fseek(file, 0, SEEK_END);
		long file_size = ftell(file);
		if (file_size < 0) {
			LOG_error("Couldn't get size of file: %s\n", path);
			fclose(file);
			return;
		}
		game.size = file_size;

		rewind(file);
		game.data = malloc(game.size);
		if (game.data == NULL) {
			LOG_error("Couldn't allocate memory for file: %s\n", path);
			fclose(file);
			return;
		}

		if (fread(game.data, sizeof(uint8_t), game.size, file) != game.size) {
			LOG_error("Error reading game data: %s\n", path);
			free(game.data);
			game.data = NULL;
			fclose(file);
			return;
		}

		fclose(file);
	}

	char m3u_path[MAX_PATH];
	if (M3U_findForRom(game.path, m3u_path, sizeof(m3u_path))) {
		strcpy(game.m3u_path, m3u_path);
		strcpy((char*)game.name, strrchr(m3u_path, '/') + 1);
		strcpy((char*)game.alt_name, game.name); // default it
	}

	game.is_open = 1;
}
void Game_close(void) {
	RA_forgetGameData(); // a deferred RA load borrows game.data
	if (game.data)
		free(game.data);
	// why delete tempfile? keep it for next time when loading the game its much faster from /tmp ram folder
	// if (game.tmp_path[0]) remove(game.tmp_path);
	game.is_open = 0;
	VIB_setStrength(0); // just in case
}

struct retro_disk_control_ext_callback disk_control_ext;
int Game_changeDisc(char* path) {
	// only populated when the core registered a disk-control interface; a stray
	// folder-named .m3u next to a non-disc core's roms can get us here without one
	if (!disk_control_ext.replace_image_index) {
		LOG_warn("Game_changeDisc: core has no disk control interface\n");
		return 0;
	}
	if (exactMatch(game.path, path))
		return 1; // requested disc is already loaded
	if (!exists(path))
		return 0;

	struct Game current = game; // its names and paths only: data is freed by Game_close
	Game_close();
	Game_open(path);
	if (!game.is_open) {
		LOG_error("Game_changeDisc: could not open %s\n", path);
		Game_open(current.path); // the core still runs this disc
		if (!game.is_open) {
			// saves, states, resume at quit and a reload must keep this game's names and paths
			game = current;
			game.data = NULL;
			game.size = 0;
			game.is_open = 0;
		}
		return 0;
	}

	struct retro_game_info game_info = {};
	game_info.path = game.tmp_path[0] ? game.tmp_path : game.path;
	game_info.data = game.data;
	game_info.size = game.size;

	disk_control_ext.replace_image_index(0, &game_info);
	putFile(CHANGE_DISC_PATH, path); // NextUI still needs to know this to update recents.txt

	// The snapshot belongs to the disc that was just ejected.
	State_invalidateUndo();
	return 1;
}

// /tmp is RAM: refuse to unpack a rom that would leave too little of it free
// (filling it starves the core, and the rom is read into RAM again on load).
// Returns 1 if `needed` bytes fit in dir, else logs, tells the user, returns 0.
static int has_room_for(const char* dir, unsigned long long needed) {
	unsigned long long available = ArchiveCache_available(dir);
	if (ArchiveCache_fits(available, needed))
		return 1;
	LOG_error("not enough room in /tmp to unpack `%s': needs %llu MB, %llu MB free\n",
			  game.path, needed >> 20, available >> 20);
	char detail[128];
	snprintf(detail, sizeof(detail), "Unpacking needs %llu MB of memory, %llu MB is free.",
			 (needed + ARCHIVE_CACHE_RESERVE) >> 20, available >> 20);
	Menu_notice("Game too big to unzip", detail, 3000);
	return 0;
}

// Unpacked size of every entry of the 7z archive at game.path, read from a
// `7zzs l -slt` listing; -1 if it can't be listed.
static long long sevenzip_unpacked_size(const char* sevenzip_bin) {
	int fds[2];
	if (pipe(fds) != 0)
		return -1;
	char* argv[] = {(char*)sevenzip_bin, "l", "-slt", (char*)game.path, NULL};
	pid_t pid = fork();
	if (pid == 0) {
		dup2(fds[1], STDOUT_FILENO);
		close(fds[0]);
		close(fds[1]);
		execv(argv[0], argv);
		_exit(127);
	}
	close(fds[1]);
	if (pid < 0) {
		close(fds[0]);
		return -1;
	}
	long long total = -1;
	FILE* f = fdopen(fds[0], "r");
	if (f) {
		total = ArchiveCache_sum7zListing(f);
		fclose(f);
	} else {
		close(fds[0]);
	}
	int status = 0;
	waitpid(pid, &status, 0);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
		return -1;
	return total;
}

int extract_zip(const char* tmp_dirname, char** extensions) {
	// only runs on the main thread at game load; a big buffer keeps the
	// read/write syscall count sane for multi-MB roms
	static char buf[65536];
	struct zip* za;
	int ze;
	int result = 0;
	if ((za = zip_open(game.path, 0, &ze)) == NULL) {
		zip_error_t error;
		zip_error_init_with_code(&error, ze);
		LOG_error("can't open zip archive `%s': %s\n", game.path, zip_error_strerror(&error));
		return 0;
	}

	int i, len;
	int fd;
	struct zip_file* zf;
	struct zip_stat sb;
	long long sum;
	for (i = 0; i < zip_get_num_entries(za, 0); i++) {
		if (zip_stat_index(za, i, 0, &sb) == 0) {
			// POSIX basename() may modify its argument, so never hand it
			// libzip's internal entry-name buffer directly
			char entry_name[MAX_PATH];
			snprintf(entry_name, sizeof(entry_name), "%s", sb.name);
			len = strlen(sb.name);
			if (len > 0 && sb.name[len - 1] == '/') {
				snprintf(game.tmp_path, sizeof(game.tmp_path), "%s/%s", tmp_dirname, basename(entry_name));
			} else {
				if (!ArchiveCache_hasExtension(sb.name, extensions))
					continue;

				const char* base = basename(entry_name);
				if (prefixMatch("._", base))
					continue; // macOS metadata (__MACOSX/._name.ext) carries the rom's extension
				snprintf(game.tmp_path, sizeof(game.tmp_path), "%s/%s", tmp_dirname, base);

				// Check if file already exists and has the correct size
				struct stat st;
				if (stat(game.tmp_path, &st) == 0 && st.st_size == sb.size) {
					// File already exists with correct size, skip extraction
					result = 1;
					goto done;
				}

				if (!has_room_for(tmp_dirname, (unsigned long long)sb.size))
					goto done;

				zf = zip_fopen_index(za, i, 0);
				if (!zf) {
					LOG_error("zip_fopen_index failed\n");
					goto done;
				}

				// Try to create file exclusively first to avoid race condition
				fd = open(game.tmp_path, O_RDWR | O_CREAT | O_EXCL, 0644);
				if (fd < 0) {
					if (errno == EEXIST) {
						// File was created by another process, verify it's complete
						zip_fclose(zf);
						if (stat(game.tmp_path, &st) == 0 && st.st_size == sb.size) {
							result = 1;
							goto done;
						}
						// File exists but wrong size, try to truncate and rewrite
						fd = open(game.tmp_path, O_RDWR | O_TRUNC, 0644);
						if (fd < 0) {
							LOG_error("open failed after EEXIST: %s\n", strerror(errno));
							goto done;
						}
						zf = zip_fopen_index(za, i, 0);
						if (!zf) {
							LOG_error("zip_fopen_index failed on retry\n");
							close(fd);
							goto done;
						}
					} else {
						LOG_error("open failed: %s\n", strerror(errno));
						zip_fclose(zf);
						goto done;
					}
				}

				sum = 0;
				while (sum != sb.size) {
					zip_int64_t n = zip_fread(zf, buf, sizeof(buf));
					if (n < 0) {
						LOG_error("zip_fread failed\n");
						close(fd);
						unlink(game.tmp_path);
						zip_fclose(zf);
						goto done;
					}
					if (n == 0) {
						// EOF before the header-declared size: corrupt archive
						LOG_error("zip entry truncated: %s\n", sb.name);
						close(fd);
						unlink(game.tmp_path);
						zip_fclose(zf);
						goto done;
					}
					if (write(fd, buf, n) != n) {
						LOG_error("write failed: %s\n", strerror(errno));
						close(fd);
						unlink(game.tmp_path);
						zip_fclose(zf);
						goto done;
					}
					sum += n;
				}
				close(fd);
				zip_fclose(zf);
				result = 1;
				goto done;
			}
		}
	}

done:
	if (zip_close(za) == -1) {
		LOG_error("can't close zip archive `%s'\n", game.path);
	}

	return result;
}

int extract_7z(const char* tmp_dirname, char** extensions) {
	static char sevenzip_bin[MAX_PATH];
	snprintf(sevenzip_bin, sizeof(sevenzip_bin), "%s/7zzs.aarch64", SHARED_BIN_PATH);

	// `7z e` unpacks every entry: all of them must fit. If the archive can't
	// be listed, its own size is the lower bound.
	long long needed = sevenzip_unpacked_size(sevenzip_bin);
	if (needed < 0) {
		struct stat st;
		needed = stat(game.path, &st) == 0 ? (long long)st.st_size : 0;
	}
	if (!has_room_for(tmp_dirname, (unsigned long long)needed))
		return 0;

	// extract into a private staging dir first, so only the rom itself lands
	// in the archive's cache folder and only once it is complete
	char staging[MAX_PATH];
	snprintf(staging, sizeof(staging), "%s/7zXXXXXX", tmp_dirname);
	if (!mkdtemp(staging)) {
		LOG_error("mkdtemp failed: %s\n", strerror(errno));
		return 0;
	}

	char out_arg[MAX_PATH + 3];
	snprintf(out_arg, sizeof(out_arg), "-o%s", staging);
	char* argv[] = {sevenzip_bin, "e", (char*)game.path, out_arg, "-y", NULL};

	int ok = 0;
	pid_t pid = fork();
	if (pid == 0) {
		freopen("/dev/null", "w", stdout);
		execv(argv[0], argv);
		_exit(127);
	}
	if (pid > 0) {
		int status = 0;
		waitpid(pid, &status, 0);
		ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	}
	if (!ok)
		LOG_error("can't extract 7z archive `%s'\n", game.path);

	// move the first file matching a core extension up into the shared cache
	// folder, then drop the staging leftovers
	int result = 0;
	DIR* dir = opendir(staging);
	if (dir) {
		struct dirent* entry;
		char src[MAX_PATH];
		while ((entry = readdir(dir))) {
			if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
				continue;
			snprintf(src, sizeof(src), "%s/%s", staging, entry->d_name);
			if (ok && !result && entry->d_name[0] != '.') {
				if (ArchiveCache_hasExtension(entry->d_name, extensions)) {
					snprintf(game.tmp_path, sizeof(game.tmp_path), "%s/%s", tmp_dirname, entry->d_name);
					if (rename(src, game.tmp_path) == 0) {
						result = 1;
						continue;
					}
					LOG_error("rename failed: %s\n", strerror(errno));
				}
			}
			unlink(src);
		}
		closedir(dir);
	}
	rmdir(staging);

	if (ok && !result)
		LOG_error("no file matching core extensions in `%s'\n", game.path);
	return result;
}
