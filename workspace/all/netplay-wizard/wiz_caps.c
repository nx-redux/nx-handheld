// wiz_caps.c - see wiz_caps.h.

#include "wiz_caps.h"

#include <stdio.h>
#include <string.h>

#include "gwl_mode.h"

bool WizCaps_isValid(const char* token) {
	if (!token || !token[0])
		return false;
	size_t n = 0;
	for (const char* c = token; *c; c++, n++) {
		if (n >= WIZ_CAPS_MAX - 1)
			return false;
		// explicit ranges, not isalnum() (locale-dependent), like wiz_name_is_safe
		bool ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
				  *c == '.' || *c == '_' || *c == '=' || *c == ',' || *c == '-';
		if (!ok)
			return false;
	}
	return true;
}

void WizCaps_find(const char* line, char* out, size_t out_size) {
	if (!out || !out_size)
		return;
	out[0] = '\0';
	if (!line)
		return;
	// skip the fixed fields: HELLO <version> <game> <role>
	const char* p = line;
	for (int field = 0; field < 4; field++) {
		while (*p == ' ')
			p++;
		if (!*p)
			return;
		while (*p && *p != ' ')
			p++;
	}
	while (*p) {
		while (*p == ' ')
			p++;
		const char* end = p;
		while (*end && *end != ' ' && *end != '\n' && *end != '\r')
			end++;
		if (end - p > 5 && strncmp(p, "caps=", 5) == 0) {
			char token[WIZ_CAPS_MAX + 1];
			size_t len = (size_t)(end - p - 5);
			if (len >= sizeof(token))
				return; // too long to be valid
			memcpy(token, p + 5, len);
			token[len] = '\0';
			if (WizCaps_isValid(token))
				snprintf(out, out_size, "%s", token);
			return;
		}
		if (!*end || *end == '\n' || *end == '\r')
			return;
		p = end;
	}
}

void WizCaps_field(const char* token, char* out, size_t out_size) {
	if (!out || !out_size)
		return;
	if (WizCaps_isValid(token))
		snprintf(out, out_size, " caps=%s", token);
	else
		out[0] = '\0';
}

void WizCaps_value(const char* caps, const char* key, char* out, size_t out_size) {
	if (!out || !out_size)
		return;
	out[0] = '\0';
	if (!caps || !key)
		return;
	size_t key_len = strlen(key);
	for (const char* p = caps; *p;) {
		const char* end = strchr(p, ',');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		if (len > key_len + 1 && strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
			snprintf(out, out_size, "%.*s", (int)(len - key_len - 1), p + key_len + 1);
			return;
		}
		if (!end)
			break;
		p = end + 1;
	}
}

void WizCaps_without(const char* caps, const char* key, char* out, size_t out_size) {
	if (!out || !out_size)
		return;
	out[0] = '\0';
	if (!caps || !key)
		return;
	size_t key_len = strlen(key);
	size_t n = 0;
	for (const char* p = caps; *p;) {
		const char* end = strchr(p, ',');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		bool skip = len > key_len && strncmp(p, key, key_len) == 0 && p[key_len] == '=';
		if (!skip && len > 0) {
			int w = snprintf(out + n, out_size - n, "%s%.*s", n ? "," : "", (int)len, p);
			if (w < 0 || (size_t)w >= out_size - n) {
				out[0] = '\0'; // never hand on a cut-off token
				return;
			}
			n += (size_t)w;
		}
		if (!end)
			break;
		p = end + 1;
	}
}

static bool pad_valid(const char* pad) {
	return strcmp(pad, "auto") == 0 || strcmp(pad, "3") == 0 || strcmp(pad, "6") == 0;
}

bool WizCaps_sessionPad(bool host, const char* ours, const char* theirs, char* out, size_t out_size) {
	char own[8];
	char peer[8];
	WizCaps_value(ours, "pad", own, sizeof(own));
	WizCaps_value(theirs, "pad", peer, sizeof(peer));
	if (out && out_size)
		out[0] = '\0';
	if (!pad_valid(own) || !pad_valid(peer) || !out || !out_size)
		return false;
	snprintf(out, out_size, "%s", host ? own : peer);
	return true;
}

bool WizCaps_coreMismatch(const char* ours, const char* theirs) {
	char a[WIZ_CAPS_MAX];
	char b[WIZ_CAPS_MAX];
	WizCaps_value(ours, "core", a, sizeof(a));
	WizCaps_value(theirs, "core", b, sizeof(b));
	return a[0] && b[0] && strcmp(a, b) != 0;
}

