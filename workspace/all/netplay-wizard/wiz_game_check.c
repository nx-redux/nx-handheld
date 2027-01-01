// wiz_game_check.c - see wiz_game_check.h.

#include "wiz_game_check.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define CHECK_PATH_MAX 1024
#define ZIP_NAME_MAX 256

static const char* extension(const char* path) {
	const char* slash = strrchr(path, '/');
	const char* dot = strrchr(slash ? slash : path, '.');
	return dot ? dot + 1 : "";
}

static bool one_of(const char* word, const char* const* list) {
	for (; *list; list++)
		if (strcasecmp(word, *list) == 0)
			return true;
	return false;
}

// Sheets and images of a disc: the file the player starts is not the whole game,
// or the same disc as a .chd has another value.
static bool is_disc_image(const char* ext) {
	static const char* const discs[] = {"cue", "iso", "img", "ccd", "mdf", "toc", "cbn",
										"m3u", "pbp", "gdi", "cdi", NULL};
	return one_of(ext, discs);
}

// CRC-32 of the file's first max bytes.
static bool file_crc(const char* path, size_t max, uint32_t* out) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	enum { CHUNK = 256 * 1024 };
	uint8_t* buf = malloc(CHUNK);
	uLong crc = crc32(0L, Z_NULL, 0);
	size_t left = max;
	bool ok = buf != NULL;
	while (ok && left > 0) {
		size_t got = fread(buf, 1, left < CHUNK ? left : CHUNK, f);
		if (got == 0)
			break;
		crc = crc32(crc, buf, (uInt)got);
		left -= got;
	}
	ok = ok && !ferror(f) && left < max; // an empty file has no value
	free(buf);
	fclose(f);
	*out = (uint32_t)crc;
	return ok;
}

static long file_size(const char* path) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return -1;
	long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
	fclose(f);
	return size;
}

//////////////////////////////////
// Zip directory
//////////////////////////////////
//
// The directory at the end of a zip holds every file's CRC-32, so nothing has
// to be unpacked.

typedef struct {
	char name[ZIP_NAME_MAX];
	uint32_t crc;
	uint32_t size;
} ZipEntry;

typedef void (*ZipEntryFn)(const ZipEntry* entry, void* ctx);

static uint32_t le16(const uint8_t* p) {
	return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t* p) {
	return le16(p) | le16(p + 2) << 16;
}

// Calls fn for every file (no folders). False when it is not a plain zip.
static bool zip_each(const char* path, ZipEntryFn fn, void* ctx) {
	enum { END_LEN = 22,
		   ENTRY_LEN = 46,
		   TAIL_MAX = END_LEN + 0xFFFF,
		   DIR_MAX = 16 * 1024 * 1024 };
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;

	bool ok = false;
	uint8_t* tail = NULL;
	uint8_t* dir = NULL;
	long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
	if (size < END_LEN)
		goto done;

	size_t tail_len = size < TAIL_MAX ? (size_t)size : TAIL_MAX;
	tail = malloc(tail_len);
	if (!tail || fseek(f, size - (long)tail_len, SEEK_SET) != 0 || fread(tail, 1, tail_len, f) != tail_len)
		goto done;
	// the end record sits before a comment of up to 64 KB
	const uint8_t* end = NULL;
	for (size_t i = tail_len - END_LEN + 1; i-- > 0;) {
		if (memcmp(tail + i, "PK\5\6", 4) == 0) {
			end = tail + i;
			break;
		}
	}
	if (!end)
		goto done;

	uint32_t dir_len = le32(end + 12);
	uint32_t dir_at = le32(end + 16);
	if (dir_len > DIR_MAX || dir_at > (uint32_t)size || dir_len > (uint32_t)size - dir_at)
		goto done; // also a Zip64, whose fields here are all ones
	dir = malloc(dir_len ? dir_len : 1);
	if (!dir || fseek(f, (long)dir_at, SEEK_SET) != 0 || fread(dir, 1, dir_len, f) != dir_len)
		goto done;

	ok = true;
	for (size_t at = 0; at + ENTRY_LEN <= dir_len;) {
		const uint8_t* e = dir + at;
		if (memcmp(e, "PK\1\2", 4) != 0) {
			ok = false;
			break;
		}
		size_t name_len = le16(e + 28);
		size_t entry_len = ENTRY_LEN + name_len + le16(e + 30) + le16(e + 32);
		if (entry_len > dir_len - at) {
			ok = false;
			break;
		}
		ZipEntry entry = {.crc = le32(e + 16), .size = le32(e + 24)};
		const char* name = (const char*)e + ENTRY_LEN;
		bool folder = name_len > 0 && name[name_len - 1] == '/';
		if (name_len >= sizeof(entry.name)) { // only the end matters: the extension
			name += name_len - (sizeof(entry.name) - 1);
			name_len = sizeof(entry.name) - 1;
		}
		memcpy(entry.name, name, name_len);
		if (!folder)
			fn(&entry, ctx);
		at += entry_len;
	}

done:
	free(tail);
	free(dir);
	fclose(f);
	return ok;
}

