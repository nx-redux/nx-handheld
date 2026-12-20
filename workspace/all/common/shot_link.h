#ifndef SHOT_LINK_H
#define SHOT_LINK_H

#include <stdbool.h>
#include <stddef.h>

// The game a screenshot was taken in, kept in a hidden file beside it:
// /Images/Screenshots/SCR_x.jpg -> /Images/Screenshots/.SCR_x.jpg.rom holding
// the ROM path. The screenshot daemon and minarch's Screenshot shortcut write
// it; the Image Viewer reads it to open "Use as Game Art" on that game, and
// carries it through Rename/Delete. Dot-named, so no file browser lists it.

// The sidecar path for img. false when it doesn't fit in size.
bool ShotLink_sidecarPath(const char* img, char* out, size_t size);

// The ROM path from the launch command in cmd_path (/tmp/next, which stays in
// place while the launched pak runs): its last shell word, when that is under
// roms_root + "/". false for no file, a tool, or a path that doesn't fit.
bool ShotLink_romFromCmdFile(const char* cmd_path, const char* roms_root, char* out, size_t size);

// Write rom as img's sidecar (temp file + rename). Returns false on failure.
bool ShotLink_write(const char* img, const char* rom);

// Read img's sidecar into out, trailing newline dropped. false when there is
// none, it is empty, or it doesn't fit.
bool ShotLink_read(const char* img, char* out, size_t size);

// Move old_img's sidecar to new_img's after the picture was renamed (with none,
// a leftover sidecar at new_img's name is removed), and delete img's sidecar
// after the picture was deleted.
void ShotLink_rename(const char* old_img, const char* new_img);
void ShotLink_remove(const char* img);

#endif // SHOT_LINK_H
