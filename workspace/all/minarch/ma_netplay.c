// The frontend's side of a lockstep session: the state exchange with what goes around it, and the messages.

#include "ma_internal.h"
#include "ma_netplay.h"
#include "ma_input.h"
#include "ma_menu.h"
#include "ma_rewind.h"
#include "ma_runframe.h"
#include "ma_saves.h"
#include "utils.h"
#include "gbalink.h"
#include "gblink.h"
#include "netplay.h"
#include "netplay_helper.h"
#include "notification.h"
#include "ra_integration.h"

// A state this large takes seconds over Wi-Fi (N64: 16 MB), with no frame drawn
#define BIG_STATE_BYTES (1024 * 1024)
#define CONNECTING_NOTICE_MS 500
#define NOBODY_CAME_MS 60000
// gambatte connects again by itself after a short drop: no message for that
#define LINK_LOST_MS 2000

bool Lockstep_isLaunch(void) {
	const char* role = getenv("NETPLAY_ROLE");
	return role && role[0] && Netplay_checkCoreSupport(core.name);
}

static bool isJoiner(void) {
	const char* role = getenv("NETPLAY_ROLE");
	return role && strcmp(role, "host") != 0;
}

void Session_dropSoloState(void) {
	State_invalidateUndo();
	setFastForward(0);
	ff_toggled = 0;
	ff_hold_active = 0;
	ff_paused_by_rewind_hold = 0;
	rewind_toggle = 0;
	rewind_pressed = 0;
	rewinding = 0;
}

// FBNeo writes another layout for netplay: with the EEPROM, without the high scores and the clock, and of the size
// NX Redux Mobile has. Only for the exchange: in this device's own slots that layout would be wrong.
static void useNetplayLayout(void) {
	State_setNetplayLayout(exactMatch((char*)core.name, "fbneo"));
}
static size_t sync_serializeSize(void) {
	useNetplayLayout();
	size_t size = core.serialize_size();
	State_setNetplayLayout(false);
	return size;
}
static bool sync_serialize(void* data, size_t size) {
	useNetplayLayout();
	bool ok = core.serialize(data, size);
	State_setNetplayLayout(false);
	return ok;
}
static bool sync_unserialize(const void* data, size_t size) {
	useNetplayLayout();
	bool ok = core.unserialize(data, size);
	State_setNetplayLayout(false);
	Rewind_reset(); // and no new history: any other state call ends FBNeo's netplay mode, with its fixed clock
	// The joiner is in the host's game now: progress counted in its own must not carry over
	if (ok && isJoiner())
		RA_restartTracking();
	return ok;
}

static bool notice_shown;

static void hideConnecting(void) {
	if (notice_shown)
		Menu_endNotice();
	notice_shown = false;
}

static void showConnecting(void) {
	static uint32_t since;
	uint32_t now = SDL_GetTicks();
	if (!Netplay_isSyncDue()) {
		since = 0;
		return;
	}
	if (!since)
		since = now ? now : 1;
	if (notice_shown)
		return;
	bool transfer = !isJoiner() || Netplay_isStateIncoming();
	if (now - since < CONNECTING_NOTICE_MS && !(transfer && sync_serializeSize() >= BIG_STATE_BYTES))
		return;
	Menu_beginNotice("Connecting...", "Waiting for the other player.");
	notice_shown = true;
}

static void announceEnd(NetplayEnd end) {
	const char* message = NULL;
	switch (end) {
	case NETPLAY_END_NONE:
		return;
	case NETPLAY_END_GONE:
		message = "Netplay ended: the other player left or the link was lost";
		break;
	case NETPLAY_END_SLEPT:
		message = "Netplay ended: this device went to sleep";
		break;
	case NETPLAY_END_MISMATCH:
		message = "Netplay failed: update NX Redux on both devices";
		break;
	case NETPLAY_END_FAILED:
		message = "Netplay failed: try again, or update both devices";
		break;
	}
	LOG_info("%s\n", message);
	Notification_push(NOTIFICATION_NOTICE, message, NULL);
	if (Menu_netplaySavesMode() == NETPLAY_SAVES_COPY)
		Notification_push(NOTIFICATION_NOTICE, "You play on alone: progress will not be saved", NULL);
}

// A host whose partner never comes plays alone without knowing it.
static void announceNobodyCame(void) {
	static uint32_t since;
	static bool done;
	if (done)
		return;
	if (!Netplay_isWaitingForPeer()) {
		done = Netplay_isConnected();
		return;
	}
	uint32_t now = SDL_GetTicks();
	if (!since)
		since = now ? now : 1;
	if (now - since < NOBODY_CAME_MS)
		return;
	done = true;
	Notification_push(NOTIFICATION_NOTICE, "The other player has not joined yet", NULL);
}

bool Lockstep_update(void) {
	static bool playing;

	showConnecting();
	bool run = Netplay_update((uint16_t)Input_getButtons(), sync_serializeSize, sync_serialize, sync_unserialize);
	if (!Netplay_isSyncDue())
		hideConnecting();

	bool now_playing = Netplay_isConnected() && !Netplay_needsStateSync();
	if (now_playing && !playing)
		Session_dropSoloState();
	playing = now_playing;

	announceNobodyCame();
	announceEnd(Netplay_takeEnd());
	return run;
}

static bool linked;
static bool link_slept;

void Link_update(void) {
	static uint32_t lost_at;
	if (GBALink_isConnected() || GBLink_isConnected()) {
		if (!linked)
			Session_dropSoloState();
		linked = true;
		lost_at = 0;
		return;
	}
	if (!linked)
		return;
	uint32_t now = SDL_GetTicks();
	if (!lost_at)
		lost_at = now ? now : 1;
	if (now - lost_at < LINK_LOST_MS)
		return;
	linked = false;
	lost_at = 0;
	LOG_info("Link ended: the other player left or the link was lost\n");
	Notification_push(NOTIFICATION_NOTICE, "Link ended: the other player left or the link was lost", NULL);
}

void Link_beforeSleep(void) {
	if (!Netplay_closeLink())
		return;
	linked = false;
	link_slept = true;
}

void Link_afterSleep(void) {
	if (!link_slept)
		return;
	link_slept = false;
	Notification_push(NOTIFICATION_NOTICE, "Link ended: this device went to sleep", NULL);
}

void Lockstep_beforeMenu(void) {
	hideConnecting();
}
