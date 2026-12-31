// Host test for netplay-wizard/wiz_caps.c: the optional capability token a
// launcher hands the wizard (--caps) and the wizard trades with the peer as a
// trailing "caps=<token>" HELLO field.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../netplay-wizard/wiz_caps.h"

static void expect_value(const char* caps, const char* key, const char* want) {
	char got[WIZ_CAPS_MAX];
	WizCaps_value(caps, key, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "%s of '%s': expected '%s', got '%s'\n", key, caps ? caps : "(null)", want, got);
		assert(0);
	}
}

static void test_link_mismatch(void) {
	const char* gpsp_rfu = "core=gpsp,tag=GBA,wl=rfu";
	const char* mgba_rfu = "core=mgba,tag=MGBA,wl=rfu";
	assert(!WizCaps_linkMismatch(gpsp_rfu, mgba_rfu, false));
	assert(!WizCaps_linkMismatch(gpsp_rfu, mgba_rfu, true));
	assert(WizCaps_linkMismatch("core=gpsp,tag=GBA,wl=poke", mgba_rfu, false));
	assert(WizCaps_linkMismatch("core=gpsp,tag=GBA,wl=poke", "core=mgba,tag=MGBA,wl=poke", true)); // USB: Adapter only
	assert(!WizCaps_linkMismatch("core=gpsp,tag=GBA,wl=poke", "core=mgba,tag=MGBA,wl=poke", false));
	assert(WizCaps_linkMismatch(gpsp_rfu, "core=mgba,tag=MGBA", false)); // older peer
	assert(WizCaps_linkMismatch(gpsp_rfu, "core=mgba,tag=MGBA,wl=none", false));
	assert(!WizCaps_linkMismatch(gpsp_rfu, gpsp_rfu, true));
	assert(!WizCaps_linkMismatch("core=gpsp,tag=GBA,wl=none", "core=gpsp,tag=GBA", false)); // same core
	assert(WizCaps_linkMismatch("core=picodrive,tag=MD", "core=genesis_plus_gx,tag=GPGX", false));
	assert(!WizCaps_linkMismatch(NULL, NULL, false));
	// mGBA off USB with a side that sent no wl= (no caps at all, or an older
	// build) would fall back to the real cable over Wi-Fi: refused either way round
	assert(WizCaps_linkMismatch("", mgba_rfu, false));
	assert(WizCaps_linkMismatch(mgba_rfu, "", false));
	assert(WizCaps_linkMismatch(mgba_rfu, NULL, false));
	assert(WizCaps_linkMismatch(mgba_rfu, "core=mgba,tag=MGBA", false));
	assert(WizCaps_linkMismatch("core=mgba,tag=MGBA", mgba_rfu, false));
	assert(WizCaps_linkMismatch(mgba_rfu, "dcbios=abc", false));
	// over USB the real cable is fine, and gpSP never needs the peer's wl=
	assert(!WizCaps_linkMismatch("", mgba_rfu, true));
	assert(!WizCaps_linkMismatch(mgba_rfu, "core=mgba,tag=MGBA", true));
	assert(!WizCaps_linkMismatch(mgba_rfu, NULL, true));
	assert(!WizCaps_linkMismatch(gpsp_rfu, "", false));
	assert(!WizCaps_linkMismatch("", gpsp_rfu, false));
	assert(!WizCaps_linkMismatch(mgba_rfu, mgba_rfu, false));
	// the same rule on its own, which picks the message both wizards show
	assert(WizCaps_mgbaNeedsWl(mgba_rfu, "", false));
	assert(WizCaps_mgbaNeedsWl("core=gpsp,tag=GBA", mgba_rfu, false));
	assert(!WizCaps_mgbaNeedsWl(mgba_rfu, "", true));
	assert(!WizCaps_mgbaNeedsWl(mgba_rfu, gpsp_rfu, false));
	assert(!WizCaps_mgbaNeedsWl(gpsp_rfu, "core=gpsp,tag=GBA", false));
	assert(!WizCaps_mgbaNeedsWl(NULL, NULL, false));
}

static void expect_label(const char* core, const char* tag, const char* want) {
	char got[64];
	WizCaps_coreLabel(core, tag, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "label of '%s'/'%s': expected '%s', got '%s'\n", core ? core : "(null)",
				tag ? tag : "(null)", want, got);
		assert(0);
	}
}

static void expect_reason(const char* caps, const char* want) {
	char got[32]; // the REJECT reason buffer both sides use (%31s)
	WizCaps_coreReason(caps, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "reason of '%s': expected '%s', got '%s'\n", caps, want, got);
		assert(0);
	}
}

