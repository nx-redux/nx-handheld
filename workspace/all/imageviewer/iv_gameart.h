#ifndef IV_GAMEART_H
#define IV_GAMEART_H
#include <stdbool.h>
#include <stddef.h>

// "Use as Game Art": the console and game lists the picker shows, and writing
// a picture as a game's screenshot art, Roms/<Console>/.media/screenshot/<game>.<ext>
// (the launcher's ROM_findScreenshot slot: List art Screenshot shows it unless the game
// has SteamGridDB hero/landscape art; the other List art choices fall back to it).

typedef struct {
	char label[256];
	char path[512];
	bool is_game; // false: a console, or a plain folder to open
} IvGameRow;

typedef struct {
	IvGameRow* rows;
	int count;
} IvGameList;

void IvGameArt_free(IvGameList* l);

// Console folders of roms_root with at least one visible entry, labelled like
// the launcher (tag dropped: "Game Boy (GB)" -> "Game Boy"); two folders that
// would share a label keep their full names. Sorted by label.
bool IvGameArt_listConsoles(const char* roms_root, IvGameList* out);

// The visible entries of dir: a folder game (a folder holding <folder>.cue or
// <folder>.m3u) and every file are games; other folders open. Labelled like the
// launcher: dir's map.txt alias, else the console's arcade table title (.zip/.7z),
// else getDisplayName; an alias or title starting with "." hides the entry.
// Folders first, then by label, case-insensitive.
bool IvGameArt_listGames(const char* dir, IvGameList* out);

// Where the arcade tables (<TAG>.txt, arcade_names.h) are read from; default RES_PATH "/arcade".
void IvGameArt_setArcadeDir(const char* dir);

// Where the picker opens for rom: the directory to list (dir_out) and the row
// to select (row_out; a disc inside a folder game selects the folder in its
// parent). false when rom is missing or not under roms_root + "/".
bool IvGameArt_locate(const char* rom, const char* roms_root, char* dir_out, size_t dir_size,
					  char* row_out, size_t row_size);

// The art path for game_path without its extension: <dir>/.media/screenshot/<name>.
bool IvGameArt_targetBase(const char* game_path, char* out, size_t size);

// Whether base has art under any extension the launcher reads (.png .jpg .jpeg .webp).
bool IvGameArt_hasArt(const char* base);

// Decodes src and saves it as PNG at dst_png; true on success.
typedef bool (*IvGameArtConvertFn)(const char* src, const char* dst_png);

// Write src as base's art: .png .jpg .jpeg .webp are copied (extension
// lowercased, .jpeg as .jpg), .bmp .gif go through convert to .png. Written to
// a hidden temp file and renamed into place, then the art under every other
// extension is removed (the launcher tries .png first, so an old one would win).
bool IvGameArt_install(const char* src, const char* base, IvGameArtConvertFn convert);

#endif