static bool mgba_without_peer_wl(const char* caps, const char* other) {
	char core[WIZ_CAPS_MAX];
	char wl[WIZ_CAPS_MAX];
	WizCaps_value(caps, "core", core, sizeof(core));
	WizCaps_value(other, "wl", wl, sizeof(wl));
	return strcmp(core, "mgba") == 0 && !wl[0];
}

bool WizCaps_mgbaNeedsWl(const char* ours, const char* theirs, bool usb) {
	return !usb && (mgba_without_peer_wl(ours, theirs) || mgba_without_peer_wl(theirs, ours));
}

bool WizCaps_linkMismatch(const char* ours, const char* theirs, bool usb) {
	if (WizCaps_mgbaNeedsWl(ours, theirs, usb))
		return true;
	if (!WizCaps_coreMismatch(ours, theirs))
		return false;
	char a[WIZ_CAPS_MAX];
	char b[WIZ_CAPS_MAX];
	WizCaps_value(ours, "wl", a, sizeof(a));
	WizCaps_value(theirs, "wl", b, sizeof(b));
	return !gwl_mixed_ok(a, b, usb);
}

static bool is_hex(char c) {
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

bool WizCaps_gameDiffers(const char* ours, const char* theirs) {
	char a[WIZ_CAPS_MAX];
	char b[WIZ_CAPS_MAX];
	WizCaps_value(ours, "rc", a, sizeof(a));
	WizCaps_value(theirs, "rc", b, sizeof(b));
	if (strlen(a) != 4 || strlen(b) != 4)
		return false;
	for (int i = 0; i < 4; i++)
		if (!is_hex(a[i]) || !is_hex(b[i]))
			return false;
	return strcmp(a, b) != 0;
}

bool WizCaps_biosDiffers(const char* ours, const char* theirs) {
	char a[WIZ_CAPS_MAX];
	char b[WIZ_CAPS_MAX];
	WizCaps_value(ours, "bc", a, sizeof(a));
	WizCaps_value(theirs, "bc", b, sizeof(b));
	if (strlen(a) != 6 || strlen(b) != 6)
		return false;
	for (int i = 0; i < 6; i += 2) {
		// "--", or anything else that is no value, is not compared
		if (!is_hex(a[i]) || !is_hex(a[i + 1]) || !is_hex(b[i]) || !is_hex(b[i + 1]))
			continue;
		if (a[i] != b[i] || a[i + 1] != b[i + 1])
			return true;
	}
	return false;
}

bool WizCaps_hasNetplay(const char* core) {
	static const char* const phone_only[] = {"ppsspp", "melondsds", "azahar", "dolphin"};

	for (size_t i = 0; core && i < sizeof(phone_only) / sizeof(phone_only[0]); i++)
		if (strcmp(core, phone_only[i]) == 0)
			return false;
	return true;
}

const char* WizCaps_coreName(const char* core) {
	static const struct {
		const char* core;
		const char* name;
	} names[] = {
		{"gpsp", "gpSP"},
		{"mgba", "mGBA"},
		{"picodrive", "PicoDrive"},
		{"genesis_plus_gx", "Genesis Plus GX"},
		{"snes9x", "Snes9x"},
		{"mednafen_supafaust", "Supafaust"},
		{"pcsx_rearmed", "PCSX ReARMed"},
		{"swanstation", "SwanStation"},
		{"fbneo", "FBNeo"},
		{"fceumm", "FCEUmm"},
		{"flycast", "Flycast"},
		{"mupen64plus_next", "Mupen64Plus-Next"},
		{"gambatte", "Gambatte"},
		{"ppsspp", "PPSSPP"},
		{"melondsds", "melonDS DS"},
		{"azahar", "Azahar"},
		{"dolphin", "Dolphin"},
	};

	if (!core)
		return "";
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (strcmp(core, names[i].core) == 0)
			return names[i].name;
	return core;
}

void WizCaps_coreLabel(const char* core, const char* tag, char* out, size_t out_size) {
	if (!out || !out_size)
		return;
	if (tag && tag[0])
		snprintf(out, out_size, "%s (%s folder)", WizCaps_coreName(core), tag);
	else
		snprintf(out, out_size, "%s", WizCaps_coreName(core));
}

void WizCaps_coreReason(const char* caps, char* out, size_t out_size) {
	char core[WIZ_CAPS_MAX];
	char tag[WIZ_CAPS_MAX];

	if (!out || !out_size)
		return;
	WizCaps_value(caps, "core", core, sizeof(core));
	WizCaps_value(caps, "tag", tag, sizeof(tag));
	size_t core_len = strlen(core);
	size_t tag_len = strlen(tag);

	// "core-" + core [+ "." + tag] + terminator
	if (core_len && tag_len && 5 + core_len + 1 + tag_len < out_size)
		snprintf(out, out_size, "core-%s.%s", core, tag);
	else if (core_len && 5 + core_len < out_size)
		snprintf(out, out_size, "core-%s", core);
	else
		snprintf(out, out_size, "core");
}

// The core a "core-<core>.<tag>" reason names, in core; returns the tag ("" for
// none), or NULL for any other reason. Core names carry no '.', so the first
// one starts the tag.
static const char* split_core_reason(const char* reason, char* core, size_t core_size) {
	if (!reason || strncmp(reason, "core-", 5) != 0 || !reason[5])
		return NULL;
	snprintf(core, core_size, "%s", reason + 5);
	char* dot = strchr(core, '.');
	if (!dot)
		return "";
	*dot = '\0';
	return dot + 1;
}

void WizCaps_reasonLabel(const char* reason, char* out, size_t out_size) {
	char core[WIZ_CAPS_MAX];

	if (!out || !out_size)
		return;
	out[0] = '\0';
	const char* tag = split_core_reason(reason, core, sizeof(core));
	if (tag)
		WizCaps_coreLabel(core, tag, out, out_size);
}

bool WizCaps_reasonHasNetplay(const char* reason) {
	char core[WIZ_CAPS_MAX];

	return !split_core_reason(reason, core, sizeof(core)) || WizCaps_hasNetplay(core);
}

static bool is_wifi_mode(const char* wl) {
	return gwl_mode_from_token(wl) != GWL_NONE;
}

bool WizCaps_linkReason(const char* sender, const char* receiver, bool usb, char* out, size_t out_size) {
	char core[WIZ_CAPS_MAX];
	char a[WIZ_CAPS_MAX];
	char b[WIZ_CAPS_MAX];

	if (!out || !out_size)
		return false;
	out[0] = '\0';
	if (WizCaps_mgbaNeedsWl(sender, receiver, usb) || !WizCaps_coreMismatch(sender, receiver))
		return false;
	WizCaps_value(sender, "wl", a, sizeof(a));
	WizCaps_value(receiver, "wl", b, sizeof(b));
	// A side in no Wi-Fi mode runs the real cable, which needs the same core:
	// the plain core refusal says that better.
	if (!is_wifi_mode(a) || !is_wifi_mode(b) || gwl_mixed_ok(a, b, usb))
		return false;
	WizCaps_value(sender, "core", core, sizeof(core));
	int n = snprintf(out, out_size, "link-%s.%s.%s", core, a, b);
	if (n < 0 || (size_t)n >= out_size || strchr(core, '.')) {
		out[0] = '\0';
		return false;
	}
	return true;
}

bool WizCaps_parseLinkReason(const char* reason, char* core, size_t core_size, char* sender_wl,
							 size_t sender_size, char* receiver_wl, size_t receiver_size) {
	char buf[WIZ_CAPS_MAX];

	if (!reason || strncmp(reason, "link-", 5) != 0 || !core || !sender_wl || !receiver_wl)
		return false;
	snprintf(buf, sizeof(buf), "%s", reason + 5);
	char* dot1 = strchr(buf, '.');
	char* dot2 = dot1 ? strchr(dot1 + 1, '.') : NULL;
	if (!dot1 || !dot2 || dot1 == buf || strchr(dot2 + 1, '.'))
		return false;
	*dot1 = '\0';
	*dot2 = '\0';
	if (!is_wifi_mode(dot1 + 1) || !is_wifi_mode(dot2 + 1))
		return false;
	snprintf(core, core_size, "%s", buf);
	snprintf(sender_wl, sender_size, "%s", dot1 + 1);
	snprintf(receiver_wl, receiver_size, "%s", dot2 + 1);
	return true;
}

const char* WizCaps_linkModeName(const char* wl) {
	switch (gwl_mode_from_token(wl)) {
	case GWL_RFU:
		return "Wireless Adapter";
	case GWL_POKE:
		return "Pokémon cable";
	case GWL_AW1:
		return "Advance Wars cable";
	case GWL_AW2:
		return "Advance Wars 2 cable";
	default:
		return "";
	}
}
