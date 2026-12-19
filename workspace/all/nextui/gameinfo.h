#ifndef GAMEINFO_H
#define GAMEINFO_H

#include <stdbool.h>
#include <time.h>

#include "config.h"		   // InfoPage
#include "gameinfo_text.h" // InfoSeg
#include "play_cands.h"	   // PlayCands_visit

typedef struct {
	bool has_time;
	time_t last_played;
	int seconds;
	bool has_ra;
	int unlocked, total;
	char next[128];
} GameInfo;

// Visits the paths a game's play may be logged under, GameInfo's own lookup order (play_cands.h), checking the card
// only as far as needed. is_file: the caller knows path is not a directory (a ROM index row), so no folder game's file
// is looked for. Any thread: it keeps no state.
bool GameInfo_eachPlayCandidate(const char* path, bool is_file, PlayCands_visit visit, void* ctx);

void GameInfo_init(void); // starts the worker; loads nothing yet
void GameInfo_quit(void); // stops and joins the worker
// Info for the game at `path` (a ROM, a folder game dir, or an .m3u). True and *out filled when it is
// ready; otherwise it is queued (latest request wins) and false is returned.
bool GameInfo_get(const char* path, GameInfo* out);
// The same for a game shown ahead (a neighbour's caption made between frames): a cached result, else it is queued
// behind any GameInfo_get request (the latest prefetch wins), never displacing the selection's.
bool GameInfo_prefetch(const char* path, GameInfo* out);
// True once after the worker produced a new result (main loop: redraw).
bool GameInfo_checkAsyncLoaded(void);
// How many results the worker has produced: a lookup that missed may hit once it moves (read before the lookup).
unsigned GameInfo_generation(void);

// Whether a page shows any of a game's info: its INFO Achievements or Play time (Layouts > Home / Games / Game
// Switcher). Neither: callers ask GameInfo for nothing.
bool GameInfo_pageShows(InfoPage page);
// *info's segments now, the next goal included (GameInfo_segments): the play time with has_time, the achievements with
// has_ra. Returns the count (0..3).
int GameInfo_segmentsOf(const GameInfo* info, InfoSeg segs[3]);
// *info as the page shows it: the play time dropped (has_time false) with its INFO Play time hidden, the achievements
// (has_ra false) with its INFO Achievements hidden. True when anything is left.
bool GameInfo_forPage(InfoPage page, GameInfo* info);

#endif
