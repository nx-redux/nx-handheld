/*
 * NXRedux GBA Link Module
 * Implements GBA Wireless Adapter (RFU) emulation over WiFi
 *
 * This module provides a transport layer for the libretro netpacket interface,
 * allowing gpSP to use its built-in Wireless Adapter (RFU) emulation over TCP.
 *
 * gpSP has complete RFU support (rfu.c) that handles the complex
 * wireless adapter protocol used by Pokemon games for trading and battles.
 *
 * Unlike netplay (input synchronization), GBA Link:
 * - Uses gpSP's native RFU timing and protocol
 * - Each device runs its own save file and game state
 * - Only wireless adapter packets are exchanged (not inputs)
 *
 * Supported features via gpSP:
 * - Pokemon trading (FireRed/LeafGreen/Ruby/Sapphire/Emerald)
 * - Pokemon battles (Union Room)
 *
 * mGBA uses the same transport for a real link cable (the lockstep driver in
 * all/cores/sio_lockstep), over the USB Cable only.
 */

#define _GNU_SOURCE // For strcasecmp

#include "gbalink.h"
#include "gbalink_internal.h"
#include "gbalink_mode.h"
#include "minarch.h"
#include "netplay_helper.h"
#include "api.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <arpa/inet.h>

// Connection timeout - disconnect if no packets received for this long
// 60 seconds provides headroom for:
// - WiFi latency spikes and packet loss
// - Game auto-saves (Pokemon saves when entering Union Room, etc.)
// - Long RFU protocol pauses during room transitions
// Real disconnections are still detected via TCP errors and heartbeat failures
#define GBALINK_CONNECTION_TIMEOUT_MS 60000

GBALinkContext gl = {0};

//////////////////////////////////////////////////////////////////////////////
// Performance Optimization Helpers
//////////////////////////////////////////////////////////////////////////////

// Cache frame time - call once at start of frame to avoid multiple gettimeofday() syscalls
void cache_frame_time(void) {
	gettimeofday(&gl.frame_time, NULL);
	gl.frame_time_valid = true;
}

// Get cached frame time (falls back to fresh call if not cached)
const struct timeval* get_frame_time(void) {
	if (!gl.frame_time_valid) {
		cache_frame_time();
	}
	return &gl.frame_time;
}

// Compact stream buffer if needed - consolidates fragmented buffer space
// (gbalink_stream.h: past the halfway point, or when the end is full)
static void compact_stream_buffer_if_needed(size_t min_space_needed) {
	gbalink_stream_compact(gl.stream_buf, sizeof(gl.stream_buf), &gl.stream_buf_read_idx, &gl.stream_buf_write_idx,
						   min_space_needed);
}

//////////////////////////////////////////////////////////////////////////////
// Initialization
//////////////////////////////////////////////////////////////////////////////

void GBALink_init(void) {
	if (gl.initialized)
		return;

	// Preserve core callbacks - they may have been set before init
	// (core registers callbacks in retro_init, before GBALink session starts)
	struct retro_netpacket_callback saved_callbacks = gl.core_callbacks;
	bool saved_has_callbacks = gl.has_core_callbacks;
	char saved_core_name[sizeof(gl.core_name)];
	memcpy(saved_core_name, gl.core_name, sizeof(saved_core_name));

	memset(&gl, 0, sizeof(gl));

	// Restore core callbacks
	gl.core_callbacks = saved_callbacks;
	gl.has_core_callbacks = saved_has_callbacks;
	memcpy(gl.core_name, saved_core_name, sizeof(gl.core_name));

	gl.mode = GBALINK_OFF;
	gl.state = GBALINK_STATE_IDLE;
	gl.tcp_fd = -1;
	gl.listen_fd = -1;
	gl.port = GBALINK_DEFAULT_PORT;
	pthread_mutex_init(&gl.mutex, NULL);
	gl.initialized = true;
}

