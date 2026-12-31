// Host-compiled unit tests for sync_proto (no device toolchain).
// Build & run: workspace/all/sync/tests/run_tests.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../sync_proto.h"

static SyncPeer parse(const char* s) {
	SyncPeer p;
	sync_parse_payload(s, strlen(s), &p);
	return p;
}

static void test_parse_flags(void) {
	SyncPeer p = parse("192.168.1.5");
	assert(!strcmp(p.ip, "192.168.1.5") && !p.roms && !p.client_only && !p.filters);
	p = parse("192.168.1.5:0");
	assert(!strcmp(p.ip, "192.168.1.5") && !p.roms && !p.client_only && !p.filters);
	p = parse("192.168.1.5:R");
	assert(!strcmp(p.ip, "192.168.1.5") && p.roms && !p.client_only && !p.filters);
	p = parse("10.99.0.1:c");
	assert(!strcmp(p.ip, "10.99.0.1") && !p.roms && p.client_only && p.filters);
	p = parse("10.99.0.1:C");
	assert(!strcmp(p.ip, "10.99.0.1") && p.roms && p.client_only && p.filters);
	p = parse("192.168.1.5:x"); // unknown flag: ROMs off, as old firmware reads it
	assert(!strcmp(p.ip, "192.168.1.5") && !p.roms && !p.client_only);
}

static void test_parse_rejects(void) {
	const char* bad[] = {"", "garbage", "192.168.1.5:RR", "192.168.1.256", "1.2.3.4;reboot",
						 "1.2.3.4 :R", "::R", "999999999999999999999999999999999999999999999999999999999999999999", NULL};
	for (int i = 0; bad[i]; i++) {
		SyncPeer p;
		assert(!sync_parse_payload(bad[i], strlen(bad[i]), &p));
		assert(p.ip[0] == '\0' && !p.roms && !p.filters);
	}
}

static void test_format_roundtrip(void) {
	char buf[128];
	int n = sync_format_payload(buf, sizeof(buf), "HELLO_TRIMUI_SYNC:", "192.168.1.7", true);
	assert(n == (int)strlen("HELLO_TRIMUI_SYNC:192.168.1.7:R") + 3);
	// What old firmware sees: the C string only.
	assert(!strcmp(buf, "HELLO_TRIMUI_SYNC:192.168.1.7:R"));
	SyncPeer p;
	const char* pay = buf + strlen("HELLO_TRIMUI_SYNC:");
	assert(sync_parse_payload(pay, n - (pay - buf), &p));
	assert(!strcmp(p.ip, "192.168.1.7") && p.roms && !p.client_only && p.filters);
	n = sync_format_payload(buf, sizeof(buf), "", "10.99.0.2", false);
	assert(sync_parse_payload(buf, n, &p) && !p.roms && p.filters);
	// A wrong trailer is not a filtering peer.
	assert(sync_parse_payload("1.2.3.4:0\0v3", 12, &p) && !p.filters);
	assert(sync_format_payload(buf, 12, "", "192.168.1.7", false) == -1);
}

static void test_msg_kind(void) {
	assert(sync_msg_kind("HELLO_TRIMUI_SYNC:192.168.1.5:R") == SYNC_MSG_HELLO);
	assert(sync_msg_kind("TRIMUI_SYNC_ACK:192.168.1.5:0") == SYNC_MSG_ACK);
	assert(sync_msg_kind("TRIMUI_SYNC_READY") == SYNC_MSG_READY);
	assert(sync_msg_kind("TRIMUI_SYNC_DONE") == SYNC_MSG_DONE);
	assert(sync_msg_kind("TRIMUI_SYNC_FAIL") == SYNC_MSG_FAIL);
	assert(sync_msg_kind("TRIMUI_SYNC_FAILX") == SYNC_MSG_OTHER);
	assert(sync_msg_kind("TRIMUI_SYNC_READ") == SYNC_MSG_OTHER);
	assert(sync_msg_kind("") == SYNC_MSG_OTHER);
}

static void test_confirm_text(void) {
	char buf[128];
	int n = sync_confirm_text(buf, sizeof(buf), "192.168.1.20", "192.168.1.7");
	assert(n == (int)strlen(buf));
	assert(!strcmp(buf, "Sync with the device at\n192.168.1.20?\n\nThis device: 192.168.1.7"));
	n = sync_confirm_text(buf, sizeof(buf), "10.99.0.1", "10.99.0.2");
	assert(!strcmp(buf, "Sync with the device at\n10.99.0.1?\n\nThis device: 10.99.0.2"));
	// Fits with the longest addresses; the caller's buffer is 160 bytes.
	assert(sync_confirm_text(buf, sizeof(buf), "255.255.255.255", "255.255.255.255") > 0);
	assert(sync_confirm_text(buf, 20, "192.168.1.20", "192.168.1.7") == -1);
	assert(!strcmp(SYNC_PEER_CANCELLED_TEXT, "The other device\ncancelled the sync."));
}

static void test_roles(void) {
	const char* lo = "10.99.0.1";
	const char* hi = "10.99.0.2";
	// neither client-only: lower IP serves
	assert(sync_is_server(false, false, lo, hi) && !sync_is_server(false, false, hi, lo));
	// both client-only: same IP rule
	assert(sync_is_server(true, true, lo, hi) && !sync_is_server(true, true, hi, lo));
	// peer client-only: we serve whatever the IPs
	assert(sync_is_server(false, true, lo, hi) && sync_is_server(false, true, hi, lo));
	// we are client-only: we never serve
	assert(!sync_is_server(true, false, lo, hi) && !sync_is_server(true, false, hi, lo));
}

