#ifndef ARTFETCH_H
#define ARTFETCH_H

#include "types.h"
#include <stdbool.h>

// Fetch art: the scraper run for one game, behind a progress screen.

// What to fetch for `entry` (each buffer MAX_PATH): the file to look up, the picture to write and the console tag.
// False when it is no game, or its console has no art to fetch.
bool ArtFetch_target(Entry* entry, char* rom_to_hash, char* out_png, char* tag);
// Fetch the entry's art; blocks until it is done, cancelled or timed out.
void ArtFetch_run(Entry* entry);
// Every frame: art of a cancelled fetch that landed since is shown (dirty raised).
void ArtFetch_poll(unsigned long now, bool* dirty);
// A game's art was written: drop every cached copy of its pictures.
void ArtFetch_landed(const char* rom, const char* out_png);

#endif // ARTFETCH_H