void GBALink_quit(void) {
	if (!gl.initialized)
		return;

	// Capture hotspot state before cleanup (under mutex for our state)
	pthread_mutex_lock(&gl.mutex);
	bool was_host = (gl.mode == GBALINK_HOST);
	bool needs_hotspot_cleanup = gl.using_hotspot;
	pthread_mutex_unlock(&gl.mutex);

	GBALink_disconnect();
	GBALink_stopHostFast();

	// Handle hotspot cleanup asynchronously
	if (needs_hotspot_cleanup) {
		stopHotspotAndRestoreWiFiAsync(was_host);
	}

	pthread_mutex_destroy(&gl.mutex);
	gl.initialized = false;
}

bool GBALink_checkCoreSupport(const char* core_name) {
	// Cores that link through the netpacket interface. gpSP: Wireless Adapter
	// (RFU), per-game fakes and the real cable; mGBA: the real cable over USB.
	// core_name is derived from the .so filename (e.g., "gpsp" from "gpsp_libretro.so")
	bool supported = strcasecmp(core_name, "gpsp") == 0 || strcasecmp(core_name, "mgba") == 0;
	snprintf(gl.core_name, sizeof(gl.core_name), "%s", supported ? core_name : "");
	return supported;
}

// Set the link mode to synchronize with client
// Called before hosting to capture the current gpsp_serial value
void GBALink_setLinkMode(const char* mode) {
	if (mode) {
		strncpy(gl.link_mode, mode, sizeof(gl.link_mode) - 1);
		gl.link_mode[sizeof(gl.link_mode) - 1] = '\0';
	} else {
		gl.link_mode[0] = '\0';
	}
}

void GBALink_clearPendingReload(void) {
	gl.needs_reload = false;
	gl.pending_link_mode[0] = '\0';
}

// Apply the host's pending link mode for this session only: the joiner's saved
// config keeps its own mode. gpsp ignores runtime option changes, so the
// caller must reload the game for gpsp to pick it up
void GBALink_applyPendingLinkMode(void) {
	const char* key = gbalink_link_mode_key(gl.core_name);
	if (key && gl.needs_reload && gl.pending_link_mode[0]) {
		minarch_setCoreOptionValueForSession(key, gl.pending_link_mode);
		GBALink_clearPendingReload();
	}
}

//////////////////////////////////////////////////////////////////////////////
// Netpacket Session (arms the receive timeout)
//////////////////////////////////////////////////////////////////////////////

void GBALink_onNetpacketStart(uint16_t client_id) {
	pthread_mutex_lock(&gl.mutex);
	gl.core_registered = true;
	gl.local_client_id = client_id;
	// Reset packet timestamps to start fresh timeout window after handshake
	struct timeval now;
	gettimeofday(&now, NULL);
	gl.last_packet_sent = now;
	gl.last_packet_received = now;
	pthread_mutex_unlock(&gl.mutex);
}

void GBALink_onNetpacketStop(void) {
	pthread_mutex_lock(&gl.mutex);
	gl.core_registered = false;
	pthread_mutex_unlock(&gl.mutex);
}

//////////////////////////////////////////////////////////////////////////////
// Status Functions
//////////////////////////////////////////////////////////////////////////////

bool GBALink_isConnected(void) {
	if (!gl.initialized)
		return false;
	pthread_mutex_lock(&gl.mutex);
	bool connected = gl.tcp_fd >= 0 && gl.state == GBALINK_STATE_CONNECTED;
	pthread_mutex_unlock(&gl.mutex);
	return connected;
}

