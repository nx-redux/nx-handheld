#ifndef P8SHIM_PATHS_H
#define P8SHIM_PATHS_H

// Cart save data lives in $P8NATIVE_CDATA (Saves/P8/cdata, shared with fake08), not in
// PICO-8's home: the shim's file hooks send $P8NATIVE_HOME/cdata[/...] there.

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// Returns buf holding the redirected path for $P8NATIVE_HOME/cdata and anything under it,
// else path itself (also when either variable is unset or buf is too small).
// The first redirect creates $P8NATIVE_CDATA and its parents.
const char* paths_redirect(const char* path, char* buf, size_t size);

// The cart's data file, <id>.p8d.txt: PICO-8 opens it when the cart calls cartdata(), and
// a redirect of one notes its name. "" before that.
#define CART_DATA_NAME_MAX 128
const char* paths_cart_data(void);
void paths_set_cart_data(const char* name);

// The values in cart data file name, as the 256 bytes PICO-8 has in memory, and its path.
// 0 when there is no such file, or it is not one.
#define CART_DATA_SIZE 256
int paths_read_cart_data(const char* name, uint8_t out[CART_DATA_SIZE], char* path, size_t size);

// mkdir used to create $P8NATIVE_CDATA; the shim points it at the real one so its own mkdir hook is skipped
extern int (*paths_mkdir)(const char* path, mode_t mode);

#endif