static void test_cable_net(void) {
	assert(sync_ip_is_cable("10.99.0.1") && sync_ip_is_cable("10.99.0.2") && sync_ip_is_cable("10.99.0.3"));
	assert(!sync_ip_is_cable("10.99.0.4") && !sync_ip_is_cable("192.168.1.2") && !sync_ip_is_cable("x"));
}

static void test_filter_strings(void) {
	char buf[1024];
	assert(sync_shared_daemon_filter(buf, sizeof(buf)) > 0);
	const char* d0 = "- ._* - .DS_Store - /music-player/ ";
	assert(!strncmp(buf, d0, strlen(d0)));
	assert(strstr(buf, "+ /.minui/ + /.minui/*/ + /.minui/*/** - /.* + /*-*/ + /*-*/** - *"));
	assert(buf[strlen(buf) - 1] == '*');
	assert(!strstr(buf, "video-player")); // refusing it would fail a client that still sends it
	assert(!strstr(buf, "P8-native"));	  // the same
	assert(sync_shared_client_args(buf, sizeof(buf)) > 0);
	const char* c0 = "--filter='- /video-player/' --filter='- /P8-native/' --filter='- ._*' --filter='- .DS_Store' --filter='- /music-player/' ";
	assert(!strncmp(buf, c0, strlen(c0)));
	assert(strstr(buf, "--filter='- *'"));
	assert(sync_shared_client_args(buf, 20) == -1);
}

static void test_console_display(void) {
	char d[64];
	assert(sync_console_display("Game Boy Advance (GBA)", d, sizeof(d)) && !strcmp(d, "Game Boy Advance"));
	assert(sync_console_display("Pokémon mini (PKM)", d, sizeof(d)) && !strcmp(d, "Pokémon mini"));
	assert(sync_console_display("Sega CD (GPGX)", d, sizeof(d)) && !strcmp(d, "Sega CD"));
	assert(sync_console_display("01) Sega CD (GPGX)", d, sizeof(d)) && !strcmp(d, "Sega CD"));
	assert(sync_console_display("02) Sega CD (SEGACD)", d, sizeof(d)) && !strcmp(d, "Sega CD"));
	assert(sync_console_display("Name(TAG) ", d, sizeof(d)) && !strcmp(d, "Name"));
	const char* bad[] = {"Game Boy Advance", ".media", "(GBA)", "Name ()", "Name (A(B))", "Name (GBA) x", NULL};
	for (int i = 0; bad[i]; i++)
		assert(!sync_console_display(bad[i], d, sizeof(d)));
	assert(!sync_console_display("Game Boy Advance (GBA)", d, 8)); // doesn't fit
}

static void test_siblings(void) {
	assert(sync_is_sibling("Game Boy Advance (GBA)", "Game Boy Advance (MGBA)"));
	assert(sync_is_sibling("Sega CD (GPGX)", "Sega CD (SEGACD)"));
	assert(sync_is_sibling("01) Sega CD (GPGX)", "02) Sega CD (SEGACD)"));
	assert(!sync_is_sibling("Sega CD (GPGX)", "Sega Genesis (GPGX)"));			  // same tag, other console
	assert(!sync_is_sibling("Game Boy Advance (GBA)", "Game Boy Advance (GBA)")); // itself
	assert(!sync_is_sibling("Game Boy (GB)", "Game Boy Advance (GBA)"));
	assert(!sync_is_sibling(".media", ".media"));
	assert(!sync_is_sibling("Game Boy", "Game Boy (GB)"));
}

static void test_list_line(void) {
	char n[256];
	bool dir = false;
	assert(sync_list_line_name("drwxr-xr-x          4,096 2026/10/15 12:00:00 Game Boy Advance (GBA)", n, sizeof(n), &dir));
	assert(!strcmp(n, "Game Boy Advance (GBA)") && dir);
	assert(sync_list_line_name("-rw-r--r--    123,456,789 2026/10/15 12:00:00 Foo  Bar.gba", n, sizeof(n), &dir));
	assert(!strcmp(n, "Foo  Bar.gba") && !dir);
	// --8-bit-output: non-ASCII names arrive raw
	assert(sync_list_line_name("drwxr-xr-x          4,096 2026/10/15 12:00:00 Pokémon mini (PKM)", n, sizeof(n), &dir));
	assert(!strcmp(n, "Pokémon mini (PKM)"));
	// a name may start with a space; the separator is one space
	assert(sync_list_line_name("-rw-r--r--              5 2026/10/15 12:00:00  lead.gba", n, sizeof(n), &dir));
	assert(!strcmp(n, " lead.gba"));
	assert(sync_list_line_name("lrwxrwxrwx              7 2026/10/15 12:00:00 link.gba -> real.gba", n, sizeof(n), &dir));
	assert(!strcmp(n, "link.gba") && !dir);
	assert(sync_list_line_name("-rw-r--r--          1,234 2026/10/15 12:00:00 Foo.gba\n", n, sizeof(n), &dir));
	assert(!strcmp(n, "Foo.gba"));
	const char* bad[] = {"drwxr-xr-x          4,096 2026/10/15 12:00:00 .", "", "receiving file list ... done",
						 "@ERROR: Unknown module 'x'", "drwxr-xr-x 4,096 2026/10/15", "rsync: connection refused", NULL};
	for (int i = 0; bad[i]; i++)
		assert(!sync_list_line_name(bad[i], n, sizeof(n), &dir));
	assert(!sync_list_line_name("-rw-r--r--              5 2026/10/15 12:00:00 a-long-name.gba", n, 8, &dir));
}