static void expect_reason_label(const char* reason, const char* want) {
	char got[64];
	WizCaps_reasonLabel(reason, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "reason label of '%s': expected '%s', got '%s'\n", reason, want, got);
		assert(0);
	}
}

static void expect_find(const char* line, const char* want) {
	char got[WIZ_CAPS_MAX];
	WizCaps_find(line, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "'%s': expected '%s', got '%s'\n", line, want, got);
		assert(0);
	}
}

static void expect_link_reason(const char* sender, const char* receiver, bool usb, const char* want) {
	char got[32]; // the REJECT reason buffer both sides use (%31s)
	bool ok = WizCaps_linkReason(sender, receiver, usb, got, sizeof(got));
	if (ok != (want != NULL) || strcmp(got, want ? want : "") != 0) {
		fprintf(stderr, "link reason of '%s' -> '%s' (usb %d): expected '%s', got '%s'\n", sender, receiver, usb,
				want ? want : "(none)", got);
		assert(0);
	}
}

static void test_link_reason(void) {
	const char* gpsp_rfu = "core=gpsp,tag=GBA,wl=rfu";
	const char* mgba_poke = "core=mgba,tag=MGBA,wl=poke";
	const char* gpsp_poke = "core=gpsp,tag=GBA,wl=poke";
	// modes differ, on any transport; the sender's core and mode come first
	expect_link_reason(gpsp_rfu, mgba_poke, false, "link-gpsp.rfu.poke");
	expect_link_reason(mgba_poke, gpsp_rfu, false, "link-mgba.poke.rfu");
	expect_link_reason(gpsp_rfu, mgba_poke, true, "link-gpsp.rfu.poke");
	expect_link_reason("core=gpsp,tag=GBA,wl=aw1", "core=mgba,tag=MGBA,wl=aw2", false, "link-gpsp.aw1.aw2");
	// same mode the USB Cable turns into the real cable
	expect_link_reason(gpsp_poke, mgba_poke, true, "link-gpsp.poke.poke");
	expect_link_reason("core=mgba,tag=GBA,wl=aw2", "core=gpsp,tag=GBA,wl=aw2", true, "link-mgba.aw2.aw2");
	// a pair that links, or a refusal that is about something else
	expect_link_reason(gpsp_poke, mgba_poke, false, NULL);
	expect_link_reason(gpsp_rfu, "core=mgba,tag=MGBA,wl=rfu", true, NULL);
	expect_link_reason(gpsp_rfu, "core=gpsp,tag=GBA,wl=poke", false, NULL); // same core
	expect_link_reason(gpsp_rfu, "core=mgba,tag=MGBA,wl=none", true, NULL); // real cable side
	expect_link_reason("core=gpsp,tag=GBA,wl=none", "core=mgba,tag=MGBA,wl=none", true, NULL);
	expect_link_reason(gpsp_rfu, "core=mgba,tag=MGBA", false, NULL); // older peer: mGBA needs wl=
	expect_link_reason(gpsp_rfu, "core=mgba,tag=MGBA", true, NULL);	 // older peer: plain core rule
	expect_link_reason(gpsp_rfu, "core=mgba,tag=MGBA,wl=bogus", false, NULL);
	expect_link_reason(NULL, NULL, false, NULL);
	// every reason fits the %31s reply, and splits back to what was sent
	char reason[32];
	char core[32];
	char a[16];
	char b[16];
	assert(WizCaps_linkReason(mgba_poke, gpsp_rfu, false, reason, sizeof(reason)));
	assert(WizCaps_parseLinkReason(reason, core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!strcmp(core, "mgba") && !strcmp(a, "poke") && !strcmp(b, "rfu"));
	assert(!WizCaps_parseLinkReason("link-gpsp.rfu", core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!WizCaps_parseLinkReason("link-gpsp.rfu.none", core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!WizCaps_parseLinkReason("link-.rfu.poke", core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!WizCaps_parseLinkReason("link-gpsp.rfu.poke.x", core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!WizCaps_parseLinkReason("core-gpsp.GBA", core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!WizCaps_parseLinkReason(NULL, core, sizeof(core), a, sizeof(a), b, sizeof(b)));
	assert(!strcmp(WizCaps_linkModeName("rfu"), "Wireless Adapter"));
	assert(!strcmp(WizCaps_linkModeName("poke"), "Pokémon cable"));
	assert(!strcmp(WizCaps_linkModeName("aw1"), "Advance Wars cable"));
	assert(!strcmp(WizCaps_linkModeName("aw2"), "Advance Wars 2 cable"));
	assert(!strcmp(WizCaps_linkModeName("none"), ""));
}

static void expect_without(const char* caps, const char* key, const char* want) {
	char got[WIZ_CAPS_MAX];
	WizCaps_without(caps, key, got, sizeof(got));
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "'%s' without %s: expected '%s', got '%s'\n", caps ? caps : "(null)", key, want, got);
		assert(0);
	}
}

static void expect_session_pad(bool host, const char* ours, const char* theirs, const char* want) {
	char got[8];
	bool agreed = WizCaps_sessionPad(host, ours, theirs, got, sizeof(got));
	if (agreed != (want != NULL) || (want && strcmp(got, want) != 0) || (!want && got[0])) {
		fprintf(stderr, "session pad (%s) '%s' / '%s': expected '%s', got '%s'\n", host ? "host" : "client",
				ours ? ours : "(null)", theirs ? theirs : "(null)", want ? want : "(none)", got);
		assert(0);
	}
}

// Sega Controller Type (pad=): a joiner's says it follows,
// the host answers with its own only to such a joiner, and the session plays the
// host's on both ports. Without both, the old fixed pad.
static void test_sega_pad(void) {
	expect_without("core=picodrive,tag=MD,pad=6", "pad", "core=picodrive,tag=MD");
	expect_without("pad=6,core=picodrive,tag=MD", "pad", "core=picodrive,tag=MD");
	expect_without("core=picodrive,pad=6,tag=MD", "pad", "core=picodrive,tag=MD");
	expect_without("core=picodrive,tag=MD", "pad", "core=picodrive,tag=MD");
	expect_without("pad=6", "pad", "");
	expect_without("core=picodrive,tag=MD,padx=1", "pad", "core=picodrive,tag=MD,padx=1");
	expect_without(NULL, "pad", "");

	const char* host6 = "core=picodrive,tag=MD,pad=6";
	const char* joiner3 = "core=picodrive,tag=MD,pad=3";
	expect_session_pad(true, host6, joiner3, "6");
	expect_session_pad(false, joiner3, host6, "6");
	expect_session_pad(true, "core=genesis_plus_gx,tag=GPGX,pad=auto", "core=genesis_plus_gx,tag=GPGX,pad=6", "auto");
	expect_session_pad(false, "core=genesis_plus_gx,tag=GPGX,pad=6", "core=genesis_plus_gx,tag=GPGX,pad=auto", "auto");
	// an old peer either side: nobody follows
	expect_session_pad(true, host6, "core=picodrive,tag=MD", NULL);
	expect_session_pad(false, joiner3, "core=picodrive,tag=MD", NULL);
	expect_session_pad(false, "core=picodrive,tag=MD", host6, NULL);
	expect_session_pad(true, host6, NULL, NULL);
	// only auto, 3 and 6 count
	expect_session_pad(false, joiner3, "core=picodrive,tag=MD,pad=4", NULL);
	expect_session_pad(true, "core=picodrive,tag=MD,pad=x", joiner3, NULL);
}

static void test_checks(void) {
	const char* usa = "core=snes9x,tag=SFC,rc=1a2b";
	const char* eur = "core=snes9x,tag=SFC,rc=1a2c";
	assert(WizCaps_gameDiffers(usa, eur));
	assert(!WizCaps_gameDiffers(usa, usa));
	// a side that sent none, or something else under the key, is not asked about
	assert(!WizCaps_gameDiffers(usa, "core=snes9x,tag=SFC"));
	assert(!WizCaps_gameDiffers("", eur) && !WizCaps_gameDiffers(NULL, NULL));
	assert(!WizCaps_gameDiffers(usa, "rc=1a2b3c4d") && !WizCaps_gameDiffers(usa, "rc=none"));

	assert(WizCaps_biosDiffers("bc=aabbcc", "bc=aabbcd"));
	assert(!WizCaps_biosDiffers("bc=aabbcc", "bc=aabbcc"));
	assert(!WizCaps_biosDiffers("bc=aa--cc", "bc=aabbcc")); // a file one side lacks
	assert(WizCaps_biosDiffers("bc=aa--cc", "bc=abbbcc"));
	assert(!WizCaps_biosDiffers("bc=aabbcc", "core=picodrive,tag=SEGACD"));
	assert(!WizCaps_biosDiffers("bc=aabb", "bc=ccdd"));
}

// Every value a side can send, at its longest, in one token.
static void test_longest_caps(void) {
	static const char* const longest[] = {
		// handheld: each pak with netplay that sends more than core and tag
		"core=genesis_plus_gx,tag=GPGX,pad=auto,rc=ffff,bc=ffffff",
		"core=picodrive,tag=SEGACD,pad=6,rc=ffff,bc=ffffff",
		"core=mupen64plus_next,tag=N64,rc=ffff",
		"core=mednafen_supafaust,tag=SUPA,rc=ffff",
		"core=fceumm,tag=FDS,rc=ffff,bc=ffffff",
		"core=flycast,tag=DC,dcbios=0123456789ab,rc=ffff",
		// phone: auto=1 as well (its nm=1 is dropped when it does not fit)
		"core=genesis_plus_gx,tag=GPGX,auto=1,pad=auto,rc=ffff,bc=ffffff",
		"core=mednafen_supafaust,tag=SUPA,auto=1,nm=1,rc=ffff",
		// this one is two over with its rc=, which the phone then leaves out
		"core=genesis_plus_gx,tag=SEGACD,auto=1,pad=auto,bc=ffffff",
	};
	for (size_t i = 0; i < sizeof(longest) / sizeof(longest[0]); i++) {
		char line[WIZ_CAPS_MAX + 32];
		char got[WIZ_CAPS_MAX];
		assert(strlen(longest[i]) < WIZ_CAPS_MAX);
		assert(WizCaps_isValid(longest[i]));
		snprintf(line, sizeof(line), "HELLO 3 Sonic host 2 caps=%s", longest[i]);
		WizCaps_find(line, got, sizeof(got));
		assert(strcmp(got, longest[i]) == 0);
	}
}

int main(void) {
	test_checks();
	test_longest_caps();
	test_sega_pad();
	test_link_mismatch();
	test_link_reason();
	// tokens: short, wire-safe, no spaces
	assert(WizCaps_isValid("dcbios=0123456789ab"));
	assert(WizCaps_isValid("dcbios=none"));
	assert(WizCaps_isValid("a=1,b=2"));
	assert(WizCaps_isValid("x.y_z-1"));
	assert(!WizCaps_isValid(""));
	assert(!WizCaps_isValid(NULL));
	assert(!WizCaps_isValid("has space"));
	assert(!WizCaps_isValid("semi;colon"));
	assert(!WizCaps_isValid("quote'"));
	assert(!WizCaps_isValid("dollar$x"));
	char big[WIZ_CAPS_MAX + 1];
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	assert(!WizCaps_isValid(big)); // one over the limit

	// found anywhere after the fixed HELLO fields, in either direction
	expect_find("HELLO 1 Soulcalibur\x1f(USA) client caps=dcbios=abc", "dcbios=abc");
	expect_find("HELLO 1 game client any caps=dcbios=none", "dcbios=none");
	expect_find("HELLO 1 game host 2 caps=dcbios=abc", "dcbios=abc");
	// absent (an older wizard, or a pak that sends none)
	expect_find("HELLO 1 game client", "");
	expect_find("HELLO 1 game host 2", "");
	expect_find("HELLO 1 game client any", "");
	// a game token that merely contains "caps=" is not the field
	expect_find("HELLO 1 caps=x client", "");
	// an invalid token is dropped, not trusted
	expect_find("HELLO 1 game client caps=bad;rm", "");
	expect_find("HELLO 1 game client caps=", "");
	// trailing newline from the wire
	expect_find("HELLO 1 game host 2 caps=dcbios=abc\n", "dcbios=abc");
	expect_find(NULL, "");

	// the line a sender appends (empty when it has no caps)
	char field[WIZ_CAPS_MAX + 8];
	WizCaps_field("dcbios=abc", field, sizeof(field));
	assert(strcmp(field, " caps=dcbios=abc") == 0);
	WizCaps_field(NULL, field, sizeof(field));
	assert(strcmp(field, "") == 0);
	WizCaps_field("bad token", field, sizeof(field));
	assert(strcmp(field, "") == 0);

	// one element of a comma-separated token, by key
	expect_value("core=picodrive,tag=MD", "core", "picodrive");
	expect_value("core=picodrive,tag=MD", "tag", "MD");
	expect_value("tag=GPGX,core=genesis_plus_gx", "core", "genesis_plus_gx");
	expect_value("dcbios=abc", "core", "");
	expect_value("dcbios=abc", "tag", "");
	expect_value("xcore=gpsp", "core", ""); // a different key that merely ends in it
	expect_value("core=", "core", "");
	expect_value("core", "core", "");
	expect_value("", "core", "");
	expect_value(NULL, "core", "");
	char tiny[3];
	WizCaps_value("core=gpsp", "core", tiny, sizeof(tiny));
	assert(strcmp(tiny, "gp") == 0); // truncated, still terminated

	// refused only when BOTH sides name a core and the two differ
	assert(WizCaps_coreMismatch("core=gpsp,tag=GBA", "core=mgba,tag=MGBA"));
	assert(WizCaps_coreMismatch("core=picodrive,tag=MD", "core=genesis_plus_gx,tag=GPGX"));
	assert(WizCaps_coreMismatch("core=snes9x,tag=SFC", "tag=SUPA,core=mednafen_supafaust"));
	assert(!WizCaps_coreMismatch("core=gpsp,tag=GBA", "core=gpsp,tag=GBA"));
	// the same core in another folder is fine (the game check covers the rest)
	assert(!WizCaps_coreMismatch("core=picodrive,tag=MD", "core=picodrive,tag=GG"));
	assert(!WizCaps_coreMismatch("core=mgba,tag=MGBA", "")); // an older build sends none
	assert(!WizCaps_coreMismatch("", "core=mgba,tag=MGBA"));
	assert(!WizCaps_coreMismatch("core=mgba", NULL));
	assert(!WizCaps_coreMismatch(NULL, NULL));
	assert(!WizCaps_coreMismatch("tag=MD", "tag=GPGX")); // tags alone never refuse
	assert(!WizCaps_coreMismatch("dcbios=a", "dcbios=b"));

	// what the player is told the other device runs
	assert(strcmp(WizCaps_coreName("gpsp"), "gpSP") == 0);
	assert(strcmp(WizCaps_coreName("mgba"), "mGBA") == 0);
	assert(strcmp(WizCaps_coreName("picodrive"), "PicoDrive") == 0);
	assert(strcmp(WizCaps_coreName("genesis_plus_gx"), "Genesis Plus GX") == 0);
	assert(strcmp(WizCaps_coreName("snes9x"), "Snes9x") == 0);
	assert(strcmp(WizCaps_coreName("mednafen_supafaust"), "Supafaust") == 0);
	assert(strcmp(WizCaps_coreName("pcsx_rearmed"), "PCSX ReARMed") == 0);
	assert(strcmp(WizCaps_coreName("swanstation"), "SwanStation") == 0);
	assert(strcmp(WizCaps_coreName("fbneo"), "FBNeo") == 0);
	assert(strcmp(WizCaps_coreName("fceumm"), "FCEUmm") == 0);
	assert(strcmp(WizCaps_coreName("flycast"), "Flycast") == 0);
	assert(strcmp(WizCaps_coreName("ppsspp"), "PPSSPP") == 0);
	assert(strcmp(WizCaps_coreName("vba_next"), "vba_next") == 0);
	assert(!WizCaps_hasNetplay("ppsspp") && !WizCaps_hasNetplay("dolphin"));
	assert(WizCaps_hasNetplay("flycast") && WizCaps_hasNetplay("") && WizCaps_hasNetplay(NULL));
	assert(strcmp(WizCaps_coreName(NULL), "") == 0);
	expect_label("gpsp", "GBA", "gpSP (GBA folder)");
	expect_label("genesis_plus_gx", "GPGX", "Genesis Plus GX (GPGX folder)");
	expect_label("swanstation", "", "SwanStation");
	expect_label("swanstation", NULL, "SwanStation");
	expect_label("vba_next", "VBA", "vba_next (VBA folder)");

	// the host's core and folder, packed into one REJECT reason token
	expect_reason("core=gpsp,tag=GBA", "core-gpsp.GBA");
	expect_reason("tag=SUPA,core=mednafen_supafaust", "core-mednafen_supafaust.SUPA");
	expect_reason("core=swanstation", "core-swanstation");
	// a folder name too long to fit drops to the core alone, then to bare "core"
	expect_reason("core=picodrive,tag=AVERYLONGCUSTOMFOLDERNAME", "core-picodrive");
	expect_reason("core=an_extremely_long_core_name_x", "core");
	expect_reason("dcbios=abc", "core");
	// and unpacked on the joiner
	expect_reason_label("core-gpsp.GBA", "gpSP (GBA folder)");
	expect_reason_label("core-mednafen_supafaust.SUPA", "Supafaust (SUPA folder)");
	expect_reason_label("core-swanstation", "SwanStation");
	expect_reason_label("core", "");
	expect_reason_label("version", "");

	printf("test_wiz_caps: OK\n");
	return 0;
}
