#define _FILE_OFFSET_BITS 64
#include "ma_game_preset.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#ifdef HAS_CHDR
#include <libchdr/chd.h>
#include "chd_reader.h"
#endif

#define ISO_SECTOR_SIZE 2048u
#define ISO_PVD_SECTOR 16u
#define ISO_MAX_ROOT_BYTES (64u * 1024u)
#define CSO_MAX_COMP_BYTES (64u * 1024u)
#define PBP_MAX_SFO_BYTES (64u * 1024u)

static uint16_t rd_le16(const uint8_t* p) {
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_le32(const uint8_t* p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		   ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd_le64(const uint8_t* p) {
	return (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
}

bool GamePreset_normalizeId(const char* raw, char* out, size_t out_size) {
	if (!raw || !out || out_size < 2)
		return false;
	size_t n = 0;
	for (const unsigned char* p = (const unsigned char*)raw; *p; p++) {
		if (isalnum(*p)) {
			if (n + 1 >= out_size)
				return false;
			out[n++] = (char)toupper(*p);
		}
	}
	out[n] = '\0';
	return n > 0;
}

// --- ISO-9660 UMD_DATA.BIN reader via sector callback ---
typedef bool (*sector_read_fn)(void* ctx, uint32_t sector, uint8_t out[ISO_SECTOR_SIZE]);

static bool iso_name_matches_umd_data(const uint8_t* name, uint8_t len) {
	static const char target[] = "UMD_DATA.BIN";
	size_t tlen = sizeof(target) - 1;
	if (len < tlen)
		return false;
	for (size_t i = 0; i < tlen; i++) {
		if (toupper(name[i]) != target[i])
			return false;
	}
	return len == tlen || name[tlen] == ';';
}

static bool psp_read_umd_id(sector_read_fn read_sector, void* ctx, char* out_id, size_t out_size) {
	uint8_t sec[ISO_SECTOR_SIZE];
	if (!read_sector(ctx, ISO_PVD_SECTOR, sec))
		return false;
	if (sec[0] != 1 || memcmp(sec + 1, "CD001", 5) != 0)
		return false;

	// Root directory record starts at offset 156 of the Primary Volume Descriptor.
	uint32_t root_lba = rd_le32(sec + 158);
	uint32_t root_len = rd_le32(sec + 166);
	if (root_len == 0)
		return false;
	if (root_len > ISO_MAX_ROOT_BYTES)
		root_len = ISO_MAX_ROOT_BYTES;

	uint32_t num_secs = (root_len + ISO_SECTOR_SIZE - 1u) / ISO_SECTOR_SIZE;
	uint32_t umd_lba = 0;
	bool found = false;

	for (uint32_t s = 0; s < num_secs && !found; s++) {
		if (!read_sector(ctx, root_lba + s, sec))
			return false;
		size_t pos = 0;
		while (pos < ISO_SECTOR_SIZE) {
			uint8_t rec_len = sec[pos];
			if (rec_len == 0)
				break; // padding to end of sector
			if (rec_len < 34 || pos + rec_len > ISO_SECTOR_SIZE)
				break;
			uint8_t name_len = sec[pos + 32];
			if (33u + name_len <= rec_len && iso_name_matches_umd_data(sec + pos + 33, name_len)) {
				umd_lba = rd_le32(sec + pos + 2);
				found = true;
				break;
			}
			pos += rec_len;
		}
	}

	if (!found || umd_lba == 0)
		return false;
	if (!read_sector(ctx, umd_lba, sec))
		return false;

	// UMD_DATA.BIN starts with "<PRODUCT_ID>|<HASH>|..." e.g. "ULUS-10469|..."
	char raw[32];
	size_t n = 0;
	while (n + 1 < sizeof(raw) && n < ISO_SECTOR_SIZE) {
		unsigned char c = sec[n];
		if (c == '\0' || c == '|' || c == '\r' || c == '\n' || c == ' ')
			break;
		raw[n++] = (char)c;
	}
	raw[n] = '\0';
	return GamePreset_normalizeId(raw, out_id, out_size);
}

// --- Plain .iso sector reader ---
static bool iso_file_read_sector(void* ctx, uint32_t sector, uint8_t out[ISO_SECTOR_SIZE]) {
	FILE* fp = (FILE*)ctx;
	if (fseeko(fp, (off_t)sector * (off_t)ISO_SECTOR_SIZE, SEEK_SET) != 0)
		return false;
	return fread(out, 1, ISO_SECTOR_SIZE, fp) == ISO_SECTOR_SIZE;
}

// --- CISO (.cso) compressed sector reader ---
typedef struct {
	FILE* fp;
	uint32_t num_blocks;
	uint8_t version;
	uint8_t align;
} CsoReader;

static bool cso_open(FILE* fp, CsoReader* r) {
	uint8_t hdr[24];
	if (fseeko(fp, 0, SEEK_SET) != 0 || fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr))
		return false;
	if (memcmp(hdr, "CISO", 4) != 0)
		return false;
	uint64_t total_bytes = rd_le64(hdr + 8);
	uint32_t block_size = rd_le32(hdr + 16);
	uint8_t version = hdr[20];
	uint8_t align = hdr[21];
	if (block_size != ISO_SECTOR_SIZE || align >= 31 || version > 2)
		return false;
	uint64_t blocks = total_bytes / ISO_SECTOR_SIZE;
	if (blocks == 0 || blocks > 0x00FFFFFFULL)
		return false;
	r->fp = fp;
	r->num_blocks = (uint32_t)blocks;
	r->version = version;
	r->align = align;
	return true;
}

static bool cso_read_sector(void* ctx, uint32_t sector, uint8_t out[ISO_SECTOR_SIZE]) {
	CsoReader* r = (CsoReader*)ctx;
	if (sector >= r->num_blocks)
		return false;

	uint8_t idx_raw[8];
	off_t idx_off = (off_t)24 + (off_t)sector * 4;
	if (fseeko(r->fp, idx_off, SEEK_SET) != 0 || fread(idx_raw, 1, 8, r->fp) != 8)
		return false;

	uint32_t idx0 = rd_le32(idx_raw);
	uint32_t idx1 = rd_le32(idx_raw + 4);
	bool flag = (idx0 & 0x80000000u) != 0;
	uint64_t off = (uint64_t)(idx0 & 0x7FFFFFFFu) << r->align;
	uint64_t next_off = (uint64_t)(idx1 & 0x7FFFFFFFu) << r->align;
	if (next_off <= off)
		return false;
	uint64_t raw_len = next_off - off;

	// In CSO v1, bit 31 means uncompressed. In CSO v2, raw_len >= block_size
	// means uncompressed while bit 31 with raw_len < block_size means LZ4.
	bool plain = (r->version <= 1) ? flag : (raw_len >= ISO_SECTOR_SIZE);
	if (plain) {
		if (fseeko(r->fp, (off_t)off, SEEK_SET) != 0)
			return false;
		return fread(out, 1, ISO_SECTOR_SIZE, r->fp) == ISO_SECTOR_SIZE;
	}
	if (r->version >= 2 && flag)
		return false; // CSO v2 LZ4 block (rare; fall back to filename)

	if (raw_len > CSO_MAX_COMP_BYTES)
		return false;
	uint8_t* comp = (uint8_t*)malloc((size_t)raw_len);
	if (!comp)
		return false;
	bool ok = false;
	if (fseeko(r->fp, (off_t)off, SEEK_SET) == 0 &&
		fread(comp, 1, (size_t)raw_len, r->fp) == (size_t)raw_len) {
		z_stream zs;
		memset(&zs, 0, sizeof(zs));
		if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
			zs.next_in = comp;
			zs.avail_in = (uInt)raw_len;
			zs.next_out = out;
			zs.avail_out = ISO_SECTOR_SIZE;
			int zr = inflate(&zs, Z_FINISH);
			ok = (zr == Z_STREAM_END || zr == Z_OK) && zs.total_out == ISO_SECTOR_SIZE;
			inflateEnd(&zs);
		}
	}
	free(comp);
	return ok;
}

// --- PSN EBOOT.PBP PARAM.SFO DISC_ID reader ---
static bool pbp_read_disc_id(FILE* fp, char* out_id, size_t out_size) {
	uint8_t hdr[40];
	if (fseeko(fp, 0, SEEK_SET) != 0 || fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr))
		return false;
	if (hdr[0] != 0x00 || hdr[1] != 'P' || hdr[2] != 'B' || hdr[3] != 'P')
		return false;

	uint32_t sfo_off = rd_le32(hdr + 0x08);
	uint32_t sfo_end = rd_le32(hdr + 0x0C);
	if (sfo_end <= sfo_off)
		return false;
	uint32_t sfo_size = sfo_end - sfo_off;
	if (sfo_size < 20 || sfo_size > PBP_MAX_SFO_BYTES)
		return false;

	uint8_t* sfo = (uint8_t*)malloc(sfo_size);
	if (!sfo)
		return false;
	bool ok = false;
	if (fseeko(fp, (off_t)sfo_off, SEEK_SET) == 0 &&
		fread(sfo, 1, sfo_size, fp) == sfo_size &&
		sfo[0] == 0x00 && sfo[1] == 'P' && sfo[2] == 'S' && sfo[3] == 'F') {
		uint32_t key_tbl = rd_le32(sfo + 8);
		uint32_t data_tbl = rd_le32(sfo + 12);
		uint32_t count = rd_le32(sfo + 16);
		if (key_tbl < sfo_size && data_tbl < sfo_size && count <= 256) {
			for (uint32_t i = 0; i < count; i++) {
				size_t ent = 20u + (size_t)i * 16u;
				if (ent + 16u > sfo_size)
					break;
				uint16_t key_off = rd_le16(sfo + ent);
				uint32_t data_len = rd_le32(sfo + ent + 4);
				uint32_t data_off = rd_le32(sfo + ent + 12);
				size_t kpos = (size_t)key_tbl + key_off;
				if (kpos + 8 <= sfo_size && memcmp(sfo + kpos, "DISC_ID", 8) == 0) {
					size_t dpos = (size_t)data_tbl + data_off;
					if (dpos < sfo_size && data_len > 0) {
						size_t avail = sfo_size - dpos;
						size_t copy = data_len < avail ? data_len : avail;
						char raw[32];
						if (copy >= sizeof(raw))
							copy = sizeof(raw) - 1;
						memcpy(raw, sfo + dpos, copy);
						raw[copy] = '\0';
						ok = GamePreset_normalizeId(raw, out_id, out_size);
					}
					break;
				}
			}
		}
	}
	free(sfo);
	return ok;
}

