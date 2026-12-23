// GBA Link packets of the wireless adapter (RFU) and the other once-per-frame serial modes: sending,
// the host heartbeat, the frame poll and the delivery to the core.

#include "gbalink.h"
#include "gbalink_internal.h"
#include "siolink.h"
#include "sio_lockstep.h"
#include "api.h"

#include <string.h>
#include <pthread.h>
#include <sys/time.h>

// Heartbeat interval - RFU protocol requires host to send data so clients can respond
// 500ms keeps the connection alive without overwhelming slow receivers
#define HEARTBEAT_INTERVAL_MS 500

// Maximum packets to deliver per frame
#define GBALINK_MAX_PACKETS_PER_FRAME 64

//////////////////////////////////////////////////////////////////////////////
// Packet Sending (called by core via netpacket send function)
//////////////////////////////////////////////////////////////////////////////

void GBALink_sendPacket(int flags, const void* buf, size_t len, uint16_t client_id) {
	if (!GBALink_isConnected())
		return;

	// Handle empty flush request (flush only, no data)
	// We use TCP_NODELAY so packets are already flushed immediately
	if (!buf || len == 0)
		return;

	// gpSP lockstep traffic takes siolink (ULF_SIO via usblink, ~0.35 ms round
	// trip) once our side of its handshake is up; a refused send falls through
	// to TCP, which the peer reads too. last_packet_sent is left alone so the
	// host's TCP heartbeats keep both TCP timeouts fed while TCP is idle.
	if (siols_is_packet(buf, len) && siolink_send(buf, len) == 0)
		return;

	// Send to remote via TCP
	pthread_mutex_lock(&gl.mutex);
	bool sent_ok = send_packet(CMD_SIO_DATA, buf, (uint16_t)len, client_id);
	if (!sent_ok) {
		LOG_warn("GBALink: SIO_DATA send failed, disconnecting\n");
		pthread_mutex_unlock(&gl.mutex);
		GBALink_disconnect();
		return;
	}
	// Update last_packet_sent to prevent unnecessary heartbeats during active communication
	gettimeofday(&gl.last_packet_sent, NULL);
	pthread_mutex_unlock(&gl.mutex);

	// FLUSH_HINT: Since we use TCP_NODELAY and send immediately,
	// packets are already flushed. No additional action needed.
	(void)flags;
}

// Send heartbeat packet if idle for too long (host only)
// Critical for RFU protocol: "the host must send data (even dummy) so clients can respond"
// Without this, clients timeout fatally (unrecoverable "communication error")
// Takes cached frame time to avoid extra gettimeofday() syscalls
static void GBALink_sendHeartbeatIfNeeded(const struct timeval* now) {
	// Only host sends heartbeats - clients respond to host packets
	if (gl.mode != GBALINK_HOST || !GBALink_isConnected())
		return;

	long elapsed_ms = (now->tv_sec - gl.last_packet_sent.tv_sec) * 1000 +
					  (now->tv_usec - gl.last_packet_sent.tv_usec) / 1000;

	if (elapsed_ms >= HEARTBEAT_INTERVAL_MS) {
		pthread_mutex_lock(&gl.mutex);
		bool sent_ok = send_packet(CMD_HEARTBEAT, NULL, 0, 0);
		if (sent_ok) {
			gl.last_packet_sent = *now;
			pthread_mutex_unlock(&gl.mutex);
		} else {
			// Heartbeat send failed - connection is dead.
			// Unlock before GBALink_disconnect(): gl.mutex is non-recursive and
			// disconnect() re-locks it, so calling it while held self-deadlocks.
			pthread_mutex_unlock(&gl.mutex);
			GBALink_disconnect();
		}
	}
}