static void test_escape_pattern(void) {
	char b[64];
	assert(sync_escape_pattern("/GBA (GBA)/Foo.gba", b, sizeof(b)) > 0 && !strcmp(b, "/GBA (GBA)/Foo.gba"));
	// No wildcard: a backslash stays as it is (rsync reads it literally).
	assert(sync_escape_pattern("/X/a\\b.gba", b, sizeof(b)) > 0 && !strcmp(b, "/X/a\\b.gba"));
	assert(sync_escape_pattern("/X/Foo [!].gba", b, sizeof(b)) > 0 && !strcmp(b, "/X/Foo \\[!].gba"));
	assert(sync_escape_pattern("/X/What?*.gba", b, sizeof(b)) > 0 && !strcmp(b, "/X/What\\?\\*.gba"));
	assert(sync_escape_pattern("/X/a\\b [1].gba", b, sizeof(b)) > 0 && !strcmp(b, "/X/a\\\\b \\[1].gba"));
	assert(sync_escape_pattern("/X/[[[[", b, 8) == -1);
}

static void test_game_name(void) {
	assert(sync_is_game_name("Foo.gba") && sync_is_game_name("Final Fantasy VII (Disc 1)"));
	assert(!sync_is_game_name(".media") && !sync_is_game_name(".retroachievements") && !sync_is_game_name("._Foo.gba"));
	assert(!sync_is_game_name("map.txt") && !sync_is_game_name("Foo.gba.disabled") && !sync_is_game_name(""));
	// FAT is case-insensitive: MAP.TXT opens as the map too.
	assert(!sync_is_game_name("MAP.TXT") && !sync_is_game_name("Map.txt"));
}

static void add_names(SyncNames* l, const char* const* items) {
	for (int i = 0; items[i]; i++)
		assert(sync_names_add(l, items[i]));
}

static void test_names(void) {
	SyncNames l = {0};
	add_names(&l, (const char*[]){"Foo.gba", "Pokémon.gb", NULL});
	assert(l.count == 2 && !strcmp(l.items[1], "Pokémon.gb"));
	assert(sync_names_has_ci(&l, "foo.GBA") && sync_names_has_ci(&l, "Pokémon.gb") && !sync_names_has_ci(&l, "Foo"));
	assert(sync_names_find(&l, "Pokémon.gb") == 1 && sync_names_find(&l, "foo.gba") == -1);
	sync_names_free(&l);
	assert(l.count == 0 && !l.items && !sync_names_has_ci(&l, "Foo.gba"));
}

static void test_sibling_excludes(void) {
	const char* gba = "Game Boy Advance (GBA)";
	SyncNames sender = {0}, recv_x = {0}, recv_sib = {0}, out = {0};
	add_names(&sender, (const char*[]){"Foo.gba", "Bar.gba", "Both.gba", "New.gba", "Q [!].gba", ".media", "map.txt",
									   "Disc Game", "line\nbreak.gba", NULL});
	add_names(&recv_x, (const char*[]){"both.gba", NULL});
	add_names(&recv_sib, (const char*[]){"foo.gba", "Bar.gba", "BOTH.gba", "q [!].gba", ".media", "map.txt", "disc game",
										 "line\nbreak.gba", NULL});
	assert(sync_sibling_excludes(gba, &sender, &recv_x, &recv_sib, &out) == 4);
	// In a sibling but not in X: left out. In X too (Both): synced as before.
	// Never hidden entries (art, map.txt), never a name that can't be a line.
	assert(!strcmp(out.items[0], "/Game Boy Advance (GBA)/Foo.gba"));
	assert(!strcmp(out.items[1], "/Game Boy Advance (GBA)/Bar.gba"));
	assert(!strcmp(out.items[2], "/Game Boy Advance (GBA)/Q \\[!].gba"));
	assert(!strcmp(out.items[3], "/Game Boy Advance (GBA)/Disc Game"));
	sync_names_free(&out);
	// No sibling entries: nothing excluded.
	SyncNames none = {0};
	assert(sync_sibling_excludes(gba, &sender, &recv_x, &none, &out) == 0 && out.count == 0);
	sync_names_free(&sender);
	sync_names_free(&recv_x);
	sync_names_free(&recv_sib);
}

static void test_phases(void) {
	// States and saves (1-4), BIOS (5-6) and collections (7) every sync, ROMs
	// (8-9) when on.
	assert(sync_phase_count(false) == 7 && sync_phase_count(true) == 9);
	for (int p = 0; p <= 10; p++) {
		assert(sync_is_bios_phase(p) == (p == SYNC_PHASE_BIOS_PUSH || p == SYNC_PHASE_BIOS_PULL));
		assert(sync_is_roms_phase(p) == (p == SYNC_PHASE_ROMS_PUSH || p == SYNC_PHASE_ROMS_PULL));
	}
	assert(SYNC_PHASE_BIOS_PUSH == 5 && SYNC_PHASE_BIOS_PULL == 6);
	assert(SYNC_PHASE_COLLECTIONS == 7);
	assert(SYNC_PHASE_ROMS_PUSH == 8 && SYNC_PHASE_ROMS_PULL == 9);
}

