#ifndef SCRAPER_LIBRETRO_H
#define SCRAPER_LIBRETRO_H

#include <stdbool.h>
#include <stddef.h>

// Pure libretro-thumbnails rules (system map, RetroArch filename cleanup,
// candidate generation, directory-index HTML parsing, and match/region
// ranking). No HTTP or SDL: host-tested directly.

#define LIBRETRO_BASE_URL "https://thumbnails.libretro.com"
#define LIBRETRO_FOLDER_BOX "Named_Boxarts"
#define LIBRETRO_FOLDER_SNAP "Named_Snaps"

#define LIBRETRO_MAX_SYSTEMS 4
#define LIBRETRO_MAX_CANDIDATES 3

// Map a NX Redux console tag + ROM path to up to LIBRETRO_MAX_SYSTEMS libretro
// thumbnail directory names, in probe order. Returns count (0 = unsupported).
int Libretro_systems(const char* tag, const char* rom_path, const char* out[LIBRETRO_MAX_SYSTEMS]);

// RetroArch thumbnail-name rule: each of & * / : ` < > ? \ | " becomes '_'.
void Libretro_cleanName(const char* name, char* out, size_t out_size);

// Direct thumbnail PNG URL: <BASE>/<enc(system)>/<folder>/<enc(clean(name))>.png
void Libretro_imageUrl(const char* system, const char* folder, const char* name,
					   char* out, size_t out_size);

// Apache plain directory index URL: <BASE>/<enc(system)>/<folder>/?F=0
void Libretro_listingUrl(const char* system, const char* folder,
						 char* out, size_t out_size);

// Up to 3 distinct candidate names for direct probing:
// 1) stem (or folder name for folder games),
// 2) stem without [...] GoodTools tags,
// 3) "<bare> (Disc 1)" for folder games or .m3u without "(Disc N)".
int Libretro_candidates(const char* filename, const char* rom_path, bool folder_game,
						char out[LIBRETRO_MAX_CANDIDATES][256]);

// Match key for directory-index fallback: drop (...)/[...], move trailing
// article (", The"/etc.) to front, RetroArch clean, lowercase + accent fold,
// drop apostrophes, punctuation -> space, Roman II-IV/VI-IX -> digits.
void Libretro_matchKey(const char* name, char* out, size_t out_size);

// Region rank from (...) groups: USA=0, World=1, Europe=2, Japan=3, other=4.
int Libretro_regionRank(const char* name);

// True if name carries Beta/Proto/Demo/Sample/Hack/Pirate/Unl or [b] tag.
bool Libretro_isUnwanted(const char* name);

// Parsed directory listing (owned heap array of PNG base names without ".png").
typedef struct {
	char** names;
	int count;
} LibretroListing;

// Parse Apache directory index HTML into `out`. Caller frees with Libretro_freeListing.
bool Libretro_parseListing(const char* html, LibretroListing* out);
void Libretro_freeListing(LibretroListing* list);

// True if `cleaned_name` exists verbatim in `list`.
bool Libretro_listingContains(const LibretroListing* list, const char* cleaned_name);

// Find the best listed name matching `name` (matchKey -> loose -> head-if-oneTitle),
// ranked by !unwanted -> regionRank -> shortest -> alphabetical. Returns pointer
// into `list->names` or NULL if no match.
const char* Libretro_bestListed(const char* name, const LibretroListing* list);

#endif // SCRAPER_LIBRETRO_H
