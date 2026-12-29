#include "cheatdb_data.h"
#include "archive_util.h"
#include "card_space.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// One folder per console, the one minarch reads for every core of it (MGBA
// reads GBA, SUPA reads SFC, PSX reads PS, GPGX reads MD/SMS/GG/SG1000/SEGACD).
// Super Game Boy keeps its own copy of the Game Boy set.
const CheatdbMap CHEATDB_MAP[] = {
	{"FC", "Nintendo - Nintendo Entertainment System"},
	{"FDS", "Nintendo - Family Computer Disk System"},
	{"GB", "Nintendo - Game Boy"},
	{"SGB", "Nintendo - Game Boy"},
	{"GBC", "Nintendo - Game Boy Color"},
	{"GBA", "Nintendo - Game Boy Advance"},
	{"SFC", "Nintendo - Super Nintendo Entertainment System"},
	{"VB", "Nintendo - Virtual Boy"},
	{"N64", "Nintendo - Nintendo 64"},
	{"NDS", "Nintendo - Nintendo DS"},
	{"SMS", "Sega - Master System - Mark III"},
	{"GG", "Sega - Game Gear"},
	{"MD", "Sega - Mega Drive - Genesis"},
	{"32X", "Sega - 32X"},
	{"SEGACD", "Sega - Mega-CD - Sega CD"},
	{"SG1000", "Sega - SG-1000"},
	{"DC", "Sega - Dreamcast"},
	{"PS", "Sony - PlayStation"},
	{"PSP", "Sony - PlayStation Portable"},
	{"PCE", "NEC - PC Engine - TurboGrafx 16"},
	{"A2600", "Atari - 2600"},
	{"A5200", "Atari - 5200"},
	{"A7800", "Atari - 7800"},
	{"LYNX", "Atari - Lynx"},
	{"COLECO", "Coleco - ColecoVision"},
	{"NGP", "SNK - Neo Geo Pocket"},
	{"NGPC", "SNK - Neo Geo Pocket Color"},
	{"WS", "Bandai - WonderSwan"},
	{"WSC", "Bandai - WonderSwan Color"},
	{"FBN", "FBNeo - Arcade Games"},
	// libretro's cheats.zip splits MSX into two folders; both go to Cheats/MSX
	{"MSX", "Microsoft - MSX"},
	{"MSX", "Microsoft - MSX2"},
	{"PRBOOM", "PrBoom"},
};
const int CHEATDB_MAP_COUNT = (int)(sizeof(CHEATDB_MAP) / sizeof(CHEATDB_MAP[0]));

static const char* env_or(const char* k, const char* fallback) {
	const char* v = getenv(k);
	return (v && v[0]) ? v : fallback;
}

void Cheatdb_initPaths(CheatdbPaths* p) {
	const char* sd = env_or("SDCARD_PATH", "/mnt/SDCARD");
	const char* cheats = getenv("CHEATS_PATH");
	if (cheats && cheats[0])
		snprintf(p->cheats_dir, sizeof(p->cheats_dir), "%s", cheats);
	else
		snprintf(p->cheats_dir, sizeof(p->cheats_dir), "%s/Cheats", sd);
	const char* su = getenv("SHARED_USERDATA_PATH");
	if (su && su[0])
		snprintf(p->state_dir, sizeof(p->state_dir), "%s/xtras", su);
	else
		snprintf(p->state_dir, sizeof(p->state_dir), "%s/.userdata/shared/xtras", sd);
	snprintf(p->manifest, sizeof(p->manifest), "%s/cheatdb.manifest", p->state_dir);
	snprintf(p->dbver, sizeof(p->dbver), "%s/cheatdb.db_lastmod", p->state_dir);
	snprintf(p->tmpdir, sizeof(p->tmpdir), "%s/.extras_tmp", sd);
	const char* testzip = getenv("CHEATDB_TEST_ZIP");
	if (testzip && testzip[0])
		snprintf(p->zip, sizeof(p->zip), "%s", testzip);
	else
		snprintf(p->zip, sizeof(p->zip), "%s/cheats.zip", p->tmpdir);
	snprintf(p->list, sizeof(p->list), "%s/cheats.list", p->tmpdir);
	char dflt[512];
	snprintf(dflt, sizeof(dflt), "%s/.system/shared/bin/7zzs.aarch64", sd);
	snprintf(p->unzip, sizeof(p->unzip), "%s", env_or("NX_EXTRAS_UNZIP", dflt));
	mkdir(p->state_dir, 0755);
}

