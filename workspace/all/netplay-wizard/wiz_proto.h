#ifndef WIZ_PROTO_H
#define WIZ_PROTO_H

// The wizard's control-channel line protocol (HELLO / REJECT / SYNC-READY / FILE): pure
// text in, text out, plus the socket line reader. No SDL, no wizard state, so it runs on a development host
// (tests/run_tests.sh). Each function is documented in wiz_proto.c.

#include <stdbool.h>
#include <stddef.h>

// The version in the HELLO; the two sides must send the same one.
// 2: the lockstep input packet carries sticks (netplay.c InputPacket).
// 3: the joiner's JOIN line, rc= and bc= in the caps, Sega CD backup memory in the save copy, and emulator cores whose
//    states and sessions do not match those of version 2.
#define WIZ_PROTO_VERSION 3
// The version in the discovery packet, whose layout never changed. It stays 2: a phone app that speaks version 2 lists
// only hosts that say 2, and a player who can't see the host is never told to update. The HELLO refuses the pair.
#define WIZ_DISCOVERY_VERSION 2

// Longest control line accepted, terminator included. The longest line the
// protocol can produce is a client HELLO with a 255-char game token, "any" and a caps token.
#define WIZ_NET_LINE_MAX 512
// Widest single token. The sscanf widths below are written out as literals
// (a format string cannot interpolate a macro), so this and they must agree:
// every "%255s" in this file is WIZ_NET_TOKEN_MAX - 1.
#define WIZ_NET_TOKEN_MAX 256
// wiz_sync_pull() takes char names[][64]; a name that does not fit is refused
// rather than truncated.
#define WIZ_NET_NAME_MAX 64

// Field separator substitute. Filenames and game titles carry spaces; \x1f
// (unit separator) is a control character, so neither can contain one.
#define WIZ_NET_SPACE_ESC '\x1f'

// The second half of both core-mismatch messages.
#define WIZ_NET_CORE_HINT "Pick the game from the same\nfolder on both devices."
// Off the USB Cable against a side without the Wi-Fi link modes (WizCaps_mgbaNeedsWl).
#define WIZ_NET_MGBA_WL_TEXT "The other device can't link\nmGBA over Wi-Fi.\n\nUpdate it, or use the USB Cable."

// Shown on both devices when the HELLO versions differ.
#define WIZ_NET_VERSION_TEXT "The two devices have different\nnetplay versions.\n\nUpdate NX Redux on both devices."
// For a console the other app can play and this one can't (WizCaps_hasNetplay).
#define WIZ_NET_NO_NETPLAY_TEXT "This device has no netplay\nfor that console."

// The joiner's answer to the host's HELLO: it stays. Until then the host sends nothing more, since the joiner's player
// may be reading the wiz_difference_text() question.
#define WIZ_NET_JOIN "JOIN"

// Client HELLO flag: "join even though the titles differ" (see the header).
#define WIZ_NET_ANY_GAME "any"

// Lines arrive without regard for packet boundaries — the host emits
// SYNC-READY and every FILE back to back, and TCP is free to deliver them in
// one read. The reader keeps whatever came early instead of over-reading past a
// line into the next one.
typedef struct {
	int fd;
	char buf[WIZ_NET_LINE_MAX];
	size_t len;
} WizLineReader;

void wiz_esc_spaces(const char* in, char* out, size_t out_size);
void wiz_unesc_spaces(char* s);
int wiz_parse_hello(const char* line, int* version, char* game, size_t game_size, char* role, size_t role_size,
					int* player_num, bool* any_game);
void wiz_normalize_name(const char* in, char* out, size_t out_size);
bool wiz_names_equivalent(const char* a, const char* b);
bool wiz_discovery_name_equivalent(const char* found, const char* own);
const char* wiz_difference_text(bool game, bool bios);
const char* wiz_hello_mismatch(int version, const char* game, const char* role, const char* own_game,
							   const char* expect_role, bool any_game);
int wiz_parse_reject(const char* line, char* reason, size_t reason_size);
const char* wiz_reject_message(const char* reason);
int wiz_parse_sync_ready(const char* line, int* n);
int wiz_parse_file(const char* line, char* name, size_t name_size);
bool wiz_name_is_safe(const char* name);
bool wiz_name_matches(const char* name, const char patterns[][64], int count);
// true when fd has something to read within timeout_ms (0 = just poll); false for fd < 0.
bool wiz_fd_readable(int fd, int timeout_ms);
void wiz_reader_init(WizLineReader* r, int fd);
int wiz_reader_poll(WizLineReader* r, char* out, size_t out_size);

#endif
