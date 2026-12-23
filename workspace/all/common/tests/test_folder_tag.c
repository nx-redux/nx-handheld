// Host test for folder_tag.h (Roms folder "(TAG)" parsing).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../folder_tag.h"
#include "../tz_country.h"

static const char* tag(const char* name, size_t size, int flags) {
	static char out[64];
	strcpy(out, "junk");
	bool ok = folderTag(name, out, size, flags);
	assert(ok == (out[0] != '\0'));
	return out;
}

int main(void) {
	assert(strcmp(tag("Game Boy (GB)", 16, 0), "GB") == 0);
	assert(strcmp(tag("1) Game Boy Advance (GBA)", 16, 0), "GBA") == 0); // sort prefix's ')' isn't a tag
	assert(strcmp(tag("Arcade (FBN) (MAME)", 16, 0), "MAME") == 0);		 // the last group
	assert(strcmp(tag("No Tag", 16, 0), "") == 0);
	assert(strcmp(tag("Empty ()", 16, 0), "") == 0);
	assert(strcmp(tag("Unbalanced (GB", 16, 0), "") == 0);
	assert(strcmp(tag(NULL, 16, 0), "") == 0);

	// Too long: rejected by default, cut with FOLDER_TAG_TRUNCATE.
	assert(strcmp(tag("X (ABCDEFGHIJKLMNOP)", 16, 0), "") == 0);
	assert(strcmp(tag("X (ABCDEFGHIJKLMNO)", 16, 0), "ABCDEFGHIJKLMNO") == 0); // 15 fits
	assert(strcmp(tag("X (ABCDEFGHIJKLMNOP)", 4, FOLDER_TAG_TRUNCATE), "ABC") == 0);

	// First ')' after the '(' vs the name's last ')'.
	assert(strcmp(tag("X (GB) extra)", 16, 0), "GB") == 0);
	assert(strcmp(tag("X (GB) extra)", 16, FOLDER_TAG_LAST_CLOSE), "GB) extra") == 0);
	assert(strcmp(tag("X (GB", 16, FOLDER_TAG_LAST_CLOSE), "") == 0);
	assert(strcmp(tag("A) B (", 16, FOLDER_TAG_LAST_CLOSE), "") == 0); // ')' before the '('

	char none[1] = {'x'};
	assert(!folderTag("X (GB)", none, 0, 0) && none[0] == 'x'); // zero-sized: untouched
	assert(!folderTag("X (GB)", none, 1, 0) && none[0] == '\0');

	// folderStripSortPrefix
	assert(strcmp(folderStripSortPrefix("01) Game Boy (GB)"), "Game Boy (GB)") == 0);
	assert(strcmp(folderStripSortPrefix("12)\tSNES"), "SNES") == 0);
	assert(strcmp(folderStripSortPrefix("Game Boy (GB)"), "Game Boy (GB)") == 0);
	assert(strcmp(folderStripSortPrefix(") Bad"), ") Bad") == 0);

	// folderConsoleDisplay (strict & non-strict)
	char disp[64];
	assert(folderConsoleDisplay("01) Game Boy (GB)", true, disp, sizeof(disp)) && strcmp(disp, "Game Boy") == 0);
	assert(folderConsoleDisplay("Game Boy Advance (GBA)", true, disp, sizeof(disp)) &&
		   strcmp(disp, "Game Boy Advance") == 0);
	assert(!folderConsoleDisplay("No Tag", true, disp, sizeof(disp)));
	assert(!folderConsoleDisplay("Bad (A(B))", true, disp, sizeof(disp)));
	assert(folderConsoleDisplay("02) Sega CD (SEGACD)", false, disp, sizeof(disp)) && strcmp(disp, "Sega CD") == 0);
	assert(folderConsoleDisplay("03) Favorites", false, disp, sizeof(disp)) && strcmp(disp, "Favorites") == 0);

	// folderEntryHidden (case-insensitive map.txt/.disabled, hide_patches toggle)
	assert(folderEntryHidden(".hidden", false));
	assert(folderEntryHidden("map.txt", false));
	assert(folderEntryHidden("MAP.TXT", false));
	assert(folderEntryHidden("Foo.gba.DISABLED", false));
	assert(!folderEntryHidden("patch.ips", false));
	assert(folderEntryHidden("patch.ips", true));
	assert(folderEntryHidden("patch.BPS", true));
	assert(folderEntryHidden("patch.xdelta", true));
	assert(!folderEntryHidden("Super Mario.gba", true));

	// TZ_sortCountriesHomeFirst
	TZCountry countries[4] = {
		{"United States", "US"},
		{"Japan", "JP"},
		{"Malaysia", "MY"},
		{"australia", "AU"},
	};
	TZ_sortCountriesHomeFirst(countries, 4, "my");
	assert(strcmp(countries[0].code, "MY") == 0);
	assert(strcmp(countries[1].code, "AU") == 0);
	assert(strcmp(countries[2].code, "JP") == 0);
	assert(strcmp(countries[3].code, "US") == 0);

	printf("test_folder_tag: OK\n");
	return 0;
}