// The first of the largest files, macOS's "._" companions left out.
static void take_largest(const ZipEntry* entry, void* ctx) {
	ZipEntry* best = ctx;
	const char* slash = strrchr(entry->name, '/');
	if (strncmp(slash ? slash + 1 : entry->name, "._", 2) == 0)
		return;
	if (entry->size > best->size)
		*best = *entry;
}

static bool zip_largest(const char* path, ZipEntry* out) {
	memset(out, 0, sizeof(*out));
	return zip_each(path, take_largest, out) && out->size > 0;
}

//////////////////////////////////
// Game file
//////////////////////////////////

static bool chd_check(const char* path, char* out, size_t out_size) {
	uint8_t h[124]; // a version 5 header
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	bool ok = fread(h, 1, sizeof(h), f) == sizeof(h);
	fclose(f);
	if (!ok || memcmp(h, "MComprHD", 8) != 0 || h[12] || h[13] || h[14] || h[15] != 5)
		return false;
	const uint8_t* raw_sha1 = h + 64;
	static const uint8_t none[20];
	if (memcmp(raw_sha1, none, sizeof(none)) == 0)
		return false; // an uncompressed .chd carries no sum
	snprintf(out, out_size, "%02x%02x", raw_sha1[0], raw_sha1[1]);
	return true;
}

bool WizCheck_rom(const char* core, const char* rom_path, char* out, size_t out_size) {
	// The link cable cores play two different games by design. An arcade set's
	// file name is its version, and its zip differs between complete sets.
	static const char* const no_value[] = {"gambatte", "gpsp", "mgba", "fbneo", NULL};

	if (!out || out_size < WIZ_ROM_CHECK_SIZE)
		return false;
	out[0] = '\0';
	if (!core || !rom_path || one_of(core, no_value))
		return false;

	const char* ext = extension(rom_path);
	if (strcasecmp(ext, "chd") == 0)
		return chd_check(rom_path, out, out_size);
	if (strcmp(core, "flycast") == 0 || is_disc_image(ext) || strcasecmp(ext, "7z") == 0)
		return false;

	uint32_t crc;
	if (strcasecmp(ext, "zip") == 0) {
		ZipEntry rom;
		if (!zip_largest(rom_path, &rom) || rom.size > WIZ_CHECK_ROM_MAX)
			return false;
		const char* inner = extension(rom.name);
		if (is_disc_image(inner) || strcasecmp(inner, "chd") == 0)
			return false;
		crc = rom.crc;
	} else {
		long size = file_size(rom_path);
		if (size <= 0 || size > (long)WIZ_CHECK_ROM_MAX || !file_crc(rom_path, (size_t)size, &crc))
			return false;
	}
	snprintf(out, out_size, "%04x", (unsigned)(crc & 0xFFFF));
	return true;
}

//////////////////////////////////
// BIOS
//////////////////////////////////

// The file picodrive's find_bios takes for one region, or the only one Genesis Plus GX knows.
static bool sega_cd_bios_crc(bool picodrive, const char* const* names, const char* bios_dir, uint32_t* crc) {
	char path[CHECK_PATH_MAX];
	for (; *names; names++) {
		if (!picodrive && names[1])
			continue; // bios_CD_* is the last name of each list
		snprintf(path, sizeof(path), "%s/%s.bin", bios_dir, *names);
		if (file_crc(path, WIZ_CHECK_ROM_MAX, crc))
			return true;
		snprintf(path, sizeof(path), "%s/%s.zip", bios_dir, *names);
		ZipEntry bios;
		if (picodrive && zip_largest(path, &bios)) {
			*crc = bios.crc;
			return true;
		}
	}
	return false;
}

