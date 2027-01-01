// GBA Link connection: hosting (listen thread and handshake), joining, and tearing the TCP link down.

#include "gbalink.h"
#include "gbalink_internal.h"
#include "gbalink_mode.h"
#include "minarch.h"
#include "network_common.h"
#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static void* listen_thread_func(void* arg);

//////////////////////////////////////////////////////////////////////////////
// Helper Functions
//////////////////////////////////////////////////////////////////////////////

// GBALink-specific TCP configuration:
// - 32KB buffers: smaller for faster congestion feedback on WiFi
//   (large buffers hide congestion = bufferbloat, causing delayed failure detection)
//   GBA packets are small (16-104 bytes), so 32KB handles bursts without masking issues
// - 1ms recv timeout for RFU sub-frame timing
// - Keepalive enabled for dead connection detection
static const NET_TCPConfig GBALINK_TCP_CONFIG = {
	.buffer_size = 32768,	 // 32KB - smaller for faster WiFi congestion feedback
	.recv_timeout_us = 1000, // 1ms timeout for RFU timing
	.enable_keepalive = true};

//////////////////////////////////////////////////////////////////////////////
// Host Mode
//////////////////////////////////////////////////////////////////////////////

int GBALink_startHost(const char* hotspot_ip, const char* link_mode, const char* peer_ip) {
	LOG_info("GBALink: HOST startHost() hotspot=%s link_mode=%s has_callbacks=%d\n",
			 hotspot_ip ? hotspot_ip : "NULL", link_mode ? link_mode : "NULL",
			 gl.has_core_callbacks);
	GBALink_init(); // Lazy init
	if (gl.mode != GBALINK_OFF) {
		LOG_info("GBALink: HOST already in mode %d, aborting\n", gl.mode);
		return -1;
	}

	// Set link mode for client synchronization (must be after init to avoid being cleared)
	GBALink_setLinkMode(link_mode);
	snprintf(gl.allowed_ip, sizeof(gl.allowed_ip), "%s", peer_ip ? peer_ip : "");

	if (hotspot_ip)
		gl.using_hotspot = true;

	// Create TCP listen socket using shared utility
	gl.listen_fd = NET_createListenSocket(gl.port, NULL, 0);
	if (gl.listen_fd < 0) {
		if (hotspot_ip) {
			gl.using_hotspot = false;
		}
		return -1;
	}

	// Start listen thread
	gl.running = true;
	if (pthread_create(&gl.listen_thread, NULL, listen_thread_func, NULL) != 0) {
		gl.running = false;
		gl.listen_thread = 0;
		close(gl.listen_fd);
		gl.listen_fd = -1;
		if (hotspot_ip)
			gl.using_hotspot = false;
		return -1;
	}

	gl.mode = GBALINK_HOST;
	gl.state = GBALINK_STATE_WAITING;
	gl.local_client_id = 0; // Host is always client 0

	char local_ip[16];
	NET_getLocalIP(local_ip, sizeof(local_ip));
	LOG_info("GBALink: HOST listening on %s:%d has_callbacks=%d\n", hotspot_ip ? hotspot_ip : local_ip, gl.port,
			 gl.has_core_callbacks);
	return 0;
}

int GBALink_stopHostFast(void) {
	if (gl.mode != GBALINK_HOST)
		return -1;

	gl.running = false;

	// Wake the listen thread's select; the fd is closed only after the join, so
	// the thread never selects or accepts on a closed (or reused) fd number
	if (gl.listen_fd >= 0)
		shutdown(gl.listen_fd, SHUT_RDWR);

	if (gl.listen_thread) {
		// Thread will exit via gl.running check - no pthread_cancel needed
		// (pthread_cancel can leave mutex/fd in undefined state)
		pthread_join(gl.listen_thread, NULL);
		gl.listen_thread = 0;
	}

	if (gl.listen_fd >= 0) {
		close(gl.listen_fd);
		gl.listen_fd = -1;
	}

	GBALink_disconnect();

	gl.using_hotspot = false;
	gl.mode = GBALINK_OFF;
	gl.state = GBALINK_STATE_IDLE;
	return 0;
}

