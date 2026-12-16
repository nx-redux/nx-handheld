// The name line under Home's top row (nextui/home_name.h): why the selection is on Home, the List's reason
// tags, its console, and how the name and its facts share one line.
#include "../../nextui/home_name.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define NOW 1800000000LL
#define D 86400LL

static void reason_is(HomeNameIn in, long long now, const char* want) {
	char out[96];
	HomeName_reason(&in, now, out, sizeof(out));
	if (strcmp(out, want) != 0) {
		printf("kind %d: got \"%s\", want \"%s\"\n", in.kind, out, want);
		assert(0);
	}
}

static void reasons(void) {
	reason_is((HomeNameIn){.kind = HOMENAME_CONTINUE}, NOW, "Continue playing");
	reason_is((HomeNameIn){.kind = HOMENAME_PIN}, NOW, "Pinned");
	reason_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 12720, .time_shown = true}, NOW,
			  "Most played \xc2\xb7 3h 32m");
	reason_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 12720}, NOW, "Most played");
	reason_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 0, .time_shown = true}, NOW, "Most played");
	reason_is((HomeNameIn){.kind = HOMENAME_NOT_STARTED}, NOW, "Not started yet");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 21 * D + 100, .time_shown = true}, NOW,
			  "Last played 2 weeks ago");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 45 * D, .time_shown = true}, NOW,
			  "Last played last month");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 400 * D, .time_shown = true}, NOW,
			  "Last played last year");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 45 * D}, NOW, "Pick up again");
	reason_is((HomeNameIn){.kind = HOMENAME_MONTH, .days_played = 2, .days_so_far = 9}, NOW, "Played on 2 of 9 days");
	reason_is((HomeNameIn){.kind = HOMENAME_MONTH, .days_played = 0, .days_so_far = 0}, NOW, "");
	reason_is((HomeNameIn){.kind = HOMENAME_MOST_CARD}, NOW, "Most played this month");
	reason_is((HomeNameIn){.kind = HOMENAME_TOOL}, NOW, "Pinned tool");
	reason_is((HomeNameIn){.kind = HOMENAME_MORE_TOOLS, .count = 3}, NOW, "3 more");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK, .count = 76}, NOW, "76 games ready");
	reason_is((HomeNameIn){.kind = HOMENAME_PICK, .count = -1}, NOW, "");
}

static void tag_is(HomeNameIn in, const char* want) {
	char out[96];
	HomeName_tag(&in, NOW, out, sizeof(out));
	if (strcmp(out, want) != 0) {
		printf("tag kind %d: got \"%s\", want \"%s\"\n", in.kind, out, want);
		assert(0);
	}
}

// The List's reason tags: the time when shown, else the shelf's words.
static void tags(void) {
	tag_is((HomeNameIn){.kind = HOMENAME_CONTINUE}, "Continue");
	tag_is((HomeNameIn){.kind = HOMENAME_PIN}, "");
	tag_is((HomeNameIn){.kind = HOMENAME_PICK, .count = 76}, "");
	tag_is((HomeNameIn){.kind = HOMENAME_NOT_STARTED}, "Not started");
	tag_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 12720, .time_shown = true}, "3h 32m");
	tag_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 12720}, "Most played");
	tag_is((HomeNameIn){.kind = HOMENAME_MOST_PLAYED, .seconds = 0, .time_shown = true}, "Most played");
	tag_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 21 * D, .time_shown = true}, "3 weeks ago");
	tag_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 45 * D, .time_shown = true}, "Last month");
	tag_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = 0, .time_shown = true}, "Pick up again");
	tag_is((HomeNameIn){.kind = HOMENAME_PICK_UP, .last = NOW - 21 * D}, "Pick up again");
	tag_is((HomeNameIn){.kind = HOMENAME_MONTH, .days_played = 2, .days_so_far = 9}, "");
	tag_is((HomeNameIn){.kind = HOMENAME_MOST_CARD}, "");
	tag_is((HomeNameIn){.kind = HOMENAME_TOOL}, "");
	tag_is((HomeNameIn){.kind = HOMENAME_MORE_TOOLS, .count = 3}, "");
}

static void console_is(const char* path, const char* root, bool ok, const char* want) {
	char out[64] = "junk";
	bool got = HomeName_console(path, root, out, sizeof(out));
	if (got != ok || strcmp(out, want) != 0) {
		printf("%s: %d \"%s\" (want %d \"%s\")\n", path, got, out, ok, want);
		assert(0);
	}
}

static void console(void) {
	console_is("/m/Roms/Game Boy Advance (GBA)/Advance Wars.gba", "/m/Roms", true, "Game Boy Advance");
	console_is("/m/Roms/01) Sony PlayStation (PS)/FF7 (Disc 1)/FF7.m3u", "/m/Roms", true, "Sony PlayStation");
	console_is("/m/Tools/x.pak", "/m/Roms", false, "");
	console_is("/m/RomsX/a.gb", "/m/Roms", false, "");
	console_is("/m/Roms/a.gb", "/m/Roms", false, ""); // no console folder
}

static void fit_is(int name_want, int sep_w, int full_w, int short_w, int room, int name_w, bool whole, int facts_w) {
	HomeNameFit f = HomeName_fit(name_want, sep_w, full_w, short_w, room);
	if (f.name_w != name_w || f.whole != whole || f.facts_w != facts_w) {
		printf("fit(%d, %d, %d, %d, %d): %d %d %d\n", name_want, sep_w, full_w, short_w, room, f.name_w, f.whole,
			   f.facts_w);
		assert(0);
	}
}

static void fit(void) {
	fit_is(300, 30, 400, 150, 1000, 300, true, 400); // all fits
	fit_is(400, 30, 300, 150, 600, 300, false, 150); // the name to half the room, the reason alone after it
	fit_is(900, 30, 100, 60, 600, 470, true, 100);	 // the name gives the facts their room
	fit_is(200, 30, 0, 0, 1000, 200, true, 0);		 // no facts
	fit_is(900, 30, 0, 0, 600, 600, true, 0);		 // no facts: the name up to the room
	fit_is(400, 30, 500, 400, 600, 300, false, 270); // the reason alone, ellipsized to what is left
}

int main(void) {
	reasons();
	tags();
	console();
	fit();
	printf("test_home_name: ok\n");
	return 0;
}