void GBALink_update(void) {
	if (!gl.initialized)
		return;
	pthread_mutex_lock(&gl.mutex);

	// A disconnect the core's mid-frame poll deferred belongs to the session
	// before any client the listen thread accepted since: end that one first,
	// or notifyConnected(1) below finds it still active and the next
	// pollReceive stops the new session.
	if (gl.pending_disconnect_notify) {
		gl.pending_disconnect_notify = false;
		pthread_mutex_unlock(&gl.mutex);
		GBALink_notifyDisconnected();
		pthread_mutex_lock(&gl.mutex);
	}

	// Process pending host connection notification (must run on main thread)
	// The listen thread sets this flag, we process it here to ensure
	// core callbacks are called from the main thread
	if (gl.pending_host_connected) {
		LOG_info("GBALink: HOST update() processing pending_host_connected\n");
		// Memory barrier ensures we see all state from listen thread
		__sync_synchronize();
		gl.pending_host_connected = false;
		pthread_mutex_unlock(&gl.mutex);
		GBALink_notifyConnected(1); // We are host
		pthread_mutex_lock(&gl.mutex);
	}

	// Check for connection errors via socket error state
	// Only check every 10 frames to reduce syscall overhead
	// TCP errors are still caught quickly by recv/send operations
	if (gl.tcp_fd >= 0 && ++gl.error_check_counter >= 10) {
		gl.error_check_counter = 0;
		int fd = gl.tcp_fd; // Cache fd under mutex
		pthread_mutex_unlock(&gl.mutex);

		int error = 0;
		socklen_t len = sizeof(error);
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error != 0) {
			GBALink_disconnect();
			return;
		}
		pthread_mutex_lock(&gl.mutex);
	}

	// Check for connection timeout - disconnect if no packets for too long
	// This detects dead connections that TCP keepalive may miss
	// Only check AFTER handshake is complete (core_registered is set by GBALink_notifyConnected)
	if (gl.tcp_fd >= 0 && gl.state == GBALINK_STATE_CONNECTED && gl.core_registered) {
		struct timeval last_recv = gl.last_packet_received;
		pthread_mutex_unlock(&gl.mutex);

		// Use cached frame time if available, otherwise get fresh time
		const struct timeval* now = get_frame_time();

		long elapsed_ms = (now->tv_sec - last_recv.tv_sec) * 1000 +
						  (now->tv_usec - last_recv.tv_usec) / 1000;

		if (elapsed_ms > GBALINK_CONNECTION_TIMEOUT_MS) {
			LOG_info("GBALink: connection timeout (no packets received for %ldms), disconnecting\n", elapsed_ms);
			GBALink_disconnect();
			return;
		}
	} else {
		pthread_mutex_unlock(&gl.mutex);
	}
}

//////////////////////////////////////////////////////////////////////////////
// Network Helper Functions
//////////////////////////////////////////////////////////////////////////////

// Forward declaration for drain function
static void drain_receive_buffer(void);

// Send all bytes with retry logic for reliability
// Gives up after 2 seconds without progress (WiFi latency, buffer pressure)
// Critical: RFU protocol breaks if packets are dropped - must deliver all packets
// Returns false only on real errors or extended blocking
// Caller must NOT hold the mutex: drain_receive_buffer takes it
static bool send_all(int fd, const void* buf, size_t len) {
	const uint8_t* p = buf;
	int total_wait_us = 0;
	const int max_wait_us = 2000000; // 2 seconds - needs to be long enough to survive TCP deadlocks

	while (len > 0) {
		ssize_t sent = send(fd, p, len, MSG_NOSIGNAL | MSG_DONTWAIT);
		if (sent > 0) {
			p += sent;
			len -= sent;
			total_wait_us = 0; // Reset wait time on successful send
		} else if (sent < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				// Socket buffer full - wait briefly and retry
				if (total_wait_us >= max_wait_us) {
					return false;
				}

				// CRITICAL: While waiting for send buffer to clear, drain our receive buffer
				// This prevents deadlock where both sides are waiting to send but neither is receiving
				drain_receive_buffer();

				usleep(1000); // 1ms
				total_wait_us += 1000;
			} else {
				// Real error (connection closed, broken pipe, etc.)
				return false;
			}
		} else {
			// sent == 0 should not happen with TCP
			return false;
		}
	}
	return true;
}