bool Cheatdb_installed(const CheatdbPaths* p) {
	struct stat st;
	return stat(p->manifest, &st) == 0 && st.st_size > 0;
}

int Cheatdb_totalCount(const CheatdbPaths* p) {
	FILE* f = fopen(p->manifest, "r");
	if (!f)
		return 0;
	int n = 0, c;
	int prev = '\n';
	while ((c = fgetc(f)) != EOF) {
		if (c == '\n')
			n++;
		prev = c;
	}
	if (prev != '\n')
		n++; // last line without trailing newline
	fclose(f);
	return n;
}

// The listed files that are on the card. An install cut short leaves names in the manifest whose
// files were never written.
static uint64_t installed_files(const CheatdbPaths* p) {
	FILE* f = fopen(p->manifest, "r");
	if (!f)
		return 0;
	uint64_t n = 0;
	char line[2048];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		n += access(line, F_OK) == 0;
	}
	fclose(f);
	return n;
}

uint64_t Cheatdb_needBytes(const CheatdbPaths* p, uint64_t cluster_bytes) {
	uint64_t need = card_need_bytes(CHEATDB_DATA_MB, CHEATDB_ZIP_MB, CHEATDB_FILES, cluster_bytes);
	uint64_t freed = installed_files(p) * cluster_bytes; // at least one cluster each
	// the zip arrives while the old database is still there
	uint64_t zip_only = card_need_bytes(0, CHEATDB_ZIP_MB, 0, cluster_bytes);
	return need > freed + zip_only ? need - freed : zip_only;
}

bool Cheatdb_readDbVersion(const CheatdbPaths* p, char* out, size_t n) {
	FILE* f = fopen(p->dbver, "r");
	if (!f)
		return false;
	if (!fgets(out, (int)n, f)) {
		fclose(f);
		return false;
	}
	fclose(f);
	out[strcspn(out, "\r\n")] = '\0';
	return out[0] != '\0';
}

void Cheatdb_writeDbVersion(const CheatdbPaths* p, const char* lastmod) {
	mkdir(p->state_dir, 0755);
	FILE* f = fopen(p->dbver, "w");
	if (f) {
		fprintf(f, "%s\n", lastmod ? lastmod : "");
		fclose(f);
	}
}

// Extract a folder's *.cht FLAT into destdir via 7zzs (or unzip fallback), keeping files already there.
int Cheatdb_extractFolder(const CheatdbPaths* p, const char* folder, const char* destdir) {
	mkdir(destdir, 0755);
	char glob[512];
	snprintf(glob, sizeof(glob), "%s/*.cht", folder);
	return Archive_extractFlat(p->unzip, p->zip, destdir, glob, false, true) ? 0 : -1;
}

bool Cheatdb_listArchive(const CheatdbPaths* p) {
	mkdir(p->tmpdir, 0755);
	return Archive_writePathList(p->unzip, p->zip, p->list);
}

// Append the folder's *.cht basenames from the ARCHIVE INDEX to the manifest, without those on the card.
int Cheatdb_appendManifest(const CheatdbPaths* p, const char* folder, const char* destdir) {
	FILE* in = fopen(p->list, "r");
	if (!in)
		return -1;
	FILE* man = fopen(p->manifest, "a");
	if (!man) {
		fclose(in);
		return -1;
	}
	size_t folder_len = strlen(folder);
	bool ok = true;
	char line[1024];
	while (ok && fgets(line, sizeof(line), in)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (strncmp(line, folder, folder_len) != 0 || line[folder_len] != '/')
			continue;
		const char* name = line + folder_len + 1;
		size_t len = strlen(name);
		// Directly in the folder only, as Cheatdb_extractFolder extracts
		if (strchr(name, '/') || len < 4 || strcmp(name + len - 4, ".cht") != 0)
			continue;
		char path[2048];
		int n = snprintf(path, sizeof(path), "%s/%s", destdir, name);
		struct stat st;
		if (n < 0 || (size_t)n >= sizeof(path))
			ok = false;
		else if (lstat(path, &st) == 0) // the card ignores case, so this match does too
			continue;
		else if (errno == ENOENT || errno == ENOTDIR)
			ok = fprintf(man, "%s\n", path) > 0;
		else // can't tell whether it is there: listing it could remove the user's file later
			ok = false;
	}
	if (ferror(in))
		ok = false;
	fclose(in);
	if (fflush(man) != 0 || fsync(fileno(man)) != 0)
		ok = false;
	if (fclose(man) != 0)
		ok = false;
	return ok ? 0 : -1;
}

