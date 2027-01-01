// GBA Link's netpacket session with the core, and the lockstep traffic of the real link cable
// (gpSP, mGBA): its receive queue, the mid-frame poll and the pause / hold messages.

#include "gbalink.h"
#include "gbalink_internal.h"
#include "siolink.h"
#include "sio_lockstep.h"
#include "api.h"

#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

// USB Cable session (wizard exports NETPLAY_MODE=usb): the only place the
// siolink channel exists.
static bool usb_session(void) {
	const char* m = getenv("NETPLAY_MODE");
	return m && strcmp(m, "usb") == 0;
}

GBALinkLockstepQueue gl_ls = {0};

void reset_ls_queue(void) {
	gl_ls.head = gl_ls.n = 0;
	gl_ls.hb_echo_owed = false;
}

// Caller holds gl.mutex.
void queue_received(const uint8_t* data, uint16_t size, uint16_t client_id) {
	if (siols_is_packet(data, size)) {
		if (gl_ls.n < LS_PENDING) {
			memcpy(gl_ls.b[(gl_ls.head + gl_ls.n) % LS_PENDING], data, SIOLS_MSG_SIZE);
			gl_ls.n++;
		}
		return;
	}
	if (gl.pending_count < MAX_PENDING_PACKETS && size <= RECV_BUFFER_SIZE) {
		ReceivedPacket* pkt = &gl.pending_packets[gl.pending_write_idx];
		memcpy(pkt->data, data, size);
		pkt->len = size;
		pkt->client_id = client_id;
		gl.pending_write_idx = (gl.pending_write_idx + 1) % MAX_PENDING_PACKETS;
		gl.pending_count++;
	}
}

// Caller holds gl.mutex. A full queue would drop a packet already taken off the
// stream, so reads stop until the frame poll has delivered the queue.
bool receive_queues_full(void) {
	return gl.pending_count >= MAX_PENDING_PACKETS || gl_ls.n >= LS_PENDING;
}

// Caller holds gl.mutex. Copies out so delivery happens with it released.
int take_ls_queue(uint8_t out[LS_PENDING][SIOLS_MSG_SIZE]) {
	int n = 0;
	while (gl_ls.n > 0) {
		memcpy(out[n++], gl_ls.b[gl_ls.head], SIOLS_MSG_SIZE);
		gl_ls.head = (gl_ls.head + 1) % LS_PENDING;
		gl_ls.n--;
	}
	return n;
}

// Send function provided to core - bridges to gbalink network
static void gbalink_netpacket_send(int flags, const void* buf, size_t len, uint16_t client_id) {
	if (gl.netpacket_active) {
		GBALink_sendPacket(flags, buf, len, client_id);
	}
}

// Main thread only (deliveries and the queries below), so no lock.
static bool self_paused; // our menu is open
static bool peer_paused;
static uint64_t peer_paused_ms;
static uint64_t last_ls_start_ms;
static uint64_t last_ls_ms; // any lockstep packet (START/REPLY/SYNC/HOLD)
static bool ls_seen;		// lockstep traffic this session: gpSP runs the real cable

