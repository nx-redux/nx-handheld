#ifndef PLAY_CANDS_H
#define PLAY_CANDS_H

#include <stdbool.h>
#include <stddef.h>

// The paths a library game's play is logged under, in the order GameInfo tries them: the path itself, then a folder
// game's own file (Game/Game.cue or Game/Game.m3u) when the path is a directory, then the first disc of an .m3u (the
// path's or the folder game's), which is what a launch records. SDL-free and I/O-free (the file checks come in as ops)
// so it can be host-tested (common/tests/test_play_cands.c).

#define PLAY_CANDS_PATH 512 // MAX_PATH

typedef struct {
	bool (*is_dir)(const char* path);
	bool (*dir_game_file)(const char* dir, char out[PLAY_CANDS_PATH]); // the folder game's file
	bool (*first_disc)(const char* m3u, char out[PLAY_CANDS_PATH]);
} PlayCandsOps;

// Called per candidate; true stops the walk (the play was found).
typedef bool (*PlayCands_visit)(const char* cand, void* ctx);

// Visits the candidates in order until visit returns true (returns true then). A later candidate costs its file check
// only after every earlier one missed, so a game found by its own path costs no I/O. A first disc equal to an earlier
// candidate is not visited again.
bool PlayCands_each(const char* path, const PlayCandsOps* ops, PlayCands_visit visit, void* ctx);

// path with its dot segments resolved as realpath would without symlinks: repeated slashes collapsed, "." dropped,
// ".." removing the segment before it (none left: dropped too). An .m3u's disc lines are joined to its folder as
// written, so "./Disc 1.chd" or "../Game/Disc 1.cue" reach here, while the play log stores the resolved path. Cut to
// PLAY_CANDS_PATH.
void PlayCands_normalise(const char* path, char out[PLAY_CANDS_PATH]);

#endif // PLAY_CANDS_H
