#ifndef HOME_SHELVES_MODEL_H
#define HOME_SHELVES_MODEL_H

// Home's shelves (Most played, Not started, Pick up again) under the pinned games: SDL-free, host-tested
// (common/tests/test_home_shelves_model.c). A worker reads the play log and the ROM index into each shelf's
// candidates, in order; the UI thread picks each shown shelf's games from them on every rebuild, skipping Continue,
// the pins, what an earlier shelf took and (Not started) the recents. Each candidate list is longer than its shelf by
// the most games those can take (17 for Continue and the pins, 4 per earlier shelf, the recents), so pinning a game or
// playing one never leaves a shelf short until the worker runs again.

#include <stdbool.h>
#include <stddef.h>

#include "config.h" // HOME_SHELF_*

#define HOMESHELF_MAX 4 // games a shelf shows
#define HOMESHELF_PICK_UP_DAYS 14
#define HOMESHELF_CAND_MOST 24	  // 4 + Continue and 16 pins + slack
#define HOMESHELF_CAND_PICK_UP 32 // also past Most played's 4
#define HOMESHELF_CAND_FRESH 48	  // also past the 24 recents
#define HOMESHELF_PATH 512
#define HOMESHELF_NAME 128
#define HOMESHELF_ITEMS (HOME_SHELF_COUNT * HOMESHELF_MAX)

typedef struct {
	char path[HOMESHELF_PATH]; // SD path, as the ROM index lists it
	char name[HOMESHELF_NAME]; // the index label without its console tag
	int seconds;			   // total play
	long long last;			   // last play (unix s); 0 never
} HomeShelfGame;
typedef struct {
	int games; // the library's count
	int nmost, npick, nfresh;
	HomeShelfGame most[HOMESHELF_CAND_MOST], pick[HOMESHELF_CAND_PICK_UP], fresh[HOMESHELF_CAND_FRESH];
} HomeShelfCands;
typedef struct {
	const char *path, *name;
	int seconds; // 0: not played
	long long last;
} HomeShelfRow;
typedef struct {
	int shelf; // HOME_SHELF_*
	int cand;  // index into that shelf's candidates
} HomeShelfItem;
typedef struct {
	int day;								// local yyyymmdd
	long long db_a, db_b, index_a, index_b; // game_logs.sqlite and the ROM index: (mtime, size), -1 missing
} HomeShelvesKey;

// The day's rank of a never-played game (FNV-1a of the path mixed with day, then a 32-bit finaliser).
unsigned HomeShelves_rank(const char* path, int day);
// From every library game: Most played (seconds > 0; seconds desc, name (case-insensitive), path), Pick up again
// (seconds > 0 and now - last > 14 days; seconds desc, name, path), Not started (seconds == 0; rank, path), each cut to
// its HOMESHELF_CAND_*; games = n.
void HomeShelves_candidates(const HomeShelfRow* rows, int n, long long now, int day, HomeShelfCands* out);
// The shelves' games in page order: each shown shelf takes up to HOMESHELF_MAX of its candidates, skipping exclude
// (Continue, the pins), what an earlier shelf took, and for Not started the recents. Returns the count.
int HomeShelves_pick(const HomeShelfCands* c, const char* const* exclude, int nexclude, const char* const* recent,
					 int nrecent, const bool shown[HOME_SHELF_COUNT], HomeShelfItem* out);
// The candidate an item stands for; NULL when it is out of range.
const HomeShelfGame* HomeShelves_game(const HomeShelfCands* c, HomeShelfItem it);
bool HomeShelves_keyEqual(const HomeShelvesKey* a, const HomeShelvesKey* b);
// "homeshelves 1", "key d a b c e", "games n nmost npick nfresh", then "m s last path\tname" / "p …" / "f path\tname"
// lines, "end". 0 when buf is too small.
size_t HomeShelves_format(const HomeShelvesKey* key, const HomeShelfCands* c, char* buf, size_t size);
// Any key (returned in *key): the caller decides whether it is current. False (out untouched) when malformed.
bool HomeShelves_parse(const char* text, HomeShelvesKey* key, HomeShelfCands* out);

#endif // HOME_SHELVES_MODEL_H
