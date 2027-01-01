// wiz_game_check.h - short check values of the game file and the BIOS a
// same-screen (lockstep) session runs, for the wizard's caps ("rc=", "bc=").
//
// The two games must be the same file and use the same BIOS to stay in step.
// Nothing below the wizard compares either, so the two sides trade these values
// and the joiner is asked when they differ (WizCaps_gameDiffers and
// WizCaps_biosDiffers). No value means no question: that is what a link cable
// core, a cue sheet or a .7z gets.
//
// Libc and zlib only, so the host unit test links it directly.

#ifndef WIZ_GAME_CHECK_H
#define WIZ_GAME_CHECK_H

#include <stdbool.h>
#include <stddef.h>

// A bigger game file gets no value: it would have to be read whole. The largest
// cartridge (N64) is 64 MiB; disc images are bigger and .chd needs its header only.
#define WIZ_CHECK_ROM_MAX (64u * 1024 * 1024)

#define WIZ_ROM_CHECK_SIZE 5  // 4 hex digits
#define WIZ_BIOS_CHECK_SIZE 7 // 3 pairs of hex digits, "--" for a missing file

// 4 hex digits that are the same for the same game file, zipped or not:
//   .chd   the start of the raw data's SHA-1, which the header holds
//   .zip   the low half of the CRC-32 the zip holds for its largest file
//   other  the low half of the file's CRC-32
// False (out "") when there is none.
bool WizCheck_rom(const char* core, const char* rom_path, char* out, size_t out_size);

// 3 pairs of hex digits for the BIOS files the core reads for this game:
//   Sega CD             the last byte of the CRC-32 of the US, EU and JP file
//   Famicom Disk System the last 3 bytes of disksys.rom's CRC-32
//   Neo Geo             the last 3 bytes of the sum of the CRC-32s in neogeo.zip
// False (out "") for a game that needs none, or when no file is there.
bool WizCheck_bios(const char* core, const char* rom_path, const char* bios_dir, char* out, size_t out_size);

#endif