// Drain receive buffer without holding mutex - used during send retries to prevent deadlock
// This reads from TCP socket to clear the kernel's receive buffer, allowing remote to send more
static void drain_receive_buffer(void) {
	int fd;
	pthread_mutex_lock(&gl.mutex);
	fd = gl.tcp_fd;

	// Compact buffer if needed to make space for draining (uses optimized helper)
	compact_stream_buffer_if_needed(1024);
	size_t space = sizeof(gl.stream_buf) - gl.stream_buf_write_idx;
	pthread_mutex_unlock(&gl.mutex);

	if (fd < 0 || space == 0)
		return;

	// Check if data is available
	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(fd, &fds);
	struct timeval tv = {0, 0}; // Non-blocking

	if (select(fd + 1, &fds, NULL, NULL, &tv) > 0) {
		// Read data into stream buffer (under mutex)
		pthread_mutex_lock(&gl.mutex);
		if (gl.tcp_fd >= 0) {
			space = sizeof(gl.stream_buf) - gl.stream_buf_write_idx;
			if (space > 0) {
				ssize_t ret = recv(gl.tcp_fd, gl.stream_buf + gl.stream_buf_write_idx, space, MSG_DONTWAIT);
				if (ret > 0) {
					gl.stream_buf_write_idx += ret;
				}
			}
		}
		pthread_mutex_unlock(&gl.mutex);
	}
}

// Send packet - NOTE: caller must hold mutex for shared state, but we release during I/O
bool send_packet(uint8_t cmd, const void* data, uint16_t size, uint16_t client_id) {
	if (gl.tcp_fd < 0)
		return false;

	if (!data)
		size = 0;
	if (size > RECV_BUFFER_SIZE) {
		// the peer skips a payload larger than its receive buffer, so it is not sent
		LOG_warn("GBALink: dropping a %d-byte packet (limit %d)\n", (int)size, RECV_BUFFER_SIZE);
		return true;
	}

	// Get fd before releasing mutex
	int fd = gl.tcp_fd;

	// Header and payload in one buffer: one send, never a bare header on the wire
	uint8_t buf[sizeof(PacketHeader) + RECV_BUFFER_SIZE];
	PacketHeader hdr = {
		.cmd = cmd,
		.size = htons(size),
		.client_id = htons(client_id)};
	memcpy(buf, &hdr, sizeof(hdr));
	if (size > 0)
		memcpy(buf + sizeof(hdr), data, size);

	// Release mutex during actual I/O to allow receive processing
	pthread_mutex_unlock(&gl.mutex);

	bool ok = send_all(fd, buf, sizeof(hdr) + size);

	// Re-acquire mutex before returning
	pthread_mutex_lock(&gl.mutex);

	// Validate fd is still valid (another thread could have disconnected)
	if (gl.tcp_fd < 0 || gl.tcp_fd != fd) {
		return false;
	}

	if (!ok) {
		// The stream may hold part of a packet now: shut the link down so the
		// receive side tears the session down instead of reading misaligned
		shutdown(fd, SHUT_RDWR);
		return false;
	}

	return true;
}

