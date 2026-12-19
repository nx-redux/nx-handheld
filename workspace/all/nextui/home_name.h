#ifndef HOME_NAME_H
#define HOME_NAME_H

// The name line under Home's top row: the selection's identity (its name, and on one line its console) and why it is
// on Home (Continue, a pin, a shelf, a card, a tool). Pure, host-tested (common/tests/test_home_name.c); the widths are
// the caller's measured px.

#include <stdbool.h>
#include <stddef.h>

#define HOMENAME_SEP " \xc2\xb7 " // " · "
#define HOMENAME_WELCOME "Welcome to NX Redux"

typedef enum { HOMENAME_CONTINUE,
			   HOMENAME_PICK,
			   HOMENAME_PIN,
			   HOMENAME_MOST_PLAYED,
			   HOMENAME_NOT_STARTED,
			   HOMENAME_PICK_UP,
			   HOMENAME_MONTH,
			   HOMENAME_MOST_CARD,
			   HOMENAME_TOOL,
			   HOMENAME_MORE_TOOLS } HomeNameKind;
typedef struct {
	HomeNameKind kind;
	int count;					  // PICK: library games (< 0 unknown); MORE_TOOLS: N
	int seconds;				  // MOST_PLAYED: total play
	long long last;				  // PICK_UP: last play
	int days_played, days_so_far; // MONTH (days_so_far 0: not computed)
	bool time_shown;			  // Layouts > Home > Info > Play time
} HomeNameIn;

// Why the item is on Home ("" when there is nothing to say).
void HomeName_reason(const HomeNameIn* in, long long now, char* out, size_t size);
// The List's reason tag for a row ("" none): CONTINUE "Continue", NOT_STARTED "Not started", MOST_PLAYED its play
// time ("3h 32m"), PICK_UP when last played ("3 weeks ago"); with time_shown false or no time, "Most played" /
// "Pick up again". Every other kind "".
void HomeName_tag(const HomeNameIn* in, long long now, char* out, size_t size);
// The console of an SD path: its first folder under roms_root, a "NN) " sort prefix and trailing (…)/[…] groups
// dropped. False ("" out) when the path is not under roms_root.
bool HomeName_console(const char* rom_path, const char* roms_root, char* out, size_t size);

typedef struct {
	int name_w;	 // the name's width (ellipsize to it)
	bool whole;	 // the facts in full (console · reason), else the reason alone
	int facts_w; // the facts' width after the separator (ellipsize to it); 0 for none
} HomeNameFit;
// One line: the name (name_want wide), then sep_w and the facts (full_w; short_w the reason alone) in room. The name
// takes name_want when all fits, else at most max(room - sep_w - full_w, room / 2); the facts whole when they fit what
// is left, else the reason alone. full_w 0: no facts and no separator (the name up to room).
HomeNameFit HomeName_fit(int name_want, int sep_w, int full_w, int short_w, int room);

#endif // HOME_NAME_H