static bool sega_cd_check(bool picodrive, const char* bios_dir, char* out, size_t out_size) {
	static const char* const us[] = {"us_scd2_9306", "SegaCDBIOS9303", "us_scd1_9210", "bios_CD_U", NULL};
	static const char* const eu[] = {"eu_mcd2_9306", "eu_mcd2_9303", "eu_mcd1_9210", "bios_CD_E", NULL};
	static const char* const jp[] = {"jp_mcd2_921222", "jp_mcd1_9112", "jp_mcd1_9111", "bios_CD_J", NULL};
	static const char* const* const regions[] = {us, eu, jp};

	char pairs[3][3];
	bool any = false;
	for (int i = 0; i < 3; i++) {
		uint32_t crc;
		if (sega_cd_bios_crc(picodrive, regions[i], bios_dir, &crc)) {
			snprintf(pairs[i], sizeof(pairs[i]), "%02x", (unsigned)(crc & 0xFF));
			any = true;
		} else {
			strcpy(pairs[i], "--");
		}
	}
	if (any)
		snprintf(out, out_size, "%s%s%s", pairs[0], pairs[1], pairs[2]);
	return any;
}

// Neo Geo sets name their files "<number>-<letter><...>.<same letter><digit>":
// 201-p1.p1, 268-c1c.c1.
static void find_neogeo_name(const ZipEntry* entry, void* ctx) {
	bool* found = ctx;
	const char* dash = strchr(entry->name, '-');
	const char* dot = strrchr(entry->name, '.');
	if (dash && dot && dash < dot && dash[1] && strchr("pscmvPSCMV", dash[1]) &&
		(dash[1] | 0x20) == (dot[1] | 0x20) && dot[2] >= '0' && dot[2] <= '9')
		*found = true;
}

static void add_crc(const ZipEntry* entry, void* ctx) {
	*(uint32_t*)ctx += entry->crc;
}

static bool neogeo_check(const char* rom_path, const char* bios_dir, uint32_t* sum) {
	bool neogeo = false;
	if (strcasecmp(extension(rom_path), "zip") != 0 || !zip_each(rom_path, find_neogeo_name, &neogeo) || !neogeo)
		return false;

	// in the order FBNeo looks: beside the game, then the BIOS folder
	const char* slash = strrchr(rom_path, '/');
	char path[CHECK_PATH_MAX];
	for (int i = 0; i < 3; i++) {
		if (i == 0)
			snprintf(path, sizeof(path), "%.*s/neogeo.zip", slash ? (int)(slash - rom_path) : 1, slash ? rom_path : ".");
		else
			snprintf(path, sizeof(path), "%s/%sneogeo.zip", bios_dir, i == 1 ? "fbneo/" : "");
		*sum = 0;
		if (zip_each(path, add_crc, sum))
			return true;
	}
	return false;
}

bool WizCheck_bios(const char* core, const char* rom_path, const char* bios_dir, char* out, size_t out_size) {
	if (!out || out_size < WIZ_BIOS_CHECK_SIZE)
		return false;
	out[0] = '\0';
	if (!core || !rom_path || !bios_dir)
		return false;

	const char* ext = extension(rom_path);
	bool picodrive = strcmp(core, "picodrive") == 0;
	if (picodrive || strcmp(core, "genesis_plus_gx") == 0)
		return (is_disc_image(ext) || strcasecmp(ext, "chd") == 0) && sega_cd_check(picodrive, bios_dir, out, out_size);

	uint32_t crc;
	if (strcmp(core, "fceumm") == 0) {
		char path[CHECK_PATH_MAX];
		ZipEntry disk;
		if (strcasecmp(ext, "zip") == 0 && zip_largest(rom_path, &disk))
			ext = extension(disk.name);
		snprintf(path, sizeof(path), "%s/disksys.rom", bios_dir);
		if (strcasecmp(ext, "fds") != 0 || !file_crc(path, 8192, &crc)) // the core reads 8 KB
			return false;
	} else if (strcmp(core, "fbneo") != 0 || !neogeo_check(rom_path, bios_dir, &crc)) {
		return false;
	}
	snprintf(out, out_size, "%06x", (unsigned)(crc & 0xFFFFFF));
	return true;
}