static void test_bios_skip(void) {
	// rsync's lines for an older peer without [bios] (3.2.0dev and 3.4.1).
	assert(sync_line_is_unknown_module("@ERROR: Unknown module 'bios'"));
	assert(sync_line_is_unknown_module("@ERROR: Unknown module 'bios'\n"));
	assert(!sync_line_is_unknown_module("@ERROR: chdir failed"));
	assert(!sync_line_is_unknown_module("@ERROR: access denied to bios from 10.99.0.2 (10.99.0.2)"));
	assert(!sync_line_is_unknown_module("rsync error: error starting client-server protocol (code 5) at main.c(1850) [sender=3.4.1]"));
	assert(!sync_line_is_unknown_module(""));

	// An older peer: exit 5 with the unknown-module message, the sync goes on.
	assert(sync_phase_skippable(SYNC_PHASE_BIOS_PUSH, 5, true));
	assert(sync_phase_skippable(SYNC_PHASE_BIOS_PULL, 5, true));
	assert(sync_phase_skippable(SYNC_PHASE_COLLECTIONS, 5, true));
	// Any other exit 5 (chdir failed, max connections) fails the phase.
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PUSH, 5, false));
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PULL, 5, false));
	assert(!sync_phase_skippable(SYNC_PHASE_COLLECTIONS, 5, false));
	// Any other failure of a BIOS phase fails the sync, as other phases do.
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PUSH, 0, false));
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PUSH, 0, true));
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PUSH, 23, true));
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PULL, 10, true));
	assert(!sync_phase_skippable(SYNC_PHASE_BIOS_PULL, -1, true));
	assert(!sync_phase_skippable(SYNC_PHASE_COLLECTIONS, 0, true));
	assert(!sync_phase_skippable(SYNC_PHASE_COLLECTIONS, 23, true));
	assert(!sync_phase_skippable(SYNC_PHASE_COLLECTIONS, -1, true));
	// Exit 5 elsewhere is a failure.
	for (int p = 1; p <= 4; p++)
		assert(!sync_phase_skippable(p, 5, true));
	assert(!sync_phase_skippable(SYNC_PHASE_ROMS_PUSH, 5, true));
	assert(!sync_phase_skippable(SYNC_PHASE_ROMS_PULL, 5, true));
}

// A list from a NULL-terminated array.
static SyncNames names_of(const char* const* items) {
	SyncNames l = {0};
	add_names(&l, items);
	return l;
}

static bool names_are(const SyncNames* l, const char* const* items) {
	int n = 0;
	while (items[n])
		n++;
	if (l->count != n)
		return false;
	for (int i = 0; i < n; i++)
		if (strcmp(l->items[i], items[i]))
			return false;
	return true;
}

static SyncNames lines_of(const char* text) {
	SyncNames l = {0};
	assert(sync_text_lines(text, strlen(text), &l));
	return l;
}

static void test_collection_names(void) {
	assert(sync_is_collection_name("Favorites.txt"));
	assert(sync_is_collection_name("RPG (old).txt"));
	assert(sync_is_collection_name("Pok\xc3\xa9mon.txt"));
	// The alias map, hidden and junk files, other extensions.
	assert(!sync_is_collection_name("map.txt"));
	assert(!sync_is_collection_name("Map.txt"));
	assert(!sync_is_collection_name("mAP.txt"));
	assert(!sync_is_collection_name("._Favorites.txt"));
	assert(!sync_is_collection_name(".hidden.txt"));
	assert(!sync_is_collection_name("Favorites.txt.tmp"));
	assert(!sync_is_collection_name("Favorites.txt.disabled"));
	// The launcher matches the extension in any case (suffixMatch).
	assert(sync_is_collection_name("Favorites.TXT") && sync_is_collection_name("Favorites.Txt"));
	assert(!sync_is_collection_name("MAP.TXT"));
	assert(!sync_is_collection_name("Favorites"));
	assert(!sync_is_collection_name(".txt"));
	assert(!sync_is_collection_name(""));
	assert(!sync_is_collection_name("a/b.txt"));
}

static void test_text_lines(void) {
	SyncNames l = lines_of("/Roms/A (GBA)/a.gba\n/Roms/B (GB)/b.gb\n");
	assert(names_are(&l, (const char*[]){"/Roms/A (GBA)/a.gba", "/Roms/B (GB)/b.gb", NULL}));
	sync_names_free(&l);
	// No final newline.
	l = lines_of("a\nb");
	assert(names_are(&l, (const char*[]){"a", "b", NULL}));
	sync_names_free(&l);
	// \r\n files: the \r goes.
	l = lines_of("a\r\nb\r\n");
	assert(names_are(&l, (const char*[]){"a", "b", NULL}));
	sync_names_free(&l);
	// Only one trailing \r goes; blank lines stay (they're the file's own).
	l = lines_of("a\r\r\n\nb\n");
	assert(names_are(&l, (const char*[]){"a\r", "", "b", NULL}));
	sync_names_free(&l);
	// An empty file.
	l = lines_of("");
	assert(l.count == 0);
	sync_names_free(&l);
	l = lines_of("\n");
	assert(names_are(&l, (const char*[]){"", NULL}));
	sync_names_free(&l);
}

static void test_names_find_ci(void) {
	SyncNames l = names_of((const char*[]){"Favorites.txt", "RPG.txt", "favorites.txt", NULL});
	// The first match in any case; -1 when none.
	assert(sync_names_find_ci(&l, "Favorites.txt") == 0);
	assert(sync_names_find_ci(&l, "FAVORITES.TXT") == 0);
	assert(sync_names_find_ci(&l, "rpg.txt") == 1);
	assert(sync_names_find_ci(&l, "Puzzle.txt") == -1);
	assert(sync_names_find_ci(&l, "Favorites") == -1);
	SyncNames none = {0};
	assert(sync_names_find_ci(&none, "a") == -1);
	sync_names_free(&l);
}

static void test_text_is_lines(void) {
	assert(sync_text_is_lines("", 0));
	assert(sync_text_is_lines("/a\n/b\r\n", 7));
	// An embedded NUL: a line can't be kept whole.
	assert(!sync_text_is_lines("/a\0b\n", 5));
	assert(!sync_text_is_lines("\0", 1));
	// Only the given length counts.
	assert(sync_text_is_lines("/a\0", 2));
}

static FILE* file_of(size_t n, char fill) {
	FILE* fp = tmpfile();
	assert(fp);
	for (size_t i = 0; i < n; i++)
		fputc(fill, fp);
	rewind(fp);
	return fp;
}