#ifdef HAS_CHDR
// --- CHD reader (CD track or DVD 2048-byte hunks) ---
static bool chd_cd_read_sector(void* ctx, uint32_t sector, uint8_t out[ISO_SECTOR_SIZE]) {
	return chd_read_sector(ctx, sector, out, ISO_SECTOR_SIZE) == ISO_SECTOR_SIZE;
}

typedef struct {
	chd_file* chd;
	uint32_t hunk_bytes;
	uint32_t secs_per_hunk;
	uint8_t* hunk_buf;
	uint32_t cached_hunk;
} ChdDvdReader;

static bool chd_dvd_read_sector(void* ctx, uint32_t sector, uint8_t out[ISO_SECTOR_SIZE]) {
	ChdDvdReader* r = (ChdDvdReader*)ctx;
	uint32_t hunk = sector / r->secs_per_hunk;
	uint32_t sub = sector % r->secs_per_hunk;
	if (hunk != r->cached_hunk) {
		if (chd_read(r->chd, hunk, r->hunk_buf) != CHDERR_NONE)
			return false;
		r->cached_hunk = hunk;
	}
	memcpy(out, r->hunk_buf + (size_t)sub * ISO_SECTOR_SIZE, ISO_SECTOR_SIZE);
	return true;
}

static bool psp_read_chd_id(const char* path, char* out_id, size_t out_size) {
	void* track = chd_open_track(path, 1);
	if (track) {
		bool ok = psp_read_umd_id(chd_cd_read_sector, track, out_id, out_size);
		chd_close_track(track);
		return ok;
	}
	chd_file* chd = NULL;
	if (chd_open(path, CHD_OPEN_READ, NULL, &chd) != CHDERR_NONE)
		return false;
	const chd_header* hdr = chd_get_header(chd);
	bool ok = false;
	if (hdr && hdr->unitbytes == ISO_SECTOR_SIZE &&
		hdr->hunkbytes >= ISO_SECTOR_SIZE && (hdr->hunkbytes % ISO_SECTOR_SIZE) == 0) {
		ChdDvdReader r = {
			.chd = chd,
			.hunk_bytes = hdr->hunkbytes,
			.secs_per_hunk = hdr->hunkbytes / ISO_SECTOR_SIZE,
			.hunk_buf = (uint8_t*)malloc(hdr->hunkbytes),
			.cached_hunk = (uint32_t)-1,
		};
		if (r.hunk_buf) {
			ok = psp_read_umd_id(chd_dvd_read_sector, &r, out_id, out_size);
			free(r.hunk_buf);
		}
	}
	chd_close(chd);
	return ok;
}
#endif