// Called with gl.mutex held when the remote side is gone (explicit CMD_DISCONNECT,
// orderly close, or fatal socket error). sync_notify: pollReceive can drop the
// mutex and notify inline; recv_packet must defer via pending_disconnect_notify.
void gbalink_handle_remote_gone(bool sync_notify) {
	GBALinkMode prev_mode = gl.mode;
	close(gl.tcp_fd);
	gl.tcp_fd = -1;
	gl.core_registered = false;

	if (prev_mode == GBALINK_CLIENT) {
		gl.mode = GBALINK_OFF;
		gl.state = GBALINK_STATE_DISCONNECTED;
		if (sync_notify) {
			pthread_mutex_unlock(&gl.mutex);
			GBALink_notifyDisconnected();
			pthread_mutex_lock(&gl.mutex);
			// Verify state wasn't corrupted during callback
			if (gl.mode != GBALINK_OFF || gl.state != GBALINK_STATE_DISCONNECTED) {
				gl.mode = GBALINK_OFF;
				gl.state = GBALINK_STATE_DISCONNECTED;
			}
		} else {
			gl.pending_disconnect_notify = true; // Defer until mutex released
		}
	} else if (prev_mode == GBALINK_HOST) {
		gl.state = GBALINK_STATE_WAITING;
		if (sync_notify) {
			pthread_mutex_unlock(&gl.mutex);
			GBALink_notifyDisconnected();
			pthread_mutex_lock(&gl.mutex);
		} else {
			gl.pending_disconnect_notify = true;
		}
	}
}

static void* listen_thread_func(void* arg) {
	(void)arg;

	while (gl.running && gl.listen_fd >= 0) {
		// Check for incoming connection
		if (gl.state == GBALINK_STATE_WAITING && gl.listen_fd >= 0) {
			fd_set fds;
			FD_ZERO(&fds);
			FD_SET(gl.listen_fd, &fds);

			struct timeval tv = {.tv_sec = 0, .tv_usec = 100000}; // 100ms timeout
			int sel_result = select(gl.listen_fd + 1, &fds, NULL, NULL, &tv);
			if (sel_result < 0 || !gl.running)
				break; // Socket closed or stopping
			if (sel_result > 0) {
				struct sockaddr_in client_addr;
				socklen_t len = sizeof(client_addr);

				int fd = accept(gl.listen_fd, (struct sockaddr*)&client_addr, &len);
				if (fd >= 0) {
					fcntl(fd, F_SETFD, FD_CLOEXEC);
					char client_ip[16];
					inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
					LOG_info("GBALink: HOST accept() got connection from %s\n", client_ip);
					// only the device the wizard paired with may join; anyone else is dropped and we keep listening
					if (gl.allowed_ip[0] && strcmp(client_ip, gl.allowed_ip) != 0) {
						LOG_info("GBALink: HOST ignoring %s (paired with %s)\n", client_ip, gl.allowed_ip);
						close(fd);
						continue;
					}

					pthread_mutex_lock(&gl.mutex);
					bool waiting = gl.state == GBALINK_STATE_WAITING;
					pthread_mutex_unlock(&gl.mutex);
					if (!waiting) {
						LOG_info("GBALink: HOST rejecting - not in WAITING state\n");
						close(fd);
						continue;
					}

					// Configure TCP socket using GBALink-specific settings
					NET_configureTCPSocket(fd, &GBALINK_TCP_CONFIG);

					// Wait for client's READY signal (5 second timeout) on the
					// still-private fd, without gl.mutex: holding it here
					// stalled every GBALink call of the running game until a
					// slow or hung client answered.
					LOG_info("GBALink: HOST waiting for client READY signal...\n");
					bool client_ready = gbalink_wait_cmd(fd, CMD_READY, 5000, &gl.running) == 1;
					LOG_info("GBALink: HOST client_ready=%d\n", client_ready);
					if (!client_ready) {
						LOG_error("GBALink: HOST timeout waiting for client READY\n");
						// Send DISCONNECT so client knows we rejected them
						PacketHeader bye = {.cmd = CMD_DISCONNECT};
						NET_sendAll(fd, &bye, sizeof(bye), 100);
						close(fd);
						continue;
					}

					pthread_mutex_lock(&gl.mutex);
					if (gl.state != GBALINK_STATE_WAITING || !gl.running) {
						LOG_info("GBALink: HOST rejecting - no longer WAITING\n");
						close(fd);
						pthread_mutex_unlock(&gl.mutex);
						continue;
					}

					gl.tcp_fd = fd;

					gl.state = GBALINK_STATE_CONNECTED;
					gl.pending_count = 0;
					reset_ls_queue();
					gl.pending_read_idx = 0;
					gl.pending_write_idx = 0;
					gl.stream_buf_read_idx = 0;
					gl.stream_buf_write_idx = 0;
					gl.stream_buf_skip = 0;
					struct timeval now;
					gettimeofday(&now, NULL);
					gl.last_packet_sent = now;
					gl.last_packet_received = now;

					// Send READY back to client with link mode for synchronization
					// Link mode is sent so client can match host's gpsp_serial setting
					uint16_t mode_len = gl.link_mode[0] ? (uint16_t)(strlen(gl.link_mode) + 1) : 0;
					send_packet(CMD_READY, gl.link_mode, mode_len, 0);

					// Verify state hasn't changed during handshake
					// (main thread could have disconnected during mutex release in send_packet)
					if (gl.tcp_fd < 0 || gl.state != GBALINK_STATE_CONNECTED) {
						// Connection was interrupted during handshake
						pthread_mutex_unlock(&gl.mutex);
						continue;
					}

					// Set flag for main thread to process (core callbacks must run on main thread)
					// Memory barrier ensures all state writes are visible before flag is set
					__sync_synchronize();
					gl.pending_host_connected = true;
					LOG_info("GBALink: HOST handshake complete, pending_host_connected=true\n");

					pthread_mutex_unlock(&gl.mutex);
				}
			}
		} else {
			usleep(50000); // 50ms
		}
	}

	return NULL;
}

