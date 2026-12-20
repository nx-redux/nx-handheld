#ifndef AUTOART_H
#define AUTOART_H

#include <stdbool.h>
#include <stdint.h>

#include "autoart_model.h"

// Background "Fetch while browsing" controller for nextui.
// Keeps a single lazy persistent `scraper.elf --worker` subprocess alive while
// WiFi is connected, fetches the focused game's needed art & details after an
// idle dwell (~600ms), then queues visible neighbors while still idle. Moving
// the cursor immediately drops unstarted neighbor requests so the newly focused
// game always runs first.

typedef struct {
	char rom_path[512];	  // file to pass to scraper (ROM or folder-game .cue/.m3u)
	char entry_path[512]; // Entry->path (key for HomeArt_forget / GameInfo_forget)
	char out_png[512];	  // .media/<base>.png base path
	char tag[64];		  // console tag (e.g. "GBA", "SNES")
} AutoArtTarget;

// Callback invoked on the UI thread when artwork/details land on disk for a game.
typedef void (*AutoArtLandedCb)(const char* entry_path, const char* out_png);

void AutoArt_init(AutoArtLandedCb on_landed);
void AutoArt_reloadPrefs(void);

// Observe the currently focused target (targets[0]) and its neighbors
// (targets[1..count-1]) for the active layout's `slot_mask`. Call once per
// frame while on a game list or Home. Pass count == 0 or slot_mask == 0 when
// nothing should be fetched (Minimal, Consoles/Tools/Collections, context menu).
void AutoArt_observe(uint32_t now_ms, const AutoArtTarget* targets, int count, unsigned int slot_mask);

// Poll the background worker for finished responses (non-blocking) and dispatch
// the next queued item when idle. Returns true if new artwork/details landed
// (caller should set dirty = true).
bool AutoArt_poll(uint32_t now_ms);

// Stop and reap the background worker process immediately (call before launching
// a game, opening Artwork Manager, or exiting nextui).
void AutoArt_stop(void);

void AutoArt_quit(void);

#endif // AUTOART_H