bool recv_packet(PacketHeader* hdr, void* data, uint16_t max_size, int timeout_ms) {
	if (gl.tcp_fd < 0)
		return false;

	// Calculate available data in buffer
	size_t available = gl.stream_buf_write_idx - gl.stream_buf_read_idx;

	// Try to read more data into our stream buffer (non-blocking)
	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(gl.tcp_fd, &fds);

	struct timeval tv = {
		.tv_sec = timeout_ms / 1000,
		.tv_usec = (timeout_ms % 1000) * 1000};

	// Only try to recv if there's data available (non-blocking check)
	if (select(gl.tcp_fd + 1, &fds, NULL, NULL, &tv) > 0) {
		// Compact buffer if needed (optimized: only when read_idx past halfway)
		compact_stream_buffer_if_needed(1024);
		size_t space_at_end = sizeof(gl.stream_buf) - gl.stream_buf_write_idx;

		if (space_at_end > 0) {
			ssize_t ret = recv(gl.tcp_fd, gl.stream_buf + gl.stream_buf_write_idx, space_at_end, MSG_DONTWAIT);
			if (ret == 0) {
				// Connection closed by remote
				gbalink_handle_remote_gone(false);
				return false;
			}
			if (ret < 0) {
				if (errno == ECONNRESET || errno == EPIPE || errno == ENOTCONN) {
					gbalink_handle_remote_gone(false);
					return false;
				}
				// EAGAIN/EWOULDBLOCK is ok, just no data right now
			} else {
				gl.stream_buf_write_idx += ret;
				available += ret;
			}
		}
	}

	// Finish discarding an oversized packet flagged on a previous call,
	// consuming its remaining bytes as they arrive so the stream stays
	// aligned on the next packet header
	if (gl.stream_buf_skip > 0) {
		size_t n = (available < gl.stream_buf_skip) ? available : gl.stream_buf_skip;
		gl.stream_buf_read_idx += n;
		gl.stream_buf_skip -= n;
		available -= n;
		if (gl.stream_buf_read_idx == gl.stream_buf_write_idx) {
			gl.stream_buf_read_idx = 0;
			gl.stream_buf_write_idx = 0;
		}
		if (gl.stream_buf_skip > 0) {
			return false; // Still discarding
		}
	}

	// Check if we have a complete header
	if (available < sizeof(PacketHeader)) {
		return false; // Need more data
	}

	// Parse header from buffer
	PacketHeader* buf_hdr = (PacketHeader*)(gl.stream_buf + gl.stream_buf_read_idx);
	hdr->cmd = buf_hdr->cmd;
	hdr->size = ntohs(buf_hdr->size);
	hdr->client_id = ntohs(buf_hdr->client_id);

	// Validate size - explicit bounds check for safety
	// Check both against max_size (caller's buffer) and RECV_BUFFER_SIZE (our buffer)
	if (hdr->size > max_size || hdr->size > RECV_BUFFER_SIZE) {
		// Oversized packet - discard just this packet (header + payload) and
		// resync on the next header. The size field is the only framing info
		// on the wire, so trust it to locate the next packet boundary;
		// resetting the whole buffer would throw away already-buffered valid
		// packets and desync the stream mid-packet.
		size_t total_skip = sizeof(PacketHeader) + (size_t)hdr->size;
		size_t n = (available < total_skip) ? available : total_skip;
		gl.stream_buf_read_idx += n;
		gl.stream_buf_skip = total_skip - n; // Remainder drained on later calls
		if (gl.stream_buf_read_idx == gl.stream_buf_write_idx) {
			gl.stream_buf_read_idx = 0;
			gl.stream_buf_write_idx = 0;
		}
		return false;
	}

	// Check if we have complete packet (header + payload)
	size_t total_size = sizeof(PacketHeader) + hdr->size;
	if (available < total_size) {
		return false; // Need more data
	}

	// Copy payload to output (bounds already validated above)
	if (hdr->size > 0 && data) {
		memcpy(data, gl.stream_buf + gl.stream_buf_read_idx + sizeof(PacketHeader), hdr->size);
	}

	// Advance read index instead of memmove - O(1) instead of O(n)
	gl.stream_buf_read_idx += total_size;

	// If buffer is now empty, reset indices to avoid accumulating offset
	if (gl.stream_buf_read_idx == gl.stream_buf_write_idx) {
		gl.stream_buf_read_idx = 0;
		gl.stream_buf_write_idx = 0;
	}

	// Update last packet received timestamp - use cached time if available
	const struct timeval* now = get_frame_time();
	gl.last_packet_received = *now;

	return true;
}

//////////////////////////////////////////////////////////////////////////////
// Core Netpacket Bridging
//////////////////////////////////////////////////////////////////////////////

// Set core netpacket callbacks (called by minarch when core registers)
void GBALink_setCoreCallbacks(const struct retro_netpacket_callback* callbacks) {
	if (callbacks) {
		gl.core_callbacks = *callbacks;
		gl.has_core_callbacks = true;
		LOG_info("GBALink: Core registered netpacket callbacks (start=%p receive=%p)\n",
				 (void*)callbacks->start, (void*)callbacks->receive);
	} else {
		memset(&gl.core_callbacks, 0, sizeof(gl.core_callbacks));
		gl.has_core_callbacks = false;
		LOG_info("GBALink: Core unregistered netpacket callbacks\n");
	}
}