static void test_read_capped(void) {
	char* buf;
	size_t len;
	// Empty file: an empty, terminated buffer.
	FILE* fp = file_of(0, 'a');
	assert(sync_read_capped(fp, 16, &buf, &len) == 0 && len == 0 && buf && buf[0] == '\0');
	free(buf);
	fclose(fp);
	// Exactly the cap, spanning several read chunks and buffer growths.
	fp = file_of(20000, 'x');
	assert(sync_read_capped(fp, 20000, &buf, &len) == 0 && len == 20000);
	assert(buf[0] == 'x' && buf[19999] == 'x' && buf[20000] == '\0');
	free(buf);
	fclose(fp);
	// One byte over: refused, nothing kept.
	fp = file_of(20001, 'x');
	assert(sync_read_capped(fp, 20000, &buf, &len) == 1 && buf == NULL && len == 0);
	fclose(fp);
	// A collection over the real cap is refused too.
	fp = file_of(SYNC_COLLECTION_MAX_BYTES + 1, '/');
	assert(sync_read_capped(fp, SYNC_COLLECTION_MAX_BYTES, &buf, &len) == 1 && buf == NULL);
	fclose(fp);
}

static void test_merge_lines(void) {
	SyncNames out = {0};
	// Order kept, the other side's lines this side lacks appended in its order.
	SyncNames mine = names_of((const char*[]){"/a", "/b", "/c", NULL});
	SyncNames theirs = names_of((const char*[]){"/d", "/b", "/e", NULL});
	assert(sync_merge_lines(&mine, &theirs, &out) == 2);
	assert(names_are(&out, (const char*[]){"/a", "/b", "/c", "/d", "/e", NULL}));
	sync_names_free(&out);
	// And the peer's version.
	assert(sync_merge_lines(&theirs, &mine, &out) == 2);
	assert(names_are(&out, (const char*[]){"/d", "/b", "/e", "/a", "/c", NULL}));
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);

	// Nothing new: unchanged (0 appended).
	mine = names_of((const char*[]){"/a", "/b", NULL});
	theirs = names_of((const char*[]){"/b", "/a", NULL});
	assert(sync_merge_lines(&mine, &theirs, &out) == 0);
	assert(names_are(&out, (const char*[]){"/a", "/b", NULL}));
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);

	// Duplicates: this side's own stay; a new line is added once. Blank lines
	// (empty or only spaces) are never added; this side's own stay.
	mine = names_of((const char*[]){"/a", "/a", "", NULL});
	theirs = names_of((const char*[]){"", "/x", "  ", "/x", "/a", "\t", "/y", NULL});
	assert(sync_merge_lines(&mine, &theirs, &out) == 2);
	assert(names_are(&out, (const char*[]){"/a", "/a", "", "/x", "/y", NULL}));
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);

	// \r\n against \n files: equal lines once the \r is trimmed.
	mine = lines_of("/a\r\n/b\r\n");
	theirs = lines_of("/b\n/c\n");
	assert(sync_merge_lines(&mine, &theirs, &out) == 1);
	assert(names_are(&out, (const char*[]){"/a", "/b", "/c", NULL}));
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);

	// A collection only on one side (or an empty file): the other's lines.
	SyncNames none = {0};
	theirs = names_of((const char*[]){"/a", "", "/b", "/a", NULL});
	assert(sync_merge_lines(&none, &theirs, &out) == 2);
	assert(names_are(&out, (const char*[]){"/a", "/b", NULL}));
	sync_names_free(&out);
	assert(sync_merge_lines(&theirs, &none, &out) == 0);
	assert(names_are(&out, (const char*[]){"/a", "", "/b", "/a", NULL}));
	sync_names_free(&out);
	assert(sync_merge_lines(&none, &none, &out) == 0 && out.count == 0);
	sync_names_free(&out);
	sync_names_free(&theirs);

	// Case and spaces matter: exact lines.
	mine = names_of((const char*[]){"/Roms/a.gba", NULL});
	theirs = names_of((const char*[]){"/roms/a.gba", "/Roms/a.gba ", NULL});
	assert(sync_merge_lines(&mine, &theirs, &out) == 2);
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);

	// Very long lines survive whole.
	static char longline[70000];
	memset(longline, 'x', sizeof(longline) - 1);
	longline[0] = '/';
	static char text[sizeof(longline) + 8];
	snprintf(text, sizeof(text), "%s\r\n/b\n", longline);
	theirs = lines_of(text);
	assert(theirs.count == 2 && strlen(theirs.items[0]) == sizeof(longline) - 1);
	mine = names_of((const char*[]){"/b", NULL});
	assert(sync_merge_lines(&mine, &theirs, &out) == 1);
	assert(out.count == 2 && !strcmp(out.items[1], longline));
	sync_names_free(&out);
	sync_names_free(&mine);
	sync_names_free(&theirs);
}

static void test_progress2(void) {
	int xfr = -1, done = -1, total = -1;
	assert(sync_parse_progress2("  1,234,567  42%  1.2MB/s  0:00:03 (xfr#3, to-chk=7/10)", &xfr, &done, &total) ==
		   (SYNC_PROGRESS_XFR | SYNC_PROGRESS_CHK));
	assert(xfr == 3 && done == 3 && total == 10);

	// older rsync: to-check=
	xfr = done = total = -1;
	assert(sync_parse_progress2("  100%  (xfr#12, to-check=0/12)", &xfr, &done, &total) ==
		   (SYNC_PROGRESS_XFR | SYNC_PROGRESS_CHK));
	assert(xfr == 12 && done == 12 && total == 12);

	// scanning: to-chk only (ir-chk lines say nothing)
	xfr = done = total = -1;
	assert(sync_parse_progress2("  0   0%  0.00kB/s  0:00:00 (xfr#0, ir-chk=1000/1200)", &xfr, &done, &total) ==
		   SYNC_PROGRESS_XFR);
	assert(xfr == 0 && done == -1 && total == -1);

	// a zero total is not progress; outputs not reported stay as they were
	assert(sync_parse_progress2("(to-chk=0/0)", &xfr, &done, &total) == 0);
	assert(done == -1 && total == -1);
	assert(sync_parse_progress2("sending incremental file list", &xfr, &done, &total) == 0);
	assert(sync_parse_progress2("xfr#", &xfr, &done, &total) == 0);
	assert(sync_parse_progress2("to-chk=x/5", &xfr, &done, &total) == 0);
	assert(xfr == 0);
}