static uint64_t mono_ms(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

// CMD_PAUSE from the peer (its menu opened or closed). Under gl.mutex.
void note_peer_pause(const uint8_t* data, uint16_t size) {
	peer_paused = size >= 1 && data[0];
	peer_paused_ms = mono_ms();
	LOG_info("GBALink: peer %s\n", peer_paused ? "paused (menu open), waiting" : "resumed");
}

void note_delivery(const void* buf, size_t len) {
	if (!siols_is_packet(buf, len))
		return;
	ls_seen = true;
	last_ls_ms = mono_ms();
	if (((const uint8_t*)buf)[4] == SIOLS_START)
		last_ls_start_ms = mono_ms(); // the leader is driving the link now
}

void deliver_to_core(const void* buf, size_t len, void* ctx) {
	(void)ctx;
	if (gl.netpacket_active && gl.core_callbacks.receive) {
		note_delivery(buf, len);
		gl.core_callbacks.receive(buf, len, gl.remote_client_id);
	}
}

bool GBALink_peerPaused(void) {
	return GBALink_isConnected() && peer_paused && mono_ms() - peer_paused_ms < GBALINK_PEER_PAUSE_MAX_MS;
}

void GBALink_setPaused(bool paused) {
	self_paused = paused;
	if (!GBALink_isConnected())
		return;
	uint8_t b = paused ? 1 : 0;
	pthread_mutex_lock(&gl.mutex);
	send_packet(CMD_PAUSE, &b, 1, gl.local_client_id);
	pthread_mutex_unlock(&gl.mutex);
	// The peer may be inside retro_run waiting on the real cable, where this
	// TCP packet only lands at its next frame: hold its lockstep timers too.
	GBALink_holdLink(paused);
}

bool GBALink_lockstepLinkInUse(void) {
	return gl.netpacket_active && ls_seen;
}

void GBALink_holdLink(bool hold) {
	if (!GBALink_lockstepLinkInUse())
		return; // other serial modes (RFU) would misread the message
	uint8_t b[SIOLS_MSG_SIZE];
	siols_encode(&(SioLsMsg){.type = SIOLS_HOLD, .word = hold ? 1 : 0}, b);
	for (int i = 0; i < 2; i++) // idempotent; a second copy covers a lost datagram
		GBALink_sendPacket(0, b, sizeof(b), gl.remote_client_id);
}

bool GBALink_lockstepBusy(void) {
	return gl.netpacket_active && last_ls_ms && mono_ms() - last_ls_ms < GBALINK_LOCKSTEP_BUSY_MS;
}

bool GBALink_lockstepFollowerBusy(void) {
	return gl.netpacket_active && gl.local_client_id == 1 && usb_session() &&
		   last_ls_start_ms && mono_ms() - last_ls_start_ms < GBALINK_FOLLOWER_BUSY_MS;
}

// The core's mid-frame TCP read: never blocks. trylock, so a net thread that
// holds gl.mutex costs one skipped poll, not a stall. No heartbeat send
// (send_all may block for up to 2 s) and no disconnect callback (it would run
// the core's stop() inside the core's own poll): both are left for the frame
// poll.
static int take_lockstep_midframe(uint8_t out[LS_PENDING][SIOLS_MSG_SIZE]) {
	if (pthread_mutex_trylock(&gl.mutex) != 0)
		return 0;
	PacketHeader hdr;
	uint8_t data[RECV_BUFFER_SIZE];
	for (int i = 0; i < MAX_PACKETS_PER_POLL && gl.tcp_fd >= 0 && gl.state == GBALINK_STATE_CONNECTED &&
					!receive_queues_full() && recv_packet(&hdr, data, RECV_BUFFER_SIZE, 0);
		 i++) {
		if (hdr.cmd == CMD_SIO_DATA)
			queue_received(data, hdr.size, hdr.client_id);
		else if (hdr.cmd == CMD_HEARTBEAT)
			gl_ls.hb_echo_owed = true;
		else if (hdr.cmd == CMD_PAUSE)
			note_peer_pause(data, hdr.size);
		else if (hdr.cmd == CMD_DISCONNECT) {
			gbalink_handle_remote_gone(false); // notify deferred to the frame poll
			break;
		}
	}
	int n = take_ls_queue(out);
	pthread_mutex_unlock(&gl.mutex);
	return n;
}

// libretro's poll_receive means "deliver what has arrived, now". gpSP's
// lockstep link calls it from inside retro_run while it waits for the peer's
// word, so lockstep packets from both channels are handed over immediately.
// Every other packet (RFU, mul_poke/aw) is delivered once per frame
// (GBALink_pollAndDeliverPackets), which that emulation is tuned for. Both
// channels are always read: the two ends may disagree about siolink being up.
static void gbalink_netpacket_poll_receive(void) {
	if (!gl.netpacket_active)
		return;
	siolink_drain(deliver_to_core, NULL);
	uint8_t ls[LS_PENDING][SIOLS_MSG_SIZE];
	int n = take_lockstep_midframe(ls);
	for (int i = 0; i < n; i++)
		deliver_to_core(ls[i], SIOLS_MSG_SIZE, NULL);
	// The peer went away while its menu held our game inside this wait. The session ends only after core.run(), so
	// let go of the core now, or it waits out the whole hold (30 s). On every poll: a late HOLD 1 must not win.
	if (gl.pending_disconnect_notify && ls_seen) {
		uint8_t b[SIOLS_MSG_SIZE];
		siols_encode(&(SioLsMsg){.type = SIOLS_HOLD, .word = 0}, b);
		deliver_to_core(b, sizeof(b), NULL);
	}
}

// Start netpacket session - called when gbalink connects
void GBALink_notifyConnected(int is_host) {
	if (!gl.has_core_callbacks || gl.netpacket_active) {
		return;
	}

	// Call core's start callback with our bridge functions
	if (gl.core_callbacks.start) {
		uint16_t client_id = is_host ? 0 : 1; // 0 = host, 1 = client
		gl.local_client_id = client_id;
		gl.remote_client_id = is_host ? 1 : 0;
		if (usb_session())
			siolink_start(); // handshake runs on the drains; IP until it is up
		ls_seen = false;
		peer_paused = false;
		last_ls_start_ms = last_ls_ms = 0;
		gl.core_callbacks.start(client_id, gbalink_netpacket_send, gbalink_netpacket_poll_receive);
		gl.netpacket_active = true;

		// Register for timeout detection
		GBALink_onNetpacketStart(client_id);
	}

	// Notify core that remote player connected
	if (gl.core_callbacks.connected) {
		gl.core_callbacks.connected(gl.remote_client_id);
	}

	if (self_paused) // it joined, or came back after a reload, with our menu open
		GBALink_setPaused(true);
}

// Stop netpacket session - called when gbalink disconnects
void GBALink_notifyDisconnected(void) {
	// A direct notify satisfies a deferred one; left set, it would stop the
	// next session at its first poll.
	pthread_mutex_lock(&gl.mutex);
	gl.pending_disconnect_notify = false;
	pthread_mutex_unlock(&gl.mutex);

	if (!gl.netpacket_active)
		return;

	// Notify core that remote player disconnected
	if (gl.core_callbacks.disconnected) {
		gl.core_callbacks.disconnected(gl.remote_client_id);
	}

	// Call core's stop callback
	if (gl.core_callbacks.stop) {
		gl.core_callbacks.stop();
	}

	// Unregister from timeout tracking
	GBALink_onNetpacketStop();
	siolink_stop();

	gl.netpacket_active = false;
}