// Fallback: match a bracketed PSP serial in the filename, e.g. "[ULUS-10469]" or "[ULUS10469]".
static bool psp_id_from_filename(const char* path, char* out_id, size_t out_size) {
	const char* base = strrchr(path, '/');
	base = base ? base + 1 : path;
	for (const char* p = base; (p = strchr(p, '[')) != NULL; p++) {
		const char* end = strchr(p + 1, ']');
		if (!end)
			break;
		size_t len = (size_t)(end - (p + 1));
		if (len < 9 || len > 12)
			continue;
		char tok[16];
		memcpy(tok, p + 1, len);
		tok[len] = '\0';
		char norm[16];
		if (!GamePreset_normalizeId(tok, norm, sizeof(norm)) || strlen(norm) != 9)
			continue;
		bool valid = true;
		for (int i = 0; i < 4; i++)
			if (!isalpha((unsigned char)norm[i]))
				valid = false;
		for (int i = 4; i < 9; i++)
			if (!isdigit((unsigned char)norm[i]))
				valid = false;
		if (valid) {
			if (strlen(norm) + 1 > out_size)
				return false;
			strcpy(out_id, norm);
			return true;
		}
	}
	return false;
}

bool GamePreset_detectId(const char* rom_path, const char* core_tag, char* out_id, size_t out_size) {
	if (!rom_path || !rom_path[0] || !out_id || out_size < 2)
		return false;
	out_id[0] = '\0';

	bool is_psp = core_tag && strcasecmp(core_tag, "PSP") == 0;
	if (!is_psp)
		return false;

#ifdef HAS_CHDR
	const char* ext = strrchr(rom_path, '.');
	if (ext && strcasecmp(ext, ".chd") == 0) {
		if (psp_read_chd_id(rom_path, out_id, out_size))
			return true;
		return psp_id_from_filename(rom_path, out_id, out_size);
	}
#endif

	FILE* fp = fopen(rom_path, "rb");
	if (fp) {
		bool ok = false;
		uint8_t magic[4] = {0};
		if (fread(magic, 1, 4, fp) == 4) {
			if (memcmp(magic, "CISO", 4) == 0) {
				CsoReader cr;
				if (cso_open(fp, &cr))
					ok = psp_read_umd_id(cso_read_sector, &cr, out_id, out_size);
			} else if (magic[0] == 0x00 && magic[1] == 'P' && magic[2] == 'B' && magic[3] == 'P') {
				ok = pbp_read_disc_id(fp, out_id, out_size);
			} else {
				ok = psp_read_umd_id(iso_file_read_sector, fp, out_id, out_size);
			}
		}
		fclose(fp);
		if (ok)
			return true;
	}

	return psp_id_from_filename(rom_path, out_id, out_size);
}