static void test_read_line_cr(void) {
	FILE* fp = tmpfile();
	assert(fp);
	fputs("\r\nfirst\r  50%\r 100%\nlast line\n\n\nabcdefghij", fp);
	rewind(fp);
	char buf[8];
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "first")); // leading breaks skipped
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "  50%"));
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, " 100%"));
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "last li")); // cut at size - 1
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "ne"));		// the rest of it
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "abcdefg")); // empty lines skipped
	assert(sync_read_line_cr(buf, sizeof(buf), fp) && !strcmp(buf, "hij"));		// last line, no newline
	assert(sync_read_line_cr(buf, sizeof(buf), fp) == NULL);
	fclose(fp);

	fp = tmpfile();
	assert(fp);
	fputs("\n\r\n", fp);
	rewind(fp);
	assert(sync_read_line_cr(buf, sizeof(buf), fp) == NULL); // only breaks: nothing
	fclose(fp);
}

static void test_tail_line(void) {
	char path[] = "/tmp/nx_test_sync_tail_XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	FILE* w = fdopen(fd, "w");
	FILE* r = fopen(path, "r");
	assert(w && r);
	char buf[64];
	assert(sync_tail_line(buf, sizeof(buf), r) == NULL);
	fputs("one\ntwo\n", w);
	fflush(w);
	assert(sync_tail_line(buf, sizeof(buf), r) && !strcmp(buf, "one\n"));
	assert(sync_tail_line(buf, sizeof(buf), r) && !strcmp(buf, "two\n"));
	assert(sync_tail_line(buf, sizeof(buf), r) == NULL);
	fputs("three\n", w);
	fflush(w);
	assert(sync_tail_line(buf, sizeof(buf), r) && !strcmp(buf, "three\n"));
	fclose(w);
	fclose(r);
	remove(path);
}

#define L(...) ((const char* const[]){__VA_ARGS__, NULL})
#define NO_LINES ((const char* const[]){NULL})

static void expect_names(SyncNames* got, const char* const* want) {
	int n = 0;
	for (; want[n]; n++)
		assert(n < got->count && !strcmp(got->items[n], want[n]));
	assert(n == got->count);
	sync_names_free(got);
}

static void test_map_names(void) {
	assert(sync_is_map_name("map.txt") && sync_is_map_name("MAP.TXT") && sync_is_map_name("Map.txt"));
	assert(!sync_is_map_name("map.txt.bak") && !sync_is_map_name("xmap.txt") && !sync_is_map_name(""));
	assert(sync_is_ports_folder("Ports (PORTS)") && sync_is_ports_folder("1) My Ports (PORTS)"));
	assert(!sync_is_ports_folder("Ports") && !sync_is_ports_folder("PlayStation (PS)") &&
		   !sync_is_ports_folder("Ports (PORTS2)"));
	SyncNames folders = names_of(L("Ports (PORTS)", "GB (GB)", "B (PORTS)")), out = {0};
	assert(sync_ports_folders(&folders, &out) && sync_ports_folders(&folders, &out)); // both sides' folders
	expect_names(&out, L("Ports (PORTS)", "B (PORTS)"));
	sync_names_free(&folders);
}

static void check_map_merge(const char* const* newer, const char* const* older, int added, const char* const* want) {
	SyncNames n = names_of(newer), o = names_of(older), out = {0};
	assert(sync_map_merge(&n, &o, &out) == added);
	expect_names(&out, want);
	sync_names_free(&n);
	sync_names_free(&o);
}

static void test_map_merge(void) {
	// No clash: both keep all their names.
	check_map_merge(L("a.gba\tAlpha"), L("b.gba\tBeta"), 1, L("a.gba\tAlpha", "b.gba\tBeta"));
	// Both renamed one game: the newer file's line only.
	check_map_merge(L("a.gba\tNew", "c.gba\tC"), L("a.gba\tOld", "b.gba\tB"), 1,
					L("a.gba\tNew", "c.gba\tC", "b.gba\tB"));
	// A key that begins like another is a different key.
	check_map_merge(L("a.gba2\tX"), L("a.gba\tY"), 1, L("a.gba2\tX", "a.gba\tY"));
	// Twice in newer: kept as it is. Twice in older: the first line.
	check_map_merge(L("a\t1", "a\t2"), L("a\t3"), 0, L("a\t1", "a\t2"));
	check_map_merge(L("x\tX"), L("a\t1", "a\t2"), 1, L("x\tX", "a\t1"));
	// Lines without a key: newer's stay, older's are not added.
	check_map_merge(L("note", "", "a\tA"), L("other note", "", "\tno key", "b\tB"), 1,
					L("note", "", "a\tA", "b\tB"));
	// The key ends at the first tab; the rest of the line travels whole.
	check_map_merge(L("a\tA\tx"), L("a\tA\ty", "b\tB\tz"), 1, L("a\tA\tx", "b\tB\tz"));
	// A blank name names nothing: newer's hides no line of older's, older's is
	// not added.
	check_map_merge(L("a\t", "b\t  ", "c\t\tx"), L("a\tA", "b\tB", "c\tC"), 3,
					L("a\t", "b\t  ", "c\t\tx", "a\tA", "b\tB", "c\tC"));
	check_map_merge(L("x\tX"), L("a\t", "b\t  ", "c\t\tx", "a\tA"), 1, L("x\tX", "a\tA"));
	check_map_merge(NO_LINES, L("a\tA"), 1, L("a\tA"));
	check_map_merge(L("a\tA"), NO_LINES, 0, L("a\tA"));
}

