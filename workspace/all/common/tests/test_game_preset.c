// Host test for common/game_preset.c: ID normalization, sectioned presets.cfg
// extraction, and PSP disc/image ID detection (ISO-9660, CISO, PBP, filename).
#include "game_preset.h"
#include "minarch_cfg.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

static int failures = 0;

#define CHECK(cond, msg)                                   \
	do {                                                   \
		if (cond) {                                        \
			printf("PASS: %s\n", msg);                     \
		} else {                                           \
			printf("FAIL: %s (line %d)\n", msg, __LINE__); \
			failures++;                                    \
		}                                                  \
	} while (0)

static void wr_le16(uint8_t* p, uint16_t v) {
	p[0] = (uint8_t)(v & 0xFF);
	p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void wr_le32(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t)(v & 0xFF);
	p[1] = (uint8_t)((v >> 8) & 0xFF);
	p[2] = (uint8_t)((v >> 16) & 0xFF);
	p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void wr_le64(uint8_t* p, uint64_t v) {
	wr_le32(p, (uint32_t)(v & 0xFFFFFFFFu));
	wr_le32(p + 4, (uint32_t)(v >> 32));
}

// Build a minimal 20-sector PSP ISO-9660 image in memory:
//   sector 16: PVD pointing root dir at sector 18 (len 2048)
//   sector 18: root dir containing "PSP_GAME" and "UMD_DATA.BIN;1" -> sector 19
//   sector 19: UMD_DATA.BIN payload ("ULUS-10469|...")
static uint8_t* build_fake_psp_iso(const char* umd_data, size_t* out_size) {
	const size_t sectors = 20;
	const size_t total = sectors * 2048;
	uint8_t* img = (uint8_t*)calloc(1, total);

	// Sector 16: PVD
	uint8_t* pvd = img + 16 * 2048;
	pvd[0] = 1;
	memcpy(pvd + 1, "CD001", 5);
	pvd[6] = 1;
	// Root directory record at offset 156
	pvd[156] = 34;
	wr_le32(pvd + 158, 18);	  // root LBA = 18
	wr_le32(pvd + 166, 2048); // root length = 2048

	// Sector 18: Root directory entries
	uint8_t* dir = img + 18 * 2048;
	size_t pos = 0;
	// Entry 1: dummy "PSP_GAME" directory
	{
		const char* name = "PSP_GAME";
		uint8_t nlen = (uint8_t)strlen(name);
		uint8_t rlen = (uint8_t)(33 + nlen + ((33 + nlen) & 1));
		dir[pos] = rlen;
		wr_le32(dir + pos + 2, 17);
		wr_le32(dir + pos + 10, 2048);
		dir[pos + 32] = nlen;
		memcpy(dir + pos + 33, name, nlen);
		pos += rlen;
	}
	// Entry 2: "UMD_DATA.BIN;1" at sector 19
	{
		const char* name = "UMD_DATA.BIN;1";
		uint8_t nlen = (uint8_t)strlen(name);
		uint8_t rlen = (uint8_t)(33 + nlen + ((33 + nlen) & 1));
		dir[pos] = rlen;
		wr_le32(dir + pos + 2, 19);
		wr_le32(dir + pos + 10, (uint32_t)strlen(umd_data));
		dir[pos + 32] = nlen;
		memcpy(dir + pos + 33, name, nlen);
	}

	// Sector 19: UMD_DATA.BIN
	memcpy(img + 19 * 2048, umd_data, strlen(umd_data));

	*out_size = total;
	return img;
}

static bool write_cso_from_iso(const char* path, const uint8_t* iso, size_t iso_size) {
	uint32_t blocks = (uint32_t)(iso_size / 2048);
	FILE* fp = fopen(path, "wb");
	if (!fp)
		return false;

	uint8_t hdr[24] = {0};
	memcpy(hdr, "CISO", 4);
	wr_le32(hdr + 4, 24);
	wr_le64(hdr + 8, iso_size);
	wr_le32(hdr + 16, 2048);
	hdr[20] = 1; // version 1
	hdr[21] = 0; // align = 0
	fwrite(hdr, 1, sizeof(hdr), fp);

	uint32_t* index = (uint32_t*)calloc(blocks + 1, sizeof(uint32_t));
	fwrite(index, sizeof(uint32_t), blocks + 1, fp); // placeholder

	for (uint32_t s = 0; s < blocks; s++) {
		long off = ftell(fp);
		const uint8_t* src = iso + (size_t)s * 2048;
		if (s == 19) {
			// Leave UMD_DATA.BIN uncompressed (bit 31 set) to test both paths.
			index[s] = (uint32_t)off | 0x80000000u;
			fwrite(src, 1, 2048, fp);
		} else {
			// Raw deflate compress the sector.
			uint8_t comp[4096];
			z_stream zs;
			memset(&zs, 0, sizeof(zs));
			deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
			zs.next_in = (Bytef*)src;
			zs.avail_in = 2048;
			zs.next_out = comp;
			zs.avail_out = sizeof(comp);
			deflate(&zs, Z_FINISH);
			size_t clen = zs.total_out;
			deflateEnd(&zs);
			index[s] = (uint32_t)off;
			fwrite(comp, 1, clen, fp);
		}
	}
	index[blocks] = (uint32_t)ftell(fp);

	fseek(fp, 24, SEEK_SET);
	for (uint32_t i = 0; i <= blocks; i++) {
		uint8_t le[4];
		wr_le32(le, index[i]);
		fwrite(le, 1, 4, fp);
	}
	free(index);
	fclose(fp);
	return true;
}

static bool write_fake_pbp(const char* path, const char* disc_id) {
	// Build a minimal PARAM.SFO with two keys: "CATEGORY" and "DISC_ID"
	uint8_t sfo[256];
	memset(sfo, 0, sizeof(sfo));
	sfo[0] = 0x00;
	sfo[1] = 'P';
	sfo[2] = 'S';
	sfo[3] = 'F';
	wr_le32(sfo + 4, 0x00000101u);
	uint32_t key_tbl = 20 + 2 * 16; // 52
	uint32_t data_tbl = 80;
	wr_le32(sfo + 8, key_tbl);
	wr_le32(sfo + 12, data_tbl);
	wr_le32(sfo + 16, 2);

	// Entry 0: CATEGORY = "EG"
	wr_le16(sfo + 20 + 0, 0);
	wr_le32(sfo + 20 + 4, 3);
	wr_le32(sfo + 20 + 8, 4);
	wr_le32(sfo + 20 + 12, 0);
	// Entry 1: DISC_ID = disc_id
	wr_le16(sfo + 36 + 0, 9);
	wr_le32(sfo + 36 + 4, (uint32_t)strlen(disc_id) + 1);
	wr_le32(sfo + 36 + 8, 16);
	wr_le32(sfo + 36 + 12, 4);

	memcpy(sfo + key_tbl, "CATEGORY\0DISC_ID\0", 17);
	memcpy(sfo + data_tbl, "EG\0", 3);
	memcpy(sfo + data_tbl + 4, disc_id, strlen(disc_id) + 1);

	uint8_t hdr[40];
	memset(hdr, 0, sizeof(hdr));
	hdr[0] = 0x00;
	hdr[1] = 'P';
	hdr[2] = 'B';
	hdr[3] = 'P';
	wr_le32(hdr + 0x08, 40);
	wr_le32(hdr + 0x0C, 40 + sizeof(sfo));

	FILE* fp = fopen(path, "wb");
	if (!fp)
		return false;
	fwrite(hdr, 1, sizeof(hdr), fp);
	fwrite(sfo, 1, sizeof(sfo), fp);
	fclose(fp);
	return true;
}

static void test_normalize(void) {
	char out[16];
	CHECK(GamePreset_normalizeId("ULUS-10469", out, sizeof(out)) && strcmp(out, "ULUS10469") == 0,
		  "normalize strips dash");
	CHECK(GamePreset_normalizeId("  ules 01384\r\n", out, sizeof(out)) && strcmp(out, "ULES01384") == 0,
		  "normalize uppercases and trims");
	CHECK(!GamePreset_normalizeId(" --- ", out, sizeof(out)), "normalize rejects punctuation-only");
	CHECK(!GamePreset_normalizeId("ULUS10469", out, 5), "normalize rejects too-small buffer");
}

static void test_extract(void) {
	const char* cfg =
		"# Comment before sections\r\n"
		"ignored_orphan = 1\r\n"
		"\r\n"
		"# Tekken 6\r\n"
		"[ULUS-10466, ULES01376, ULJS19054]\r\n"
		"  ppsspp_frameskip = 1\r\n"
		"  ppsspp_auto_frameskip = disabled\r\n"
		"\r\n"
		"[ULUS10469, ULES01384]\r\n"
		"# Dante's Inferno\r\n"
		"ppsspp_frameskip = disabled\r\n"
		"ppsspp_skip_gpu_readbacks = enabled\r\n"
		"\r\n"
		"[EMPTY0001]\r\n"
		"# only comments here\r\n";

	char* s = GamePreset_extract(cfg, "ules-01376");
	CHECK(s != NULL, "extract matches second ID case-insensitively with dash");
	char val[256];
	CHECK(s && MinarchCfg_getValue(s, "ppsspp_frameskip", val, sizeof(val), NULL) && strcmp(val, "1") == 0,
		  "extracted Tekken 6 frameskip = 1");
	CHECK(s && MinarchCfg_getValue(s, "ppsspp_auto_frameskip", val, sizeof(val), NULL) && strcmp(val, "disabled") == 0,
		  "extracted Tekken 6 auto_frameskip = disabled");
	CHECK(s && !MinarchCfg_getValue(s, "ppsspp_skip_gpu_readbacks", val, sizeof(val), NULL),
		  "extracted Tekken 6 excludes Dante's Inferno keys");
	free(s);

	s = GamePreset_extract(cfg, "ULUS10469");
	CHECK(s != NULL, "extract matches Dante's Inferno");
	CHECK(s && MinarchCfg_getValue(s, "ppsspp_skip_gpu_readbacks", val, sizeof(val), NULL) && strcmp(val, "enabled") == 0,
		  "extracted Dante's Inferno skip_gpu_readbacks = enabled");
	free(s);

	CHECK(GamePreset_extract(cfg, "ULUS99999") == NULL, "unmatched ID returns NULL");
	CHECK(GamePreset_extract(cfg, "EMPTY0001") == NULL, "comment-only section returns NULL");
}

static void test_detect_images(void) {
	size_t iso_size = 0;
	uint8_t* iso = build_fake_psp_iso("ULUS-10469|1234567890|0001|G", &iso_size);

	const char* iso_path = "/tmp/nx_test_preset_dante.iso";
	FILE* fp = fopen(iso_path, "wb");
	fwrite(iso, 1, iso_size, fp);
	fclose(fp);

	char id[32];
	CHECK(GamePreset_detectId(iso_path, "PSP", id, sizeof(id)) && strcmp(id, "ULUS10469") == 0,
		  "detects ULUS10469 from plain PSP ISO");
	CHECK(!GamePreset_detectId(iso_path, "PS", id, sizeof(id)),
		  "ignores non-PSP core tag");

	const char* cso_path = "/tmp/nx_test_preset_dante.cso";
	CHECK(write_cso_from_iso(cso_path, iso, iso_size), "wrote synthetic CISO");
	CHECK(GamePreset_detectId(cso_path, "PSP", id, sizeof(id)) && strcmp(id, "ULUS10469") == 0,
		  "detects ULUS10469 from compressed CISO");

	const char* pbp_path = "/tmp/nx_test_preset_psn.pbp";
	CHECK(write_fake_pbp(pbp_path, "NPUG80318"), "wrote synthetic EBOOT.PBP");
	CHECK(GamePreset_detectId(pbp_path, "PSP", id, sizeof(id)) && strcmp(id, "NPUG80318") == 0,
		  "detects NPUG80318 from PSN PBP PARAM.SFO");

	CHECK(GamePreset_detectId("/nonexistent/Tekken 6 [ULES-01376].iso", "PSP", id, sizeof(id)) &&
			  strcmp(id, "ULES01376") == 0,
		  "falls back to bracketed serial in filename");

	unlink(iso_path);
	unlink(cso_path);
	unlink(pbp_path);
	free(iso);
}

int main(void) {
	test_normalize();
	test_extract();
	test_detect_images();
	if (failures) {
		printf("%d FAILURES\n", failures);
		return 1;
	}
	printf("ALL PASS\n");
	return 0;
}