void GBALink_pollReceive(void) {
	if (!GBALink_isConnected()) {
		// The core's mid-frame poll may have seen the peer go and deferred the
		// notification to here (it cannot run the core's stop() inside the
		// core's own poll); by now the link no longer reads as connected.
		if (!gl.initialized)
			return;
		pthread_mutex_lock(&gl.mutex);
		bool notify = gl.pending_disconnect_notify;
		gl.pending_disconnect_notify = false;
		pthread_mutex_unlock(&gl.mutex);
		if (notify)
			GBALink_notifyDisconnected();
		return;
	}

	// Cache frame time once at start - avoids multiple gettimeofday() syscalls
	cache_frame_time();

	// Send heartbeat if needed (host only, keeps clients alive)
	GBALink_sendHeartbeatIfNeeded(get_frame_time());

	pthread_mutex_lock(&gl.mutex);

	// A heartbeat the core's mid-frame poll read is echoed here, where
	// send_packet may block.
	if (gl_ls.hb_echo_owed) {
		gl_ls.hb_echo_owed = false;
		if (gl.mode == GBALINK_CLIENT)
			send_packet(CMD_HEARTBEAT, NULL, 0, 0);
	}

	// Check for incoming packets with short timeout
	PacketHeader hdr;
	uint8_t data[RECV_BUFFER_SIZE];
	// RECV_BUFFER_SIZE is 2048, well within uint16_t range
	uint16_t max_recv = RECV_BUFFER_SIZE;
	int packets_this_poll = 0;

	while (packets_this_poll < MAX_PACKETS_PER_POLL && !receive_queues_full() &&
		   recv_packet(&hdr, data, max_recv, 0)) {
		if (hdr.cmd == CMD_SIO_DATA) {
			// Queue packet for delivery to core (lockstep packets to gl_ls)
			// Note: hdr.size is validated by recv_packet to be <= RECV_BUFFER_SIZE
			queue_received(data, hdr.size, hdr.client_id);
			packets_this_poll++;
		} else if (hdr.cmd == CMD_HEARTBEAT) {
			// Heartbeat received - timestamp already updated in recv_packet.
			// CLIENT echoes it back: the game sends no RFU traffic until its
			// wireless features are engaged, and with boot-time pairing (the
			// pre-launch wizard) that idle stretch routinely exceeds
			// GBALINK_CONNECTION_TIMEOUT_MS - without an echo the HOST's
			// receive clock starves on pure silence and it drops the link
			// before the players ever reach the Union Room. One echo per
			// host heartbeat (500ms), so no ping-pong amplification.
			if (gl.mode == GBALINK_CLIENT)
				send_packet(CMD_HEARTBEAT, NULL, 0, 0);
		} else if (hdr.cmd == CMD_PAUSE) {
			note_peer_pause(data, hdr.size);
		} else if (hdr.cmd == CMD_DISCONNECT) {
			// Remote sent explicit disconnect command
			gbalink_handle_remote_gone(true);
			break;
		}
	}

	// Check for deferred disconnect notification (set by recv_packet)
	bool need_disconnect_notify = gl.pending_disconnect_notify;
	gl.pending_disconnect_notify = false;

	pthread_mutex_unlock(&gl.mutex);

	// Process deferred notification after mutex release to avoid holding lock during callbacks
	if (need_disconnect_notify) {
		GBALink_notifyDisconnected();
	}
}

// Atomic get-and-consume: copies the packet into caller buffer while holding the lock
// so mid-frame SIO callbacks cannot overwrite the slot before delivery completes.
static bool GBALink_popPendingPacket(void* out_buf, size_t buf_cap, size_t* out_len, uint16_t* client_id) {
	pthread_mutex_lock(&gl.mutex);
	if (gl.pending_count == 0) {
		pthread_mutex_unlock(&gl.mutex);
		return false;
	}
	ReceivedPacket* pkt = &gl.pending_packets[gl.pending_read_idx];
	size_t copy_len = pkt->len <= buf_cap ? pkt->len : buf_cap;
	if (copy_len > 0 && out_buf)
		memcpy(out_buf, pkt->data, copy_len);
	*out_len = copy_len;
	if (client_id)
		*client_id = pkt->client_id;
	// Consume immediately
	gl.pending_read_idx = (gl.pending_read_idx + 1) % MAX_PENDING_PACKETS;
	gl.pending_count--;
	pthread_mutex_unlock(&gl.mutex);
	return true;
}

// Poll network and deliver packets to core (call each frame before core.run())
void GBALink_pollAndDeliverPackets(void) {
	if (!gl.netpacket_active)
		return;

	siolink_drain(deliver_to_core, NULL);

	// Poll for incoming TCP data
	GBALink_pollReceive();

	// Lockstep packets that came over TCP since the last mid-frame poll.
	uint8_t ls[LS_PENDING][SIOLS_MSG_SIZE];
	pthread_mutex_lock(&gl.mutex);
	int nls = take_ls_queue(ls);
	pthread_mutex_unlock(&gl.mutex);
	for (int i = 0; i < nls; i++)
		deliver_to_core(ls[i], SIOLS_MSG_SIZE, NULL);

	// Deliver pending packets to core
	// Copy out under mutex so mid-frame callbacks cannot race the ring slot
	uint8_t pkt_buf[sizeof(gl.pending_packets[0].data)];
	size_t pkt_len;

	int packets_delivered = 0;
	while (packets_delivered < GBALINK_MAX_PACKETS_PER_FRAME &&
		   GBALink_popPendingPacket(pkt_buf, sizeof(pkt_buf), &pkt_len, NULL)) {
		// In direct 2-player TCP, any received packet is from the remote peer
		if (gl.core_callbacks.receive) {
			note_delivery(pkt_buf, pkt_len);
			gl.core_callbacks.receive(pkt_buf, pkt_len, gl.remote_client_id);
		}
		packets_delivered++;
	}
}