static void test_lines_equal(void) {
	SyncNames a = names_of(L("x", "y")), b = names_of(L("x", "y")), c = names_of(L("x", "z")), d = names_of(L("x"));
	assert(sync_lines_equal(&a, &b) && !sync_lines_equal(&a, &c) && !sync_lines_equal(&a, &d) &&
		   !sync_lines_equal(&d, &a));
	sync_names_free(&a);
	sync_names_free(&b);
	sync_names_free(&c);
	sync_names_free(&d);
}

#define MAP "[mM][aA][pP].[tT][xX][tT]"

static void check_map_rules(const char* const* folders, const char* const* roms, const char* const* pull) {
	SyncNames ports = names_of(folders), out = {0};
	assert(sync_roms_map_rules(&ports, &out) == 0);
	expect_names(&out, roms);
	assert(sync_maps_pull_rules(&ports, &out) == 0);
	expect_names(&out, pull);
	sync_names_free(&ports);
}

static void test_map_rules(void) {
	check_map_rules(NO_LINES, L("- " MAP), L("- /*/.media/", "+ */", "+ " MAP, "- *"));
	check_map_rules(L("Ports (PORTS)"),
					L("+ /Ports (PORTS)/*/" MAP, "+ /Ports (PORTS)/*/**/" MAP, "- " MAP),
					L("- /*/.media/", "- /Ports (PORTS)/*/", "+ */", "+ " MAP, "- *"));
	check_map_rules(L("A (PORTS)", "B (PORTS)"),
					L("+ /A (PORTS)/*/" MAP, "+ /B (PORTS)/*/" MAP, "+ /A (PORTS)/*/**/" MAP,
					  "+ /B (PORTS)/*/**/" MAP, "- " MAP),
					L("- /*/.media/", "- /A (PORTS)/*/", "- /B (PORTS)/*/", "+ */", "+ " MAP, "- *"));
	// Made literal, also a lone backslash: the rule itself holds a wildcard.
	check_map_rules(L("[x]* (PORTS)", "a\\b (PORTS)", "line\nbreak (PORTS)"),
					L("+ /\\[x]\\* (PORTS)/*/" MAP, "+ /a\\\\b (PORTS)/*/" MAP, "+ /\\[x]\\* (PORTS)/*/**/" MAP,
					  "+ /a\\\\b (PORTS)/*/**/" MAP, "- " MAP),
					L("- /*/.media/", "- /\\[x]\\* (PORTS)/*/", "- /a\\\\b (PORTS)/*/", "+ */", "+ " MAP, "- *"));
}

static void test_itemize(void) {
	char name[64];
	assert(sync_itemize_replaced("<f..t...... GBA/Game's save.srm", name, sizeof(name)) &&
		   !strcmp(name, "GBA/Game's save.srm"));
	assert(sync_itemize_replaced("<f.st...... two\\#012lines.srm", name, sizeof(name)) &&
		   !strcmp(name, "two\nlines.srm"));
	assert(sync_itemize_replaced("<f.st...... a\\#99\\b \\#134#012", name, sizeof(name)) &&
		   !strcmp(name, "a\\#99\\b \\#012"));
	assert(!sync_itemize_replaced("<f+++++++++ GBA/new.srm", name, sizeof(name)));
	assert(!sync_itemize_replaced("cd+++++++++ GBA/", name, sizeof(name)));
	assert(!sync_itemize_replaced(".d..t...... GBA/", name, sizeof(name)));
	assert(!sync_itemize_replaced(".f..t...... GBA/a.srm", name, sizeof(name)));
	assert(!sync_itemize_replaced(">f..t...... GBA/a.srm", name, sizeof(name)));
	assert(!sync_itemize_replaced("", name, sizeof(name)));
	assert(!sync_itemize_replaced("<f..t......", name, sizeof(name)));
	assert(!sync_itemize_replaced("<f..t...... ", name, sizeof(name)));
	assert(!sync_itemize_replaced("rsync error: some files", name, sizeof(name)));
	assert(!sync_itemize_replaced("<f..t...... abcd", name, 4));
	assert(sync_itemize_replaced("<f..t...... abc", name, 4) && !strcmp(name, "abc"));
}

static void test_clock(void) {
	assert(sync_clock_is_set(SYNC_CLOCK_FLOOR) && !sync_clock_is_set(SYNC_CLOCK_FLOOR - 1) && !sync_clock_is_set(0));
	time_t floor = SYNC_CLOCK_FLOOR;
	struct tm* utc = gmtime(&floor);
	assert(utc->tm_year == 126 && utc->tm_mon == 11 && utc->tm_mday == 1 && utc->tm_hour == 0);
	char buf[160];
	struct tm t = {.tm_year = 126, .tm_mon = 11, .tm_mday = 26, .tm_hour = 19, .tm_min = 49};
	int n = sync_clock_text(buf, sizeof(buf), &t, true);
	assert(n == (int)strlen(buf) && !strcmp(buf, "Time here: 26 Dec 2026, 19:49\nThe save with the later time wins."));
	struct tm old = {.tm_year = 70, .tm_mon = 0, .tm_mday = 1, .tm_hour = 8, .tm_min = 3};
	n = sync_clock_text(buf, sizeof(buf), &old, false);
	assert(n == (int)strlen(buf) && !strcmp(buf, "Time here: 1 Jan 1970, 08:03\n"
												 "This clock is not set: an older save can\n"
												 "replace a newer one. Set the date first."));
	// Each line fits the Brick's screen at the small font.
	for (char* line = strtok(buf, "\n"); line; line = strtok(NULL, "\n"))
		assert(strlen(line) <= 40);
	assert(sync_clock_text(buf, 20, &t, true) == -1);
}

