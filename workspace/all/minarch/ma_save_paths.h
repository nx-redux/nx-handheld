#ifndef MA_SAVE_PATHS_H
#define MA_SAVE_PATHS_H
// Pure path and session-mode helpers for save states, kept free of minarch
// globals so the host tests (tests/test_save_paths.c) can cover them.
#include <stddef.h>
#include <stdint.h>

// strip a 2-4 letter extension (plus dot), matching getDisplayName's rule
void SavePaths_stripExtension(char* name);

// Writes the state file path for `slot` (AUTO_RESUME_SLOT = the auto-resume
// state) in `format` (STATE_FORMAT_*, config.h) into out. Returns 0, or -1 if
// it does not fit.
int SavePaths_state(char* out, size_t size, const char* states_dir, const char* alt_name, int format, int slot);

// Which save data a launch plays on, from the env the pre-launch scripts set.
typedef enum {
	NETPLAY_SAVES_NONE, // plain launch: no session
	NETPLAY_SAVES_REAL, // session on the device's own save (link sessions, lockstep host)
	NETPLAY_SAVES_COPY, // session on a copy of the host's save (NETPLAY_SAVES_DIR)
} NetplaySavesMode;
NetplaySavesMode SavePaths_netplayMode(const char* netplay_role, const char* netplay_saves_dir);

// Whether the auto-resume marker (AUTO_RESUME_PATH: the game path below the
// SD card root) names game_path.
int SavePaths_autoResumeIsGame(const char* marker, const char* game_path, const char* sdcard_path);

// Whether a slot's markers (the auto-resume marker, or a slot's picture, disc
// marker and slot file) may be written after a save into it. Not after a failed
// one: they would describe the older state still in the slot. A core without
// states still gets them (its game restarts at boot, the switcher has a
// picture), unless an older state is in the slot.
int SavePaths_markersAfterSave(int saved, int core_has_states, int old_state_exists);

// Whether a resumed state brought in a cartridge save other than the one read
// from the card, which the next save write would then replace. Not when no file
// was read (nothing to lose) or the core changed the size of its save memory
// (the two cannot be compared).
int SavePaths_resumeReplacesSave(int file_read, size_t file_size, uint64_t file_hash, size_t now_size, uint64_t now_hash);

// Index of game_path in a multi-disc game's disc list, or -1. After a disc
// swap the menu's disc index must follow the running disc, or the next save
// records the wrong disc marker.
int SavePaths_discIndex(char* const* disc_paths, int total_discs, const char* game_path);
#endif
