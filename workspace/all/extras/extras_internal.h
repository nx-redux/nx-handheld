#ifndef EXTRAS_INTERNAL_H
#define EXTRAS_INTERNAL_H
// What Xtras' own files (extras.c, xtras_catalog.c, xtras_runner.c) share.
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>

#include "defines.h"
#include "sdl.h"
#include "xtras_meta.h"

#define MAX_ENTRIES 32

// Display name of the Roms subfolder installed GAME entries land in (EXTRAS_ROMS_DIR/EXTRAS_DATA_DIR
// for install.sh/uninstall.sh are built from it). A bare string literal: it is concatenated into
// longer ones.
#define EXTRAS_ROMS_DIRNAME "Xtra Games (EXTRAS)"

#define EXTRAS_MESSAGE_MS 2000

// ---- extras.c ----

extern SDL_Surface* screen;
extern char pak_dir[MAX_PATH];

// ---- xtras_catalog.c ----

typedef struct {
	char id[64];
	char repo[128];
} CheckItem;

extern AddonEntry entries[MAX_ENTRIES];
extern int entry_count;
extern volatile sig_atomic_t latest_check_done;
extern CheckItem check_items[MAX_ENTRIES];
extern int check_count;

void xtras_state_dir(char* buf, size_t n);
void read_installed(AddonEntry* e);
void read_latest(AddonEntry* e);
bool entry_update_available(const AddonEntry* e);
void* latest_check_thread(void* arg);
void catalog_load(void);

// ---- xtras_runner.c ----

// "2.4 GB": the free space installing e needs on this card. False when meta.txt gives no file count
// or the card can't be asked.
bool entry_need_text(const AddonEntry* e, char* out, size_t n);
const char* preflight(AddonEntry* e);
int run_install(AddonEntry* e);
int run_uninstall(AddonEntry* e);

#endif
