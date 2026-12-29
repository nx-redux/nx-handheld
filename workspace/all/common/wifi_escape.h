#ifndef __WIFI_ESCAPE_H__
#define __WIFI_ESCAPE_H__

// Builds the values wifi_wpa.c hands to `wpa_cli set_network`, each as one single-quoted shell argument. Split out so
// it can be unit-tested on the host: see tests/test_wifi_escape.c. Only the shell's own quote is escaped: wpa_supplicant
// ends a quoted value at its last '"' and takes a '"' or '\' before it as it stands.

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "utils.h"

// The WPA passphrase limits
#define WIFI_PASS_MIN 8
#define WIFI_PASS_MAX 63

static inline bool WifiEscape_passLengthOk(const char* pass) {
	size_t len = strlen(pass);
	return len >= WIFI_PASS_MIN && len <= WIFI_PASS_MAX;
}

static inline bool WifiEscape_wrap(char* dest, size_t dest_len, const char* open, const char* src) {
	size_t open_len = strlen(open);
	if (dest_len < open_len + sizeof("\"'")) {
		if (dest_len)
			dest[0] = '\0';
		return false;
	}
	memcpy(dest, open, open_len);
	int n = shellEscapeQuotes(dest + open_len, dest_len - open_len - 2, src);
	if (n < 0) {
		dest[0] = '\0';
		return false;
	}
	memcpy(dest + open_len + n, "\"'", sizeof("\"'"));
	return true;
}

// ssid is the name as wpa_cli prints it (`Caf\xc3\xa9`); wpa_supplicant decodes that form itself in a P"..." value.
// False, with an empty dest, when the value does not fit whole.
static inline bool WifiEscape_ssid(char* dest, size_t dest_len, const char* ssid) {
	return WifiEscape_wrap(dest, dest_len, "'P\"", ssid);
}

// A plain "..." value is taken byte for byte. Fails like WifiEscape_ssid().
static inline bool WifiEscape_pass(char* dest, size_t dest_len, const char* pass) {
	return WifiEscape_wrap(dest, dest_len, "'\"", pass);
}

#endif