//////////////////////////////////////////////////////////////////////////////
// Client Mode
//////////////////////////////////////////////////////////////////////////////

int GBALink_connectToHost(const char* ip, uint16_t port) {
	LOG_info("GBALink: CLIENT connectToHost(%s:%d) called\n", ip, port);
	GBALink_init(); // Lazy init
	if (gl.mode != GBALINK_OFF) {
		LOG_info("GBALink: CLIENT already in mode %d, aborting\n", gl.mode);
		return -1;
	}

	char local_ip[16];
	NET_getLocalIP(local_ip, sizeof(local_ip));
	LOG_info("GBALink: CLIENT local_ip=%s\n", local_ip);

	gl.tcp_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (gl.tcp_fd < 0) {
		LOG_info("GBALink: CLIENT socket() failed errno=%d\n", errno);
		return -1;
	}
	fcntl(gl.tcp_fd, F_SETFD, FD_CLOEXEC);

	struct sockaddr_in addr = {0};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);

	if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
		close(gl.tcp_fd);
		gl.tcp_fd = -1;
		return -1;
	}

	gl.state = GBALINK_STATE_CONNECTING;

	// Connect with timeout
	struct timeval tv = {.tv_sec = 5, .tv_usec = 0};
	setsockopt(gl.tcp_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

	if (connect(gl.tcp_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		LOG_info("GBALink: CLIENT connect() failed errno=%d\n", errno);
		close(gl.tcp_fd);
		gl.tcp_fd = -1;
		gl.state = GBALINK_STATE_ERROR;
		return -1;
	}

	LOG_info("GBALink: CLIENT TCP connected to %s:%d\n", ip, port);

	// Configure TCP socket using GBALink-specific settings
	NET_configureTCPSocket(gl.tcp_fd, &GBALINK_TCP_CONFIG);

	gl.port = port;
	gl.mode = GBALINK_CLIENT;
	gl.state = GBALINK_STATE_CONNECTED;
	gl.local_client_id = 1; // Client is always client 1

	// A host that closed an earlier attempt left this set: it would end the new session at its first update
	gl.pending_disconnect_notify = false;
	gl.pending_count = 0;
	reset_ls_queue();
	gl.pending_read_idx = 0;
	gl.pending_write_idx = 0;
	gl.stream_buf_read_idx = 0;
	gl.stream_buf_write_idx = 0;
	gl.stream_buf_skip = 0;
	struct timeval now;
	gettimeofday(&now, NULL);
	gl.last_packet_sent = now;
	gl.last_packet_received = now;

	// Send READY signal to host and wait for host's READY
	pthread_mutex_lock(&gl.mutex);
	send_packet(CMD_READY, NULL, 0, gl.local_client_id);
	pthread_mutex_unlock(&gl.mutex);

	// Set socket receive timeout for handshake (5 seconds)
	// This helps detect dead connections during handshake
	struct timeval handshake_timeout = {.tv_sec = 5, .tv_usec = 0};
	setsockopt(gl.tcp_fd, SOL_SOCKET, SO_RCVTIMEO, &handshake_timeout, sizeof(handshake_timeout));

	// Wait for host's READY signal (with timeout - 5 seconds = 100 x 50ms)
	bool host_ready = false;
	bool needs_reload = false;
	for (int attempts = 0; attempts < 100; attempts++) {
		PacketHeader hdr;
		uint8_t data[64];
		pthread_mutex_lock(&gl.mutex);
		bool got_packet = recv_packet(&hdr, data, sizeof(data), 50);
		pthread_mutex_unlock(&gl.mutex);

		if (got_packet) {
			if (hdr.cmd == CMD_READY) {
				// Extract link mode from payload and check if it differs from client
				if (hdr.size > 0 && hdr.size < sizeof(data)) {
					data[hdr.size] = '\0'; // Ensure null-terminated
					const char* host_link_mode = (const char*)data;
					const char* key = gbalink_link_mode_key(gl.core_name);
					const char* client_mode = key ? minarch_getCoreOptionValue(key) : NULL;
					// A different mode needs a reload (gpsp reads it only at load)
					if (gbalink_adopt_host_mode(gl.core_name, host_link_mode, client_mode,
												getenv("NETPLAY_CAPS"), getenv("NETPLAY_PEER_CAPS"))) {
						strncpy(gl.pending_link_mode, host_link_mode, sizeof(gl.pending_link_mode) - 1);
						gl.pending_link_mode[sizeof(gl.pending_link_mode) - 1] = '\0';
						gl.needs_reload = true;
						needs_reload = true;
					}
				}
				host_ready = true;
				break;
			} else if (hdr.cmd == CMD_DISCONNECT) {
				// Host rejected us during handshake
				LOG_error("GBALink: Host sent DISCONNECT during handshake\n");
				close(gl.tcp_fd);
				gl.tcp_fd = -1;
				gl.mode = GBALINK_OFF;
				gl.state = GBALINK_STATE_ERROR;
				return GBALINK_CONNECT_ERROR;
			}
		}
	}

	if (!host_ready) {
		LOG_error("GBALink: CLIENT timeout waiting for host READY\n");
		close(gl.tcp_fd);
		gl.tcp_fd = -1;
		gl.mode = GBALINK_OFF;
		gl.state = GBALINK_STATE_ERROR;
		return GBALINK_CONNECT_ERROR;
	}

	// Restore normal timeout after successful handshake
	struct timeval normal_timeout = {.tv_sec = 0, .tv_usec = GBALINK_TCP_CONFIG.recv_timeout_us};
	setsockopt(gl.tcp_fd, SOL_SOCKET, SO_RCVTIMEO, &normal_timeout, sizeof(normal_timeout));

	// Link modes differ: the caller applies the host's mode and reloads the game
	// before the netpacket session starts
	if (needs_reload) {
		return GBALINK_CONNECT_NEEDS_RELOAD;
	}

	// Now both sides are ready - notify minarch to start netpacket session
	GBALink_notifyConnected(0);

	return GBALINK_CONNECT_OK;
}

void GBALink_disconnect(void) {
	GBALinkMode prev_mode = gl.mode;

	// Notify minarch to stop netpacket session first
	GBALink_notifyDisconnected();

	pthread_mutex_lock(&gl.mutex);
	if (gl.tcp_fd >= 0) {
		send_packet(CMD_DISCONNECT, NULL, 0, 0);
		// send_packet re-acquires mutex, so we still hold it here
		close(gl.tcp_fd);
		gl.tcp_fd = -1;
	}

	// Always clear core_registered to prevent timeout checks
	gl.core_registered = false;

	if (prev_mode == GBALINK_HOST) {
		gl.state = GBALINK_STATE_WAITING;
	} else {
		gl.mode = GBALINK_OFF;
		gl.state = GBALINK_STATE_DISCONNECTED;
	}

	gl.pending_count = 0;
	reset_ls_queue();
	gl.stream_buf_read_idx = 0;
	gl.stream_buf_write_idx = 0;
	gl.stream_buf_skip = 0;
	pthread_mutex_unlock(&gl.mutex);
}
