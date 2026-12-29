#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CHEATDB_URL "https://buildbot.libretro.com/assets/frontend/cheats.zip"
// What the download and CHEATDB_MAP's folders in it come to (39.4 MB; 186 MB in 26,020 files), with some
// room to grow.
#define CHEATDB_ZIP_MB 40
#define CHEATDB_DATA_MB 190
#define CHEATDB_FILES 27000

typedef struct {
	char cheats_dir[512]; // $CHEATS_PATH, else $SDCARD_PATH/Cheats
	char state_dir[512];  // $SHARED_USERDATA_PATH/xtras
	char manifest[600];	  // state_dir/cheatdb.manifest
	char dbver[600];	  // state_dir/cheatdb.db_lastmod
	char tmpdir[512];	  // $SDCARD_PATH/.extras_tmp
	char zip[600];		  // tmpdir/cheats.zip  (or $CHEATDB_TEST_ZIP if set)
	char list[600];		  // tmpdir/cheats.list, the names in the zip (Cheatdb_listArchive)
	char unzip[512];	  // $NX_EXTRAS_UNZIP, else 7zzs.aarch64
} CheatdbPaths;

typedef struct {
	const char* tag;
	const char* folder;
} CheatdbMap;
extern const CheatdbMap CHEATDB_MAP[];
extern const int CHEATDB_MAP_COUNT;

void Cheatdb_initPaths(CheatdbPaths* p);
bool Cheatdb_installed(const CheatdbPaths* p);
int Cheatdb_totalCount(const CheatdbPaths* p);
// Free space a download needs on a card with this cluster size. An update removes the installed
// database before it unpacks, so that space counts as free.
uint64_t Cheatdb_needBytes(const CheatdbPaths* p, uint64_t cluster_bytes);
bool Cheatdb_readDbVersion(const CheatdbPaths* p, char* out, size_t n);
void Cheatdb_writeDbVersion(const CheatdbPaths* p, const char* lastmod);
// Extracts the folder's cheats into destdir, after Cheatdb_appendManifest has listed them. A file
// already there is kept. -1 when the files could not be written (a full card); a folder the archive
// doesn't have is not a failure.
int Cheatdb_extractFolder(const CheatdbPaths* p, const char* folder, const char* destdir);
// Writes the zip's entry names to p->list, which every Cheatdb_appendManifest
// call reads. False when the zip can't be listed.
bool Cheatdb_listArchive(const CheatdbPaths* p);
// Lists the folder's cheats that destdir doesn't hold yet, and flushes the list to the card. Call it
// BEFORE Cheatdb_extractFolder: a file on the card at that point is the user's (or one an earlier
// folder with the same destdir wrote and listed), and listing it would make Cheatdb_removeAll delete
// it. An install cut short leaves no extracted file unlisted. -1 when the names can't be read or the
// manifest can't be written.
int Cheatdb_appendManifest(const CheatdbPaths* p, const char* folder, const char* destdir);
void Cheatdb_removeAll(const CheatdbPaths* p);
// ca_bundle: CA bundle to verify TLS against (nx_ca_bundle_path()), or NULL
// on a card without one (falls back to no verification, like wget_fetch.c).
int Cheatdb_remoteLastModified(const char* ca_bundle, char* out, size_t n);