// A damaged manifest must never remove anything but a cheat file.
static bool is_cheat_file(const CheatdbPaths* p, const char* path) {
	size_t dir_len = strlen(p->cheats_dir);
	size_t len = strlen(path);
	return strncmp(path, p->cheats_dir, dir_len) == 0 && path[dir_len] == '/' &&
		   strchr(path + dir_len + 1, '/') && !strstr(path, "/../") &&
		   strcmp(path + len - 4, ".cht") == 0;
}

void Cheatdb_removeAll(const CheatdbPaths* p) {
	// First: if this is cut short, the update check offers the download again.
	remove(p->dbver);
	FILE* f = fopen(p->manifest, "r");
	if (f) {
		char line[600];
		// Collect unique parent dirs to prune afterwards (bounded, 64 tags),
		// line-sized so a long one is never cut down to some other directory.
		char dirs[64][sizeof(line)];
		int ndirs = 0;
		// A line longer than the buffer arrives in pieces: skip all of them,
		// so a tail piece is never removed as a path of its own.
		bool in_long_line = false;
		while (fgets(line, sizeof(line), f)) {
			bool whole = strchr(line, '\n') || feof(f);
			bool skip = in_long_line || !whole;
			in_long_line = !whole;
			line[strcspn(line, "\r\n")] = '\0';
			if (skip || !is_cheat_file(p, line))
				continue;
			remove(line);
			char d[sizeof(line)];
			snprintf(d, sizeof(d), "%s", line);
			char* slash = strrchr(d, '/');
			if (slash)
				*slash = '\0';
			int seen = 0;
			for (int i = 0; i < ndirs; i++)
				if (strcmp(dirs[i], d) == 0) {
					seen = 1;
					break;
				}
			if (!seen && ndirs < 64)
				snprintf(dirs[ndirs++], sizeof(dirs[0]), "%s", d);
		}
		fclose(f);
		for (int i = 0; i < ndirs; i++)
			rmdir(dirs[i]); // fails (kept) if non-empty
	}
	remove(p->manifest);
}

// wget TLS flags: verify against ca_bundle when given (--check-certificate=on
// is required: the vendored wget defaults to no checks, and --ca-certificate
// alone doesn't turn them on), else no verification. A path holding a quote
// can't be passed safely inside the single-quoted shell word, so it counts
// as no bundle.
static void wget_tls_flags(const char* ca_bundle, char* out, size_t n) {
	if (ca_bundle && *ca_bundle && !strchr(ca_bundle, '\''))
		snprintf(out, n, "--check-certificate=on --ca-certificate='%s'", ca_bundle);
	else
		snprintf(out, n, "--no-check-certificate");
}

// Probe remote Last-Modified via `wget -S --spider`. Returns length (0 = unknown).
int Cheatdb_remoteLastModified(const char* ca_bundle, char* out, size_t n) {
	out[0] = '\0';
	char tls[640];
	wget_tls_flags(ca_bundle, tls, sizeof(tls));
	char cmd[1536];
	snprintf(cmd, sizeof(cmd),
			 "wget -S --spider %s --timeout=30 --tries=1 '%s' 2>&1 "
			 "| sed -n 's/.*[Ll]ast-[Mm]odified: *//p' | head -1 | tr -d '\\r'",
			 tls, CHEATDB_URL);
	FILE* in = popen(cmd, "r");
	if (!in)
		return 0;
	if (fgets(out, (int)n, in))
		out[strcspn(out, "\r\n")] = '\0';
	pclose(in);
	return (int)strlen(out);
}
