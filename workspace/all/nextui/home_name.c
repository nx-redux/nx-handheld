#include "home_name.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "gameinfo_text.h"

static void clear(char* out, size_t size) {
	if (size)
		out[0] = '\0';
}

void HomeName_reason(const HomeNameIn* in, long long now, char* out, size_t size) {
	char text[64];
	clear(out, size);
	switch (in->kind) {
	case HOMENAME_CONTINUE:
		snprintf(out, size, "Continue playing");
		break;
	case HOMENAME_PICK:
		if (in->count >= 0) {
			GameInfo_gamesLabel(in->count, text, sizeof(text));
			snprintf(out, size, "%s ready", text);
		}
		break;
	case HOMENAME_PIN:
		snprintf(out, size, "Pinned");
		break;
	case HOMENAME_MOST_PLAYED:
		if (in->time_shown && in->seconds > 0) {
			GameInfo_durationText(in->seconds, text, sizeof(text));
			snprintf(out, size, "Most played" HOMENAME_SEP "%s", text);
		} else
			snprintf(out, size, "Most played");
		break;
	case HOMENAME_NOT_STARTED:
		snprintf(out, size, "Not started yet");
		break;
	case HOMENAME_PICK_UP:
		if (in->time_shown && in->last > 0) {
			GameInfo_whenText((time_t)now, (time_t)in->last, text, sizeof(text));
			text[0] = (char)tolower((unsigned char)text[0]); // mid-sentence: "Last played last month"
			snprintf(out, size, "Last played %s", text);
		} else
			snprintf(out, size, "Pick up again");
		break;
	case HOMENAME_MONTH:
		if (in->days_so_far > 0)
			snprintf(out, size, "Played on %d of %d days", in->days_played, in->days_so_far);
		break;
	case HOMENAME_MOST_CARD:
		snprintf(out, size, "Most played this month");
		break;
	case HOMENAME_TOOL:
		snprintf(out, size, "Pinned tool");
		break;
	case HOMENAME_MORE_TOOLS:
		snprintf(out, size, "%d more", in->count);
		break;
	}
}

void HomeName_tag(const HomeNameIn* in, long long now, char* out, size_t size) {
	clear(out, size);
	switch (in->kind) {
	case HOMENAME_CONTINUE:
		snprintf(out, size, "Continue");
		break;
	case HOMENAME_NOT_STARTED:
		snprintf(out, size, "Not started");
		break;
	// the time says why on its own; hidden, the shelf's name still does
	case HOMENAME_MOST_PLAYED:
		if (in->time_shown && in->seconds > 0)
			GameInfo_durationText(in->seconds, out, size);
		else
			snprintf(out, size, "Most played");
		break;
	case HOMENAME_PICK_UP:
		if (in->time_shown && in->last > 0)
			GameInfo_whenText((time_t)now, (time_t)in->last, out, size);
		else
			snprintf(out, size, "Pick up again");
		break;
	default:
		break;
	}
}

static void trimRight(char* s) {
	size_t n = strlen(s);
	while (n > 0 && s[n - 1] == ' ')
		s[--n] = '\0';
}

bool HomeName_console(const char* rom_path, const char* roms_root, char* out, size_t size) {
	clear(out, size);
	size_t root = strlen(roms_root);
	if (strncmp(rom_path, roms_root, root) != 0 || rom_path[root] != '/')
		return false;
	const char* folder = rom_path + root + 1;
	const char* slash = strchr(folder, '/');
	if (!slash || slash == folder) // a game straight in the roms folder has no console
		return false;

	char name[256];
	snprintf(name, sizeof(name), "%.*s", (int)(slash - folder), folder);
	// the folder's sort prefix ("01) "), only there to order the consoles
	const char* start = name;
	const char* p = name;
	while (isdigit((unsigned char)*p))
		p++;
	if (p > name && *p == ')') {
		p++;
		while (*p == ' ')
			p++;
		start = p;
	}
	// its tags ("(GBA)", "[…]"), the emulator's, not the console's name
	char kept[256];
	snprintf(kept, sizeof(kept), "%s", start);
	for (;;) {
		trimRight(kept);
		size_t n = strlen(kept);
		if (n == 0)
			break;
		char close = kept[n - 1];
		if (close != ')' && close != ']')
			break;
		char* open = strrchr(kept, close == ')' ? '(' : '[');
		if (!open || open == kept)
			break;
		*open = '\0';
	}
	snprintf(out, size, "%s", kept[0] ? kept : start);
	return true;
}

HomeNameFit HomeName_fit(int name_want, int sep_w, int full_w, int short_w, int room) {
	HomeNameFit f = {name_want, true, full_w};
	if (room < 0)
		room = 0;
	if (full_w <= 0) {
		f.name_w = name_want < room ? name_want : room;
		f.facts_w = 0;
		return f;
	}
	if (name_want + sep_w + full_w <= room)
		return f;
	// the name gives way to the facts down to half the room, so a long name still reads as one
	int cap = room - sep_w - full_w;
	if (cap < room / 2)
		cap = room / 2;
	f.name_w = name_want < cap ? name_want : cap;
	int left = room - f.name_w - sep_w;
	if (full_w <= left)
		return f;
	f.whole = false;
	f.facts_w = short_w < left ? short_w : left;
	if (f.facts_w < 0)
		f.facts_w = 0;
	return f;
}