// --- Sectioned presets.cfg extractor ---
static bool section_header_matches(const char* start, size_t len, const char* target_norm) {
	const char* p = start;
	const char* end = start + len;
	while (p < end) {
		const char* sep = p;
		while (sep < end && *sep != ',' && *sep != ';')
			sep++;
		size_t tlen = (size_t)(sep - p);
		if (tlen > 0 && tlen < 64) {
			char tok[64];
			memcpy(tok, p, tlen);
			tok[tlen] = '\0';
			char norm[64];
			if (GamePreset_normalizeId(tok, norm, sizeof(norm)) && strcmp(norm, target_norm) == 0)
				return true;
		}
		p = (sep < end) ? sep + 1 : end;
	}
	return false;
}

char* GamePreset_extract(const char* presets_text, const char* game_id) {
	if (!presets_text || !game_id)
		return NULL;
	char target[64];
	if (!GamePreset_normalizeId(game_id, target, sizeof(target)))
		return NULL;

	char* out = NULL;
	size_t out_len = 0;
	size_t out_cap = 0;
	bool in_match = false;

	const char* p = presets_text;
	while (*p) {
		const char* line_start = p;
		while (*p && *p != '\n')
			p++;
		size_t line_len = (size_t)(p - line_start);
		if (*p == '\n')
			p++;

		// Strip trailing \r and whitespace
		while (line_len > 0 && (line_start[line_len - 1] == '\r' ||
								line_start[line_len - 1] == ' ' ||
								line_start[line_len - 1] == '\t'))
			line_len--;
		// Strip leading whitespace
		while (line_len > 0 && (*line_start == ' ' || *line_start == '\t')) {
			line_start++;
			line_len--;
		}

		if (line_len == 0 || line_start[0] == '#')
			continue;

		if (line_start[0] == '[') {
			const char* rb = (const char*)memchr(line_start + 1, ']', line_len - 1);
			if (rb) {
				in_match = section_header_matches(line_start + 1, (size_t)(rb - (line_start + 1)), target);
				continue;
			}
		}

		if (!in_match)
			continue;

		size_t need = out_len + line_len + 2; // line + '\n' + '\0'
		if (need > out_cap) {
			size_t new_cap = out_cap ? out_cap * 2 : 256;
			while (new_cap < need)
				new_cap *= 2;
			char* tmp = (char*)realloc(out, new_cap);
			if (!tmp) {
				free(out);
				return NULL;
			}
			out = tmp;
			out_cap = new_cap;
		}
		memcpy(out + out_len, line_start, line_len);
		out_len += line_len;
		out[out_len++] = '\n';
		out[out_len] = '\0';
	}

	return out;
}
