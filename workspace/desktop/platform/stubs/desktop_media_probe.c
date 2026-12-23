// Desktop build of the Media Player: container durations without a decoder (see the
// header). Every read is bounds-checked; a short or odd file reads as "unknown".
#include "desktop_media_probe.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t rd_be32(const unsigned char* p) {
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static uint64_t rd_be64(const unsigned char* p) {
	return (uint64_t)rd_be32(p) << 32 | rd_be32(p + 4);
}
static uint32_t rd_le32(const unsigned char* p) {
	return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static int64_t file_size(FILE* f) {
	if (fseeko(f, 0, SEEK_END) != 0)
		return -1;
	int64_t n = (int64_t)ftello(f);
	return fseeko(f, 0, SEEK_SET) == 0 ? n : -1;
}

// ---- MP4 family: walk the top-level boxes to moov (often after mdat), then moov's own
// children to mvhd. Two fixed levels, no recursion: a nested moov is skipped like any
// other box (a crafted file of nested moov headers must not overflow the stack).
static double mp4_mvhd(FILE* f, int64_t end) {
	int64_t pos = 0, level_end = end;
	int in_moov = 0;
	while (pos + 8 <= level_end) {
		unsigned char h[16];
		if (fseeko(f, pos, SEEK_SET) != 0 || fread(h, 1, 8, f) != 8)
			return 0;
		uint64_t size = rd_be32(h);
		int64_t hdr = 8;
		if (size == 1) {
			if (fread(h + 8, 1, 8, f) != 8)
				return 0;
			size = rd_be64(h + 8);
			hdr = 16;
		} else if (size == 0) {
			size = (uint64_t)(level_end - pos);
		}
		if (size < (uint64_t)hdr || size > (uint64_t)(level_end - pos))
			return 0;
		if (!in_moov && memcmp(h + 4, "moov", 4) == 0) { // its children next
			in_moov = 1;
			level_end = pos + (int64_t)size;
			pos += hdr;
			continue;
		}
		if (in_moov && memcmp(h + 4, "mvhd", 4) == 0) {
			unsigned char b[32];
			int64_t len = (int64_t)size - hdr;
			if (len < 20 || fread(b, 1, len < 32 ? (size_t)len : 32, f) < 20)
				return 0;
			uint32_t scale;
			uint64_t dur;
			if (b[0] == 1) { // version 1: 64-bit times
				if (len < 32)
					return 0;
				scale = rd_be32(b + 20);
				dur = rd_be64(b + 24);
			} else {
				scale = rd_be32(b + 12);
				dur = rd_be32(b + 16);
			}
			// all ones = "unknown" in the spec
			if (scale == 0 || dur == 0 || dur == UINT32_MAX || dur == UINT64_MAX)
				return 0;
			return (double)dur / scale;
		}
		pos += (int64_t)size;
	}
	return 0;
}

// ---- Matroska / WebM: EBML elements (variable-length ID and size)
typedef struct {
	const unsigned char* p;
	size_t n, i;
} Ebml;

// An element ID (marker bits kept) or a size (marker removed); -1 on error. A size of
// all ones (unknown, eg. a live-written Segment) comes back as INT64_MAX.
static int64_t ebml_vint(Ebml* e, int keep_marker) {
	if (e->i >= e->n)
		return -1;
	unsigned char first = e->p[e->i];
	int len = 1;
	while (len <= 8 && !(first & (0x80 >> (len - 1))))
		len++;
	if (len > 8 || e->i + (size_t)len > e->n)
		return -1;
	uint64_t v = keep_marker ? first : (uint64_t)(first & (0xFF >> len));
	int all_ones = (v == (uint64_t)(0xFF >> len));
	for (int k = 1; k < len; k++) {
		v = v << 8 | e->p[e->i + k];
		if (e->p[e->i + k] != 0xFF)
			all_ones = 0;
	}
	e->i += (size_t)len;
	if (!keep_marker && all_ones)
		return INT64_MAX;
	return (int64_t)v;
}

static double mkv_duration(const unsigned char* buf, size_t n) {
	Ebml e = {buf, n, 0};
	// top level: the EBML header, then the Segment (descend into it)
	for (;;) {
		int64_t id = ebml_vint(&e, 1), size = ebml_vint(&e, 0);
		if (id < 0 || size < 0)
			return 0;
		if (id == 0x18538067) // Segment: its children follow
			break;
		if (size == INT64_MAX || (uint64_t)size > e.n - e.i)
			return 0;
		e.i += (size_t)size;
	}
	while (e.i < e.n) {
		int64_t id = ebml_vint(&e, 1), size = ebml_vint(&e, 0);
		if (id < 0 || size < 0 || size == INT64_MAX || (uint64_t)size > e.n - e.i)
			return 0;			// (Info past what was read: unknown)
		if (id != 0x1549A966) { // not Info: skip (SeekHead, Void, ...)
			e.i += (size_t)size;
			continue;
		}
		Ebml in = {e.p + e.i, (size_t)size, 0};
		uint64_t scale = 1000000; // TimecodeScale default: 1 ms
		double dur = 0;
		while (in.i < in.n) {
			int64_t cid = ebml_vint(&in, 1), csize = ebml_vint(&in, 0);
			if (cid < 0 || csize < 0 || csize == INT64_MAX || (uint64_t)csize > in.n - in.i)
				return 0;
			const unsigned char* d = in.p + in.i;
			if (cid == 0x2AD7B1 && csize >= 1 && csize <= 8) {
				scale = 0;
				for (int k = 0; k < csize; k++)
					scale = scale << 8 | d[k];
			} else if (cid == 0x4489 && csize == 4) {
				uint32_t u = rd_be32(d);
				float f;
				memcpy(&f, &u, 4);
				dur = f;
			} else if (cid == 0x4489 && csize == 8) {
				uint64_t u = rd_be64(d);
				double v;
				memcpy(&v, &u, 8);
				dur = v;
			}
			in.i += (size_t)csize;
		}
		if (!(dur > 0) || scale == 0)
			return 0;
		return dur * (double)scale / 1e9;
	}
	return 0;
}

// ---- AVI: RIFF 'AVI ' > LIST 'hdrl' > avih (dwMicroSecPerFrame, dwTotalFrames)
static double avi_duration(const unsigned char* b, size_t n) {
	if (n < 32 + 20 || memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "AVI ", 4) != 0)
		return 0;
	if (memcmp(b + 12, "LIST", 4) != 0 || memcmp(b + 20, "hdrl", 4) != 0 || memcmp(b + 24, "avih", 4) != 0)
		return 0;
	if (rd_le32(b + 28) < 20)
		return 0;
	uint32_t usec = rd_le32(b + 32), frames = rd_le32(b + 32 + 16);
	if (usec == 0 || frames == 0)
		return 0;
	return (double)usec * frames / 1e6;
}

double DesktopMedia_probeDuration(const char* path) {
	if (!path)
		return 0;
	FILE* f = fopen(path, "rb");
	if (!f)
		return 0;
	double dur = 0;
	int64_t size = file_size(f);
	// the first 64 KB holds the Matroska Info and the AVI header when there is one
	static unsigned char head[65536];
	size_t got = size > 0 ? fread(head, 1, sizeof(head), f) : 0;
	if (got >= 8 && memcmp(head + 4, "ftyp", 4) == 0)
		dur = mp4_mvhd(f, size);
	else if (got >= 4 && rd_be32(head) == 0x1A45DFA3)
		dur = mkv_duration(head, got);
	else if (got >= 12 && memcmp(head, "RIFF", 4) == 0)
		dur = avi_duration(head, got);
	fclose(f);
	// unknown unless finite and plausible: the caller casts it to int, and a crafted
	// header can say +inf, NaN or 1e300
	return (isfinite(dur) && dur > 0 && dur <= DESKTOP_MEDIA_MAX_DURATION) ? dur : 0;
}
