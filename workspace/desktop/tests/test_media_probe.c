// make -C workspace/desktop test
// desktop_media_probe.c: container durations from hand-built MP4 / Matroska / AVI
// headers, written to a scratch dir under $TMPDIR (removed at the end).
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "stubs/desktop_media_probe.h"

static char dir[1024];

static const char* put(const char* name, const unsigned char* data, size_t n) {
	static char path[1200];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE* f = fopen(path, "wb");
	assert(f);
	assert(fwrite(data, 1, n, f) == n);
	fclose(f);
	return path;
}

static size_t be32(unsigned char* p, uint32_t v) {
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
	return 4;
}
static size_t le32(unsigned char* p, uint32_t v) {
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
	return 4;
}
static size_t tag(unsigned char* p, const char* t) {
	memcpy(p, t, 4);
	return 4;
}

static int near(double a, double b) {
	return a > b - 0.01 && a < b + 0.01;
}

// ftyp, an mdat box, then moov > (trak stand-in, mvhd): moov at the end, as ffmpeg
// writes without +faststart
static size_t mp4(unsigned char* b, int version, uint32_t timescale, uint64_t duration, int large_mdat) {
	size_t n = 0;
	n += be32(b + n, 16);
	n += tag(b + n, "ftyp");
	n += tag(b + n, "isom");
	n += be32(b + n, 0x200);
	if (large_mdat) { // size 1 + a 64-bit largesize
		n += be32(b + n, 1);
		n += tag(b + n, "mdat");
		n += be32(b + n, 0);
		n += be32(b + n, 16 + 8);
		memset(b + n, 0xAB, 8);
		n += 8;
	} else {
		n += be32(b + n, 8 + 5);
		n += tag(b + n, "mdat");
		memset(b + n, 0xCD, 5);
		n += 5;
	}
	size_t mvhd_len = version == 1 ? 8 + 4 + 8 + 8 + 4 + 8 : 8 + 4 + 4 + 4 + 4 + 4;
	size_t moov = n;
	n += be32(b + n, 0);
	n += tag(b + n, "moov");
	n += be32(b + n, 8 + 4);
	n += tag(b + n, "free");
	n += be32(b + n, 0);
	n += be32(b + n, (uint32_t)mvhd_len);
	n += tag(b + n, "mvhd");
	b[n++] = (unsigned char)version;
	b[n++] = 0;
	b[n++] = 0;
	b[n++] = 0;
	if (version == 1) {
		memset(b + n, 0, 16);
		n += 16;
		n += be32(b + n, timescale);
		n += be32(b + n, (uint32_t)(duration >> 32));
		n += be32(b + n, (uint32_t)duration);
	} else {
		memset(b + n, 0, 8);
		n += 8;
		n += be32(b + n, timescale);
		n += be32(b + n, (uint32_t)duration);
	}
	be32(b + moov, (uint32_t)(n - moov));
	return n;
}

