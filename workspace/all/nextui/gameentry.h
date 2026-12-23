#ifndef GAMEENTRY_H
#define GAMEENTRY_H

#include "types.h"
#include <stdbool.h>

// What a list entry is (a folder game) and what its emulator pak offers.

// A folder under Roms that may be a folder game, told from its path alone (no disk access).
bool GameEntry_isRomsFolder(const Entry* entry);
// A folder game: an ENTRY_DIR under Roms holding its folder-named .cue/.m3u, written to game_file_out (MAX_PATH).
// Stats the disk: cache the answer.
bool GameEntry_folderGame(const Entry* entry, char* game_file_out);
bool GameEntry_isFolderGame(Entry* entry);
// `path` is the folder-named .cue/.m3u that makes its parent (written to parent_out, MAX_PATH) a folder game.
bool GameEntry_isFolderGameFile(const char* path, char* parent_out);

// The path of `file` beside the launch.sh of the entry's emulator pak (out_path: MAX_PATH); false without a pak path.
bool GameEntry_emuFilePath(Entry* entry, const char* file, char* out_path);
// The emulator pak ships a "netplay" marker, an options.sh, a launch_options.sh. Each remembers the last entry asked
// about, so asking every frame is cheap.
bool GameEntry_netplayCapable(Entry* entry);
bool GameEntry_emuOptionsCapable(Entry* entry);
bool GameEntry_launchOptionsCapable(Entry* entry);
void GameEntry_forgetProbes(void); // the card may have changed: ask it again

#endif // GAMEENTRY_H