static void test_backup_sessions(void) {
	long long sizes[] = {50, 30, 20, 200};
	assert(sync_backup_prune_count(sizes, 4, 300) == 0);
	assert(sync_backup_prune_count(sizes, 4, 299) == 1);
	assert(sync_backup_prune_count(sizes, 4, 220) == 2);
	assert(sync_backup_prune_count(sizes, 4, 10) == 3); // the newest stays, over the limit alone
	assert(sync_backup_prune_count(sizes, 1, 10) == 0 && sync_backup_prune_count(sizes, 0, 10) == 0);

	struct tm t = {.tm_year = 126, .tm_mon = 11, .tm_mday = 26, .tm_hour = 19, .tm_min = 49};
	char buf[64];
	assert(sync_backup_session_name(buf, sizeof(buf), 7, &t) == 20 && !strcmp(buf, "0007_2026-12-26_1949"));
	assert(sync_backup_session_number(buf) == 7);
	assert(sync_backup_session_name(buf, sizeof(buf), 12345, &t) > 0 && sync_backup_session_number(buf) == 12345);
	assert(sync_backup_session_name(buf, 10, 7, &t) == -1);
	const char* const other[] = {"", "7", "0007", "0007_", "007_2026-12-26_1949", "0007_2026-12-26_1949x",
								 "0007_2026-12-26", "x0007_2026-12-26_1949", "0007_my own saves", "9999999999_2026-12-26_1949"};
	for (size_t i = 0; i < sizeof(other) / sizeof(*other); i++)
		assert(sync_backup_session_number(other[i]) == -1);
}

static void test_daemon_log_shown(void) {
	char send[] = "send GBA-gpsp/Pokemon - Emerald.state (425984 bytes)";
	assert(strcmp(sync_daemon_log_shown(send), "GBA-gpsp/Pokemon - Emerald.state") == 0);
	char recv[] = "recv PSP/Game (USA) (v1.01).srm (512 bytes)";
	assert(strcmp(sync_daemon_log_shown(recv), "PSP/Game (USA) (v1.01).srm") == 0);
	char no_tail[] = "send Castlevania.txt";
	assert(strcmp(sync_daemon_log_shown(no_tail), "Castlevania.txt") == 0);
	char paren[] = "recv GB/Game (USA)";
	assert(strcmp(sync_daemon_log_shown(paren), "GB/Game (USA)") == 0);

	char err[] = "rsync error: error in file IO (code 11) at receiver.c(380) [receiver=3.4.1]";
	assert(sync_daemon_log_shown(err) == err);
	char cause[] = "rsync: [receiver] mkstemp \"/mnt/SDCARD/Saves/GB/.x.srm.a1B2\" failed: Permission denied (13)";
	assert(sync_daemon_log_shown(cause) == cause);
	char module[] = "@ERROR: Unknown module 'bios'";
	assert(sync_daemon_log_shown(module) == module);
	char denied[] = "rsync denied on module saves from UNDETERMINED (192.168.1.99)";
	assert(sync_daemon_log_shown(denied) == denied);
	char full[] = "rsync: [receiver] write failed on \"/mnt/SDCARD/Saves/x\": No space left on device (28)";
	assert(strcmp(sync_daemon_log_shown(full), "ERROR: SD card is full") == 0);

	// A listing of a folder that isn't there (the client asks to find out): no rows.
	char probe[] = "rsync: [sender] change_dir \"/Game Boy (GB)\" (in roms) failed: No such file or directory (2)";
	assert(sync_daemon_log_shown(probe) == NULL);
	char partial[] = "rsync error: some files/attrs were not transferred (see previous errors) (code 23) at main.c(1338) "
					 "[sender=3.4.1]";
	assert(sync_daemon_log_shown(partial) == NULL);

	char chatter[][96] = {
		"connect from UNDETERMINED (192.168.1.13)",
		"rsync allowed access on module roms from UNDETERMINED (192.168.1.13)",
		"rsync on bios/PSP/ from UNDETERMINED (192.168.1.13)",
		"rsync to saves/ from UNDETERMINED (192.168.1.13)",
		"building file list",
		"sent 1234 bytes  received 56 bytes  total size 7890",
		"send ",
		"rsync on roms/TERROR: The Game (X)/ from UNDETERMINED (192.168.1.13)",
	};
	for (size_t i = 0; i < sizeof(chatter) / sizeof(chatter[0]); i++)
		assert(sync_daemon_log_shown(chatter[i]) == NULL);
}

int main(void) {
	// BIOS never carries Dreamcast memory cards (they live in Saves/DC*).
	assert(!strcmp(SYNC_BIOS_EXCLUDE_PATTERN, "vmu_save_*.bin"));
	assert(strstr(SYNC_BIOS_ARGS, "--exclude='vmu_save_*.bin'") != NULL);
	assert(strstr(SYNC_BIOS_ARGS, "--ignore-existing") != NULL);

	test_parse_flags();
	test_parse_rejects();
	test_format_roundtrip();
	test_msg_kind();
	test_confirm_text();
	test_roles();
	test_cable_net();
	test_filter_strings();
	test_console_display();
	test_siblings();
	test_list_line();
	test_escape_pattern();
	test_game_name();
	test_names();
	test_sibling_excludes();
	test_phases();
	test_bios_skip();
	test_collection_names();
	test_text_lines();
	test_merge_lines();
	test_names_find_ci();
	test_text_is_lines();
	test_read_capped();
	test_progress2();
	test_read_line_cr();
	test_tail_line();
	test_daemon_log_shown();
	test_map_names();
	test_map_merge();
	test_lines_equal();
	test_map_rules();
	test_itemize();
	test_clock();
	test_backup_sessions();
	printf("sync_proto: all tests passed\n");
	return 0;
}
