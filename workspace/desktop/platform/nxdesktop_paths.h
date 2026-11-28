// Desktop build: per-instance path redirection (libnxdesktop_paths.dylib, injected into
// nextui with DYLD_INSERT_LIBRARIES, configured by env NXDESKTOP_ROOT=<instance dir>).
#ifndef NXDESKTOP_PATHS_H
#define NXDESKTOP_PATHS_H

#include <stdbool.h>
#include <stddef.h>

// Rewrites an absolute path into the instance dir <root>:
//   "/tmp/nxdesktop/SDCARD[/...]"  -> "<root>/SDCARD[/...]"
//   "/mnt/SDCARD[/...]"            -> "<root>/SDCARD[/...]"   (the device's mount point)
//   "/tmp[/...]"                   -> "<root>/tmp[/...]"
// "/private/tmp/..." is treated as "/tmp/...". A path already under <root> (whole
// components) and every other path is left alone. Returns true and fills out (NUL
// terminated) only when the path was rewritten and fits in outsz bytes; false means
// "use the path as it is" (out may then hold anything).
bool nxdp_map(const char* root, const char* in, char* out, size_t outsz);

// The reverse, for a symlink's target read back by readlink: "<root>/SDCARD[/...]" ->
// "/tmp/nxdesktop/SDCARD[/...]" (also when it was written as /mnt/SDCARD...),
// "<root>/tmp[/...]" -> "/tmp[/...]" (also with "/private" in front). Same return
// contract as nxdp_map.
bool nxdp_unmap(const char* root, const char* in, char* out, size_t outsz);

#endif