// EBML header, Segment (unknown size), a Void, Info > TimecodeScale + Duration
static size_t mkv(unsigned char* b, int with_scale, uint32_t scale, int dbl, double dur) {
	size_t n = 0;
	const unsigned char ebml[] = {0x1A, 0x45, 0xDF, 0xA3, 0x84, 0x42, 0x82, 0x81, 0x77}; // DocType 'w'
	memcpy(b + n, ebml, sizeof(ebml));
	n += sizeof(ebml);
	const unsigned char seg[] = {0x18, 0x53, 0x80, 0x67, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
	memcpy(b + n, seg, sizeof(seg));
	n += sizeof(seg);
	const unsigned char voidel[] = {0xEC, 0x83, 0, 0, 0};
	memcpy(b + n, voidel, sizeof(voidel));
	n += sizeof(voidel);
	unsigned char info[64];
	size_t i = 0;
	if (with_scale) {
		info[i++] = 0x2A;
		info[i++] = 0xD7;
		info[i++] = 0xB1;
		info[i++] = 0x84;
		i += be32(info + i, scale);
	}
	info[i++] = 0x44;
	info[i++] = 0x89;
	if (dbl) {
		info[i++] = 0x88;
		uint64_t u;
		memcpy(&u, &dur, 8);
		i += be32(info + i, (uint32_t)(u >> 32));
		i += be32(info + i, (uint32_t)u);
	} else {
		info[i++] = 0x84;
		float f = (float)dur;
		uint32_t u;
		memcpy(&u, &f, 4);
		i += be32(info + i, u);
	}
	b[n++] = 0x15;
	b[n++] = 0x49;
	b[n++] = 0xA9;
	b[n++] = 0x66;
	b[n++] = 0x80 | (unsigned char)i;
	memcpy(b + n, info, i);
	n += i;
	return n;
}

static size_t avi(unsigned char* b, uint32_t usec_per_frame, uint32_t frames) {
	size_t n = 0;
	n += tag(b + n, "RIFF");
	n += le32(b + n, 4 + 12 + 8 + 56);
	n += tag(b + n, "AVI ");
	n += tag(b + n, "LIST");
	n += le32(b + n, 4 + 8 + 56);
	n += tag(b + n, "hdrl");
	n += tag(b + n, "avih");
	n += le32(b + n, 56);
	memset(b + n, 0, 56);
	le32(b + n, usec_per_frame);
	le32(b + n + 16, frames);
	n += 56;
	return n;
}

int main(void) {
	const char* t = getenv("TMPDIR");
	snprintf(dir, sizeof(dir), "%s/nxds-media-probe-XXXXXX", t && *t ? t : "/var/tmp");
	assert(mkdtemp(dir));
	unsigned char b[512];

	// MP4 version 0: 1000 units/s, 125500 units = 125.5 s
	assert(near(DesktopMedia_probeDuration(put("a.mp4", b, mp4(b, 0, 1000, 125500, 0))), 125.5));
	// version 1 (64-bit duration), after a 64-bit mdat
	assert(near(DesktopMedia_probeDuration(put("b.mov", b, mp4(b, 1, 90000, 90000ull * 3725, 1))), 3725.0));
	// timescale 0 -> unknown
	assert(DesktopMedia_probeDuration(put("c.mp4", b, mp4(b, 0, 0, 100, 0))) == 0);
	// a truncated moov (mvhd cut short) -> unknown, no crash
	size_t n = mp4(b, 0, 1000, 5000, 0);
	assert(DesktopMedia_probeDuration(put("d.m4v", b, n - 6)) == 0);

	// Matroska: Duration in TimecodeScale units (default 1 ms)
	assert(near(DesktopMedia_probeDuration(put("e.mkv", b, mkv(b, 0, 0, 0, 2000.0))), 2.0));
	assert(near(DesktopMedia_probeDuration(put("f.webm", b, mkv(b, 1, 1000000, 1, 61500.0))), 61.5));
	assert(near(DesktopMedia_probeDuration(put("g.mkv", b, mkv(b, 1, 500000, 1, 8000.0))), 4.0));

	// AVI: 40000 us/frame (25 fps) x 250 frames = 10 s
	assert(near(DesktopMedia_probeDuration(put("h.avi", b, avi(b, 40000, 250))), 10.0));

	// ftyp + ~1 MB of back-to-back nested moov headers (each box's size = the rest of
	// the file): no deep recursion (it overflowed the stack once), unknown
	{
		size_t big = 16 + (1u << 20);
		unsigned char* nb = malloc(big);
		assert(nb);
		size_t k = 0;
		k += be32(nb + k, 16);
		k += tag(nb + k, "ftyp");
		k += tag(nb + k, "isom");
		k += be32(nb + k, 0x200);
		while (k + 8 <= big) {
			be32(nb + k, (uint32_t)(big - k));
			tag(nb + k + 4, "moov");
			k += 8;
		}
		assert(DesktopMedia_probeDuration(put("k.mp4", nb, big)) == 0);
		// an mvhd inside a nested moov (moov > moov > mvhd) is not moov's own: unknown
		size_t m = 0;
		m += be32(nb + m, 16);
		m += tag(nb + m, "ftyp");
		m += tag(nb + m, "isom");
		m += be32(nb + m, 0x200);
		m += be32(nb + m, 8 + 8 + 28);
		m += tag(nb + m, "moov");
		m += be32(nb + m, 8 + 28);
		m += tag(nb + m, "moov");
		m += be32(nb + m, 28);
		m += tag(nb + m, "mvhd");
		memset(nb + m, 0, 20);
		be32(nb + m + 12, 1000);
		be32(nb + m + 16, 5000);
		m += 20;
		assert(DesktopMedia_probeDuration(put("l.mp4", nb, m)) == 0);
		free(nb);
	}

	// implausible durations (> ~115 days) or non-finite ones: unknown, not a huge value
	assert(DesktopMedia_probeDuration(put("m.avi", b, avi(b, 0xFFFFFFFFu, 0xFFFFFFFFu))) == 0);
	assert(DesktopMedia_probeDuration(put("n.mov", b, mp4(b, 1, 1, 0x7FFFFFFFFFFFFFFFull, 0))) == 0);
	assert(DesktopMedia_probeDuration(put("o.mkv", b, mkv(b, 0, 0, 0, INFINITY))) == 0);
	assert(DesktopMedia_probeDuration(put("p.mkv", b, mkv(b, 0, 0, 1, NAN))) == 0);
	assert(DesktopMedia_probeDuration(put("q.mkv", b, mkv(b, 1, 0xFFFFFFFFu, 1, 1e300))) == 0);
	// just inside the limit still reads
	assert(near(DesktopMedia_probeDuration(put("r.mp4", b, mp4(b, 0, 1, 9000000, 0))), 9000000.0));

	// unknown container, empty file, missing file
	const unsigned char ts[] = {0x47, 0x40, 0x00, 0x10, 0x00};
	assert(DesktopMedia_probeDuration(put("i.ts", ts, sizeof(ts))) == 0);
	assert(DesktopMedia_probeDuration(put("j.mp4", b, 0)) == 0);
	char missing[1100];
	snprintf(missing, sizeof(missing), "%s/missing.mp4", dir);
	assert(DesktopMedia_probeDuration(missing) == 0);
	assert(DesktopMedia_probeDuration(NULL) == 0);

	const char* names[] = {"a.mp4", "b.mov", "c.mp4", "d.m4v", "e.mkv", "f.webm", "g.mkv", "h.avi", "i.ts", "j.mp4", "k.mp4", "l.mp4", "m.avi", "n.mov", "o.mkv", "p.mkv", "q.mkv", "r.mp4"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char p[1200];
		snprintf(p, sizeof(p), "%s/%s", dir, names[i]);
		unlink(p);
	}
	assert(rmdir(dir) == 0);
	printf("test_media_probe: OK\n");
	return 0;
}
