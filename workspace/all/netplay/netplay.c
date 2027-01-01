/*
 * NXRedux Netplay Module
 * Simplified implementation based on RetroArch netplay concepts
 *
 * Key design:
 * - Lockstep synchronization: both devices must have same inputs before advancing
 * - Frame buffer: circular buffer storing input history
 * - Host = Player 1, Client = Player 2 (always)
 * - Both devices run identical emulation with identical inputs
 */

#define _GNU_SOURCE // For POLLRDHUP

#include "netplay.h"
#include "netplay_ports.h"
#include "netplay_helper.h" // For stopHotspotAndRestoreWiFiAsync
#include "network_common.h"
#include "api.h" // LOG_info

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#ifndef POLLRDHUP
#define POLLRDHUP 0 // Linux-only; the desktop (macOS) build gets the close as POLLHUP, which it must ask for
#endif

// Network commands
enum {
	CMD_INPUT = 0x01,	  // Input data for a frame
	CMD_STATE_HDR = 0x03, // State header (size)
	CMD_STATE_ACK = 0x05, // State received OK
	CMD_DISCONNECT = 0x08,
	CMD_READY = 0x09,	  // Ready to play
	CMD_PAUSE = 0x0A,	  // Player paused (menu opened)
	CMD_RESUME = 0x0B,	  // Player resumed (menu closed)
	CMD_KEEPALIVE = 0x0C, // Keepalive during stall to prevent timeout
};

// Frame input entry
typedef struct {
	uint32_t frame;
	uint16_t p1_input;						// Host input (always Player 1)
	uint16_t p2_input;						// Client input (always Player 2)
	int16_t p1_analog[NETPLAY_ANALOG_AXES]; // Host sticks (netplay_ports.h slots)
	int16_t p2_analog[NETPLAY_ANALOG_AXES]; // Client sticks
	bool have_p1;
	bool have_p2;
} FrameInput;

// How long a half-received packet, or a send that makes no progress, may
// stall before the link is treated as dead (a pulled cable otherwise blocks
// the emulator thread for good).
#define NETPLAY_PACKET_TIMEOUT_MS 2000
// The same for the savestate transfer at sync time (no progress for this long)
#define NETPLAY_STATE_TIMEOUT_MS 5000
// How long the other side may be silent while the session starts. Its keepalives (its menu is open) restart it.
#define NETPLAY_SYNC_TIMEOUT_MS 10000
// The host's whole wait for the ACK: it blocks the emulator thread, so keepalives cannot stretch it for ever
#define NETPLAY_ACK_TOTAL_MS 30000
// Largest payload a packet may carry; anything bigger is a corrupt stream
#define NETPLAY_MAX_PAYLOAD 4096

// Packet header
typedef struct __attribute__((packed)) {
	uint8_t cmd;
	uint32_t frame;
	uint16_t size;
} PacketHeader;

// Input packet: buttons plus both sticks, so analog games stay in lockstep.
// Network byte order. A layout change needs a new WIZ_PROTO_VERSION: only the
// wizard's HELLO keeps incompatible builds apart.
typedef struct __attribute__((packed)) {
	uint16_t input;
	int16_t analog[NETPLAY_ANALOG_AXES];
} InputPacket;

// Main netplay state
static struct {
	NetplayMode mode;
	NetplayState state;

	// Sockets
	int tcp_fd;	   // Main TCP connection
	int listen_fd; // Server listen socket

	// Connection info
	char allowed_ip[16]; // host: the one peer the wizard paired with ("" = anyone)
	uint16_t port;

	// Frame synchronization
	uint32_t self_frame; // Our current frame
	uint32_t run_frame;	 // Frame we're executing

	// Circular frame buffer
	FrameInput frame_buffer[NETPLAY_FRAME_BUFFER_SIZE];

	// Local input for current frame
	uint16_t local_input;
	int16_t local_analog[NETPLAY_ANALOG_AXES];

	// State sync flags
	bool needs_state_sync;
	int presync_frames; // frames each side runs on its own before the state sync (a core that takes no state until it ran)
	int presync_done;
	bool state_incoming;	// joiner: the host's state header was read, the state is next on the socket
	uint32_t incoming_size; // the size it announced
	uint64_t sync_heard_ms; // joiner: when the host was last heard while waiting for that header; 0 = not waiting yet

	NetplayEnd end; // why the last session ended, until Netplay_takeEnd

	// Threading
	pthread_t listen_thread;
	pthread_mutex_t mutex;
	volatile bool running;

	uint64_t stall_start_ms; // monotonic; 0 while not stalled
	uint64_t keepalive_ms;	 // last keepalive sent

	// Hotspot mode
	bool using_hotspot;

	// Pause state (for menu)
	bool local_paused;	// We have paused (menu open)
	bool remote_paused; // Remote player has paused

	// Initialization flag
	bool initialized;

} np = {0};

// Forward declarations
static bool send_packet(uint8_t cmd, uint32_t frame, const void* data, uint16_t size);
static bool recv_packet(PacketHeader* hdr, void* data, uint16_t max_size, int timeout_ms);
static void send_input(uint32_t frame);
static void* listen_thread_func(void* arg);
static FrameInput* get_frame_slot(uint32_t frame);
static void init_frame_buffer(void);
static void handle_recv_disconnect(int fd);

// The first reason stays: what follows it is only the clean-up.
static void note_end(NetplayEnd why) {
	if (np.end == NETPLAY_END_NONE)
		np.end = why;
}

static uint64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

//////////////////////////////////////////////////////////////////////////////
// Initialization
//////////////////////////////////////////////////////////////////////////////

void Netplay_init(void) {
	if (np.initialized)
		return;

	memset(&np, 0, sizeof(np));
	np.mode = NETPLAY_OFF;
	np.state = NETPLAY_STATE_IDLE;
	np.tcp_fd = -1;
	np.listen_fd = -1;
	np.port = NETPLAY_DEFAULT_PORT;
	pthread_mutex_init(&np.mutex, NULL);
	np.initialized = true;
}

void Netplay_quit(void) {
	if (!np.initialized)
		return;

	// Capture hotspot state before cleanup
	bool was_host = (np.mode == NETPLAY_HOST);
	bool needs_hotspot_cleanup = np.using_hotspot;

	Netplay_disconnect();
	Netplay_stopHostFast();

	// Handle hotspot cleanup asynchronously
	if (needs_hotspot_cleanup) {
		stopHotspotAndRestoreWiFiAsync(was_host);
	}

	pthread_mutex_destroy(&np.mutex);
	np.initialized = false;
}

bool Netplay_checkCoreSupport(const char* core_name) {
	// These cores have been tested and work with frame-synchronized netplay
	// core_name is derived from the .so filename (e.g., "fbneo" from "fbneo_libretro.so")
	if (strcasecmp(core_name, "fbneo") == 0 ||
		strcasecmp(core_name, "fceumm") == 0 ||
		strcasecmp(core_name, "snes9x") == 0 ||
		strcasecmp(core_name, "mednafen_supafaust") == 0 ||
		strcasecmp(core_name, "picodrive") == 0 ||
		strcasecmp(core_name, "genesis_plus_gx") == 0 ||
		strcasecmp(core_name, "pcsx_rearmed") == 0 ||
		strcasecmp(core_name, "swanstation") == 0 ||
		strcasecmp(core_name, "mupen64plus_next") == 0) {
		return true;
	}
	return false;
}

//////////////////////////////////////////////////////////////////////////////
// Helper Functions
//////////////////////////////////////////////////////////////////////////////

static FrameInput* get_frame_slot(uint32_t frame) {
	return &np.frame_buffer[frame & NETPLAY_FRAME_MASK];
}

static void init_frame_slot(uint32_t frame) {
	FrameInput* slot = get_frame_slot(frame);
	slot->frame = frame;
	slot->p1_input = 0;
	slot->p2_input = 0;
	memset(slot->p1_analog, 0, sizeof(slot->p1_analog));
	memset(slot->p2_analog, 0, sizeof(slot->p2_analog));
	slot->have_p1 = false;
	slot->have_p2 = false;
}

// Our buttons and sticks for a future frame, in network byte order.
static void send_input(uint32_t frame) {
	InputPacket pkt = {.input = htons(np.local_input)};
	for (int i = 0; i < NETPLAY_ANALOG_AXES; i++)
		pkt.analog[i] = (int16_t)htons((uint16_t)np.local_analog[i]);
	send_packet(CMD_INPUT, frame, &pkt, sizeof(pkt));
}

static void init_frame_buffer(void) {
	for (int i = 0; i < NETPLAY_FRAME_BUFFER_SIZE; i++) {
		init_frame_slot(i);
	}
}

//////////////////////////////////////////////////////////////////////////////
// Host Mode
//////////////////////////////////////////////////////////////////////////////

int Netplay_startHost(const char* hotspot_ip, const char* peer_ip) {
	Netplay_init(); // Lazy init
	if (np.mode != NETPLAY_OFF) {
		return -1;
	}
	snprintf(np.allowed_ip, sizeof(np.allowed_ip), "%s", peer_ip ? peer_ip : "");

	if (hotspot_ip)
		np.using_hotspot = true;

	// Create TCP listen socket using shared utility
	np.listen_fd = NET_createListenSocket(np.port, NULL, 0);
	if (np.listen_fd < 0) {
		if (hotspot_ip) {
			np.using_hotspot = false;
		}
		return -1;
	}

	// Start listen thread
	np.running = true;
	if (pthread_create(&np.listen_thread, NULL, listen_thread_func, NULL) != 0) {
		np.running = false;
		np.listen_thread = 0;
		close(np.listen_fd);
		np.listen_fd = -1;
		if (hotspot_ip)
			np.using_hotspot = false;
		return -1;
	}

	np.mode = NETPLAY_HOST;
	np.state = NETPLAY_STATE_WAITING;
	np.needs_state_sync = true;

	return 0;
}

int Netplay_stopHostFast(void) {
	if (np.mode != NETPLAY_HOST)
		return -1;

	np.running = false;

	// Wake up listen thread by closing listen socket (causes select to return)
	// This is safer than pthread_cancel which may leave resources inconsistent
	if (np.listen_fd >= 0) {
		shutdown(np.listen_fd, SHUT_RDWR);
	}

	if (np.listen_thread) {
		pthread_join(np.listen_thread, NULL);
		np.listen_thread = 0;
	}

	if (np.listen_fd >= 0) {
		close(np.listen_fd);
		np.listen_fd = -1;
	}

	Netplay_disconnect();

	np.using_hotspot = false;
	np.mode = NETPLAY_OFF;
	np.state = NETPLAY_STATE_IDLE;
	return 0;
}

static void* listen_thread_func(void* arg) {
	(void)arg;

	while (np.running && np.listen_fd >= 0) {
		// Check state under mutex protection to avoid race conditions
		pthread_mutex_lock(&np.mutex);
		bool is_waiting = (np.state == NETPLAY_STATE_WAITING);
		pthread_mutex_unlock(&np.mutex);

		// Check for incoming connection (only accept when waiting)
		if (is_waiting) {
			fd_set fds;
			FD_ZERO(&fds);
			FD_SET(np.listen_fd, &fds);

			struct timeval tv = {.tv_sec = 0, .tv_usec = 100000}; // 100ms timeout
			if (select(np.listen_fd + 1, &fds, NULL, NULL, &tv) > 0) {
				struct sockaddr_in client_addr;
				socklen_t len = sizeof(client_addr);

				int fd = accept(np.listen_fd, (struct sockaddr*)&client_addr, &len);
				if (fd >= 0) {
					fcntl(fd, F_SETFD, FD_CLOEXEC);
					// only the device the wizard paired with may join; anyone else is dropped and we keep listening
					char client_ip[16] = {0};
					inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, sizeof(client_ip));
					if (np.allowed_ip[0] && strcmp(client_ip, np.allowed_ip) != 0) {
						LOG_info("Netplay: HOST ignoring %s (paired with %s)\n", client_ip, np.allowed_ip);
						close(fd);
						continue;
					}

					pthread_mutex_lock(&np.mutex);

					// Double-check we're still waiting (state could have changed)
					if (np.state != NETPLAY_STATE_WAITING) {
						close(fd);
						pthread_mutex_unlock(&np.mutex);
						continue;
					}

					// Configure TCP socket using shared utility (default: 64KB buffers)
					NET_configureTCPSocket(fd, NULL);

					np.tcp_fd = fd;

					np.state = NETPLAY_STATE_SYNCING;
					np.needs_state_sync = true;
					np.self_frame = 0;
					np.run_frame = 0;

					init_frame_buffer();

					pthread_mutex_unlock(&np.mutex);
				}
			}
		} else {
			// Not waiting, just sleep briefly to avoid busy loop
			usleep(50000);
		}
	}

	return NULL;
}

//////////////////////////////////////////////////////////////////////////////
// Client Mode
//////////////////////////////////////////////////////////////////////////////

int Netplay_connectToHost(const char* ip, uint16_t port) {
	Netplay_init(); // Lazy init
	if (np.mode != NETPLAY_OFF) {
		return -1;
	}

	np.tcp_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (np.tcp_fd < 0) {
		return -1;
	}
	fcntl(np.tcp_fd, F_SETFD, FD_CLOEXEC);

	struct sockaddr_in addr = {0};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);

	if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
		close(np.tcp_fd);
		np.tcp_fd = -1;
		return -1;
	}

	np.state = NETPLAY_STATE_CONNECTING;

	// Connect with timeout
	struct timeval tv = {.tv_sec = 5, .tv_usec = 0};
	setsockopt(np.tcp_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

	if (connect(np.tcp_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		close(np.tcp_fd);
		np.tcp_fd = -1;
		np.state = NETPLAY_STATE_ERROR;
		return -1;
	}

	// Configure TCP socket using shared utility (default: 64KB buffers)
	NET_configureTCPSocket(np.tcp_fd, NULL);

	np.port = port;
	np.mode = NETPLAY_CLIENT;
	np.state = NETPLAY_STATE_SYNCING;
	np.needs_state_sync = true;
	np.state_incoming = false;
	np.sync_heard_ms = 0;

	np.self_frame = 0;
	np.run_frame = 0;

	init_frame_buffer();

	return 0;
}

void Netplay_disconnect(void) {
	// Close/clear the fd under the mutex so the listen thread (which assigns
	// np.tcp_fd on accept) and recv_packet's fd snapshot stay coherent
	pthread_mutex_lock(&np.mutex);
	if (np.tcp_fd >= 0) {
		send_packet(CMD_DISCONNECT, 0, NULL, 0);
		close(np.tcp_fd);
		np.tcp_fd = -1;
	}
	pthread_mutex_unlock(&np.mutex);

	// Reset pause state
	np.local_paused = false;
	np.remote_paused = false;
	np.state_incoming = false;

	if (np.mode == NETPLAY_CLIENT) {
		np.mode = NETPLAY_OFF;
		np.state = NETPLAY_STATE_DISCONNECTED;
	} else if (np.mode == NETPLAY_HOST) {
		// Host stays in host mode, reset to waiting for new client
		np.state = NETPLAY_STATE_WAITING;
		np.needs_state_sync = true;
		np.stall_start_ms = 0;
	} else {
		np.state = NETPLAY_STATE_DISCONNECTED;
	}
}

// The peer went away. Caller holds np.mutex. A host goes back to waiting for a new
// client; pause flags belong to the dropped session and must not reach the next one.
static void drop_connection(void) {
	note_end(NETPLAY_END_GONE);
	if (np.tcp_fd >= 0) {
		close(np.tcp_fd);
		np.tcp_fd = -1;
	}
	np.local_paused = false;
	np.remote_paused = false;
	np.stall_start_ms = 0;
	if (np.mode == NETPLAY_HOST) {
		np.state = NETPLAY_STATE_WAITING;
		np.needs_state_sync = true;
	} else {
		np.state = NETPLAY_STATE_DISCONNECTED;
	}
}

//////////////////////////////////////////////////////////////////////////////
// Frame Synchronization (Core Netplay Logic)
//////////////////////////////////////////////////////////////////////////////

bool Netplay_preFrame(void) {
	pthread_mutex_lock(&np.mutex);

	// Check connection under mutex to avoid TOCTOU race
	if (np.tcp_fd < 0 ||
		(np.state != NETPLAY_STATE_SYNCING &&
		 np.state != NETPLAY_STATE_PLAYING &&
		 np.state != NETPLAY_STATE_STALLED &&
		 np.state != NETPLAY_STATE_PAUSED)) {
		pthread_mutex_unlock(&np.mutex);
		return true;
	}

	// Get slot for execution (current run frame)
	FrameInput* run_slot = get_frame_slot(np.run_frame);

	// Get slot for input sending (ahead by latency frames)
	FrameInput* input_slot = get_frame_slot(np.self_frame);
	if (input_slot->frame != np.self_frame) {
		init_frame_slot(np.self_frame);
		input_slot->frame = np.self_frame;
	}

	// Store and send our input for the FUTURE frame (np.self_frame)
	if (np.mode == NETPLAY_HOST) {
		if (!input_slot->have_p1) {
			input_slot->p1_input = np.local_input;
			memcpy(input_slot->p1_analog, np.local_analog, sizeof(input_slot->p1_analog));
			input_slot->have_p1 = true;
			send_input(np.self_frame);
		}
	} else {
		if (!input_slot->have_p2) {
			input_slot->p2_input = np.local_input;
			memcpy(input_slot->p2_analog, np.local_analog, sizeof(input_slot->p2_analog));
			input_slot->have_p2 = true;
			send_input(np.self_frame);
		}
	}

	// Try to receive remote input - always process available packets
	int timeout_ms = 16;   // ~1 frame at 60fps
	int max_attempts = 10; // ~160ms total
	int attempts = 0;

	while (attempts < max_attempts) {
		// Check if we already have both inputs for the run frame
		run_slot = get_frame_slot(np.run_frame);
		if (run_slot->have_p1 && run_slot->have_p2) {
			break; // Got both inputs, proceed
		}

		// Release lock during blocking network operation
		pthread_mutex_unlock(&np.mutex);

		// Try to receive remote input
		PacketHeader hdr;
		InputPacket remote_pkt = {0};
		bool received = recv_packet(&hdr, &remote_pkt, sizeof(remote_pkt), timeout_ms);

		// Re-acquire lock for frame buffer access
		pthread_mutex_lock(&np.mutex);

		// Check if disconnected during recv
		if (np.state == NETPLAY_STATE_DISCONNECTED) {
			pthread_mutex_unlock(&np.mutex);
			return false;
		}

		if (received) {
			if (hdr.cmd == CMD_INPUT && hdr.size < sizeof(remote_pkt.input)) {
				// no buttons in it: malformed, ignore
			} else if (hdr.cmd == CMD_INPUT && !Netplay_frameInWindow(hdr.frame, np.run_frame)) {
				// already run, or too far ahead for the ring: ignore
			} else if (hdr.cmd == CMD_INPUT) {
				FrameInput* remote_slot = get_frame_slot(hdr.frame);
				// An input that arrives before our side reached its frame claims the
				// slot now, so the local setup for that frame doesn't wipe it.
				if (remote_slot->frame != hdr.frame)
					init_frame_slot(hdr.frame);
				uint16_t remote_input = ntohs(remote_pkt.input);
				int16_t remote_analog[NETPLAY_ANALOG_AXES] = {0};
				if (hdr.size >= sizeof(remote_pkt)) // a short (buttons-only) packet means centred sticks
					for (int i = 0; i < NETPLAY_ANALOG_AXES; i++)
						remote_analog[i] = (int16_t)ntohs((uint16_t)remote_pkt.analog[i]);

				// Store remote input in appropriate slot
				if (np.mode == NETPLAY_HOST) {
					remote_slot->p2_input = remote_input;
					memcpy(remote_slot->p2_analog, remote_analog, sizeof(remote_analog));
					remote_slot->have_p2 = true;
				} else {
					remote_slot->p1_input = remote_input;
					memcpy(remote_slot->p1_analog, remote_analog, sizeof(remote_analog));
					remote_slot->have_p1 = true;
				}
			} else if (hdr.cmd == CMD_DISCONNECT) {
				drop_connection();
				pthread_mutex_unlock(&np.mutex);
				return false;
			} else if (hdr.cmd == CMD_PAUSE) {
				np.remote_paused = true;
				np.state = NETPLAY_STATE_PAUSED;
				np.stall_start_ms = now_ms();
			} else if (hdr.cmd == CMD_RESUME) {
				np.remote_paused = false;
				if (!np.local_paused) {
					np.state = NETPLAY_STATE_PLAYING;
				}
				np.stall_start_ms = now_ms(); // the wait for its input starts here, not inside its menu
			} else if (hdr.cmd == CMD_KEEPALIVE && np.remote_paused) {
				np.stall_start_ms = now_ms(); // its menu is open but it is still there
			}
		}
		attempts++;
	}

	// Final check - do we have both inputs for run_frame?
	run_slot = get_frame_slot(np.run_frame);
	if (!run_slot->have_p1 || !run_slot->have_p2) {
		uint64_t now = now_ms();
		if (!np.stall_start_ms) {
			np.stall_start_ms = now;
			np.keepalive_ms = now;
		}

		// Send keepalive during stall to prevent remote from timing out
		if (now - np.keepalive_ms >= NETPLAY_KEEPALIVE_INTERVAL_MS) {
			send_packet(CMD_KEEPALIVE, np.self_frame, NULL, 0);
			np.keepalive_ms = now;
		}

		uint64_t limit = np.remote_paused ? NETPLAY_PAUSED_STALL_TIMEOUT_MS : NETPLAY_STALL_TIMEOUT_MS;
		if (now - np.stall_start_ms > limit) {
			note_end(NETPLAY_END_GONE);
			np.state = NETPLAY_STATE_DISCONNECTED;
			pthread_mutex_unlock(&np.mutex);
			return false;
		}
		np.state = NETPLAY_STATE_STALLED;
		pthread_mutex_unlock(&np.mutex);
		return false;
	}

	np.stall_start_ms = 0;
	np.state = NETPLAY_STATE_PLAYING;
	pthread_mutex_unlock(&np.mutex);
	return true;
}

uint16_t Netplay_getInputState(unsigned port) {
	if (!Netplay_isConnected())
		return 0;

	pthread_mutex_lock(&np.mutex);
	FrameInput* slot = get_frame_slot(np.run_frame);
	uint16_t input = netplay_port_input(port, slot->p1_input, slot->p2_input);
	pthread_mutex_unlock(&np.mutex);

	return input;
}

uint32_t Netplay_getPlayerButtons(unsigned port, uint32_t local_buttons) {
	// When netplay active, inputs come from the synchronized frame buffer
	// Host = Player 1, Client = Player 2 (always)
	// Both devices see identical inputs for same frame
	if (np.mode != NETPLAY_OFF && Netplay_isConnected()) {
		return Netplay_getInputState(port);
	}
	// Local play - only P1 has input
	return (port == 0) ? local_buttons : 0;
}

void Netplay_setLocalInput(uint16_t input) {
	np.local_input = input;
}

void Netplay_setLocalAnalog(const int16_t axes[NETPLAY_ANALOG_AXES]) {
	memcpy(np.local_analog, axes, sizeof(np.local_analog));
}

int16_t Netplay_getPlayerAnalog(unsigned port, unsigned index, unsigned id, int16_t local_value) {
	if (np.mode != NETPLAY_OFF && Netplay_isConnected()) {
		pthread_mutex_lock(&np.mutex);
		FrameInput* slot = get_frame_slot(np.run_frame);
		int16_t value = netplay_port_analog(port, index, id, slot->p1_analog, slot->p2_analog);
		pthread_mutex_unlock(&np.mutex);
		return value;
	}
	// Local play - only P1 has sticks (and no analog-button index)
	return (port == 0 && netplay_analog_slot(index, id) >= 0) ? local_value : 0;
}

void Netplay_postFrame(void) {
	if (!Netplay_isConnected())
		return;

	pthread_mutex_lock(&np.mutex);
	np.run_frame++;
	np.self_frame++;
	pthread_mutex_unlock(&np.mutex);
}

bool Netplay_shouldStall(void) {
	return np.state == NETPLAY_STATE_STALLED;
}

//////////////////////////////////////////////////////////////////////////////
// State Synchronization
//////////////////////////////////////////////////////////////////////////////

// The other side's menu, while the session is still starting: it says that it is there, nothing else.
static bool is_menu_packet(uint8_t cmd) {
	return cmd == CMD_KEEPALIVE || cmd == CMD_PAUSE || cmd == CMD_RESUME;
}

// One of the sync's own packets, past any menu packets.
static bool recv_sync_packet(uint8_t cmd) {
	uint64_t start = now_ms();
	PacketHeader hdr;
	do {
		if (!recv_packet(&hdr, NULL, 0, NETPLAY_SYNC_TIMEOUT_MS))
			return false;
	} while (is_menu_packet(hdr.cmd) && now_ms() - start < NETPLAY_ACK_TOTAL_MS);
	return hdr.cmd == cmd;
}

static bool send_state(const void* data, size_t size) {
	uint32_t state_size = htonl((uint32_t)size);
	if (!send_packet(CMD_STATE_HDR, 0, &state_size, sizeof(state_size)))
		return false;

	// a link that stops taking data fails the sync (the caller then
	// disconnects) instead of blocking the emulator thread
	if (NET_sendAll(np.tcp_fd, data, size, NETPLAY_STATE_TIMEOUT_MS) != 1)
		return false;

	return recv_sync_packet(CMD_STATE_ACK) && send_packet(CMD_READY, 0, NULL, 0);
}

// The state after its header (poll_state_header), into a buffer of the announced size.
static bool receive_state(void* data, size_t size) {
	if (NET_recvAll(np.tcp_fd, data, size, NETPLAY_STATE_TIMEOUT_MS, NULL) != 1)
		return false;
	return send_packet(CMD_STATE_ACK, 0, NULL, 0) && recv_sync_packet(CMD_READY);
}

// The joiner's wait for the host's state header. It never blocks for longer than timeout_ms: the host sends the state
// when its own menu is closed, and MENU and Power must work here until then.
static void poll_state_header(int timeout_ms) {
	if (!np.sync_heard_ms)
		np.sync_heard_ms = now_ms();
	while (!np.state_incoming && Netplay_isConnected()) {
		PacketHeader hdr;
		uint32_t state_size = 0;
		if (!recv_packet(&hdr, &state_size, sizeof(state_size), timeout_ms)) {
			if (Netplay_isConnected() && now_ms() - np.sync_heard_ms > NETPLAY_SYNC_TIMEOUT_MS) {
				note_end(NETPLAY_END_GONE);
				Netplay_disconnect();
			}
			return;
		}
		np.sync_heard_ms = now_ms();
		timeout_ms = 0;
		if (hdr.cmd == CMD_STATE_HDR && hdr.size == sizeof(state_size)) {
			np.incoming_size = ntohl(state_size);
			np.state_incoming = true;
		} else if (!is_menu_packet(hdr.cmd)) {
			note_end(hdr.cmd == CMD_DISCONNECT ? NETPLAY_END_GONE : NETPLAY_END_FAILED);
			Netplay_disconnect();
		}
	}
}

void Netplay_setPresyncFrames(int frames) {
	Netplay_init(); // the start's lazy init would clear it otherwise
	np.presync_frames = frames > 0 ? frames : 0;
	np.presync_done = 0;
}

bool Netplay_needsStateSync(void) {
	return np.needs_state_sync && np.state == NETPLAY_STATE_SYNCING;
}

bool Netplay_isSyncDue(void) {
	return Netplay_needsStateSync() && np.presync_done >= np.presync_frames;
}

bool Netplay_isStateIncoming(void) {
	return np.state_incoming && Netplay_needsStateSync();
}

void Netplay_completeStateSync(void) {
	pthread_mutex_lock(&np.mutex);
	np.needs_state_sync = false;
	np.state = NETPLAY_STATE_PLAYING;

	// Pre-fill latency buffer frames with neutral input
	for (int i = 0; i < NETPLAY_INPUT_LATENCY_FRAMES; i++) {
		FrameInput* slot = get_frame_slot(i);
		slot->frame = i;
		slot->p1_input = 0;
		slot->p2_input = 0;
		memset(slot->p1_analog, 0, sizeof(slot->p1_analog));
		memset(slot->p2_analog, 0, sizeof(slot->p2_analog));
		slot->have_p1 = true;
		slot->have_p2 = true;
	}

	np.run_frame = 0;
	np.self_frame = NETPLAY_INPUT_LATENCY_FRAMES;
	np.stall_start_ms = 0;

	pthread_mutex_unlock(&np.mutex);
}

//////////////////////////////////////////////////////////////////////////////
// Status Functions
//////////////////////////////////////////////////////////////////////////////

bool Netplay_isConnected(void) {
	return np.tcp_fd >= 0 &&
		   (np.state == NETPLAY_STATE_SYNCING ||
			np.state == NETPLAY_STATE_PLAYING ||
			np.state == NETPLAY_STATE_STALLED ||
			np.state == NETPLAY_STATE_PAUSED);
}

bool Netplay_isActive(void) {
	return np.state == NETPLAY_STATE_PLAYING;
}

//////////////////////////////////////////////////////////////////////////////
// Pause/Resume for Menu
//////////////////////////////////////////////////////////////////////////////

void Netplay_pause(void) {
	if (!Netplay_isConnected())
		return;

	pthread_mutex_lock(&np.mutex);
	// The state is still to be sent: leaving SYNCING here would skip it for good. The keepalives of
	// Netplay_pollWhilePaused tell the other side to wait.
	if (np.needs_state_sync) {
		pthread_mutex_unlock(&np.mutex);
		return;
	}
	np.local_paused = true;
	send_packet(CMD_PAUSE, 0, NULL, 0);
	np.state = NETPLAY_STATE_PAUSED;
	pthread_mutex_unlock(&np.mutex);
}

void Netplay_resume(void) {
	if (!Netplay_isConnected())
		return;

	pthread_mutex_lock(&np.mutex);
	if (!np.local_paused) { // the menu opened before the session started
		pthread_mutex_unlock(&np.mutex);
		return;
	}
	np.local_paused = false;
	send_packet(CMD_RESUME, 0, NULL, 0);

	// Only resume to PLAYING if remote is also not paused
	if (!np.remote_paused) {
		np.state = NETPLAY_STATE_PLAYING;
		np.stall_start_ms = 0;
	} else {
		// STALLED, not PAUSED: Netplay_update runs the lockstep only in PLAYING or STALLED, so PAUSED would run the
		// core free (no input exchange) and never read the peer's RESUME. Stalled, Netplay_preFrame keeps polling
		// (on the longer paused-peer timeout) and picks up the RESUME and the peer's input in step.
		np.state = NETPLAY_STATE_STALLED;
		np.stall_start_ms = 0;
	}
	pthread_mutex_unlock(&np.mutex);
}

void Netplay_pollWhilePaused(void) {
	if (!Netplay_isConnected())
		return;

	// Just check if connection is still alive, don't consume any input packets:
	// they will be processed by Netplay_preFrame() when we resume

	// tells a peer stalled on us that we are still here (it times out on silence)
	pthread_mutex_lock(&np.mutex);
	uint64_t now = now_ms();
	if (now - np.keepalive_ms >= NETPLAY_KEEPALIVE_INTERVAL_MS) {
		send_packet(CMD_KEEPALIVE, np.self_frame, NULL, 0);
		np.keepalive_ms = now;
	}
	pthread_mutex_unlock(&np.mutex);

	// the host waits for our ACK once its state is on the way, so the caller must notice it (Netplay_isStateIncoming)
	if (np.mode == NETPLAY_CLIENT && Netplay_needsStateSync())
		poll_state_header(0);

	// SO_ERROR stays 0 after an orderly close, and nothing reads the socket while
	// paused, so the peer's FIN sits behind its unread packets: POLLRDHUP sees it anyway
	pthread_mutex_lock(&np.mutex);
	int fd = np.tcp_fd;
	pthread_mutex_unlock(&np.mutex);
	if (fd < 0)
		return;
	struct pollfd pfd = {.fd = fd, .events = POLLRDHUP | POLLHUP};
	if (poll(&pfd, 1, 0) > 0 && (pfd.revents & (POLLRDHUP | POLLHUP | POLLERR)))
		handle_recv_disconnect(fd);
}

//////////////////////////////////////////////////////////////////////////////
// Main Loop Update
//////////////////////////////////////////////////////////////////////////////

int Netplay_update(uint16_t local_input,
				   Netplay_SerializeSizeFn serialize_size_fn,
				   Netplay_SerializeFn serialize_fn,
				   Netplay_UnserializeFn unserialize_fn) {
	// Handle state sync when connection is established
	if (Netplay_needsStateSync()) {
		if (np.presync_done < np.presync_frames) {
			np.presync_done++;
			return 1; // run on our own: the host's state replaces this at the sync
		}
		if (np.mode == NETPLAY_CLIENT && !np.state_incoming) {
			poll_state_header(16);
			return Netplay_isConnected() ? 0 : 1;
		}

		NetplayEnd failure = NETPLAY_END_FAILED;
		bool sync_success = false;
		size_t state_size = serialize_size_fn && serialize_fn && unserialize_fn ? serialize_size_fn() : 0;
		if (np.mode == NETPLAY_CLIENT && state_size != np.incoming_size) {
			LOG_error("Netplay: the host's state is %u bytes, ours %zu\n", np.incoming_size, state_size);
			failure = NETPLAY_END_MISMATCH;
			state_size = 0;
		}

		void* state_data = state_size > 0 ? malloc(state_size) : NULL;
		if (state_data) {
			if (np.mode == NETPLAY_HOST) {
				// Host sends current state to client, and loads it back first,
				// as the client will: a core whose state leaves out some of its
				// timing (Genesis Plus GX's 68k refresh phase and VDP FIFO cycles)
				// then rebuilds the rest from the same bytes on both sides
				if (serialize_fn(state_data, state_size)) {
					if (!unserialize_fn(state_data, state_size))
						LOG_error("Netplay: reloading the sent state failed (size %zu)\n", state_size);
					else
						sync_success = send_state(state_data, state_size);
				}
			} else {
				sync_success = receive_state(state_data, state_size) && unserialize_fn(state_data, state_size);
			}
			free(state_data);
		}

		if (sync_success) {
			Netplay_completeStateSync();
		} else {
			np.end = failure; // also over a link lost half way: to the player the session never started
			Netplay_disconnect();
		}
		return 0; // Skip this frame
	}

	// Frame synchronization (when playing or recovering from stall)
	if (Netplay_isActive() || Netplay_shouldStall()) {
		Netplay_setLocalInput(local_input);

		if (!Netplay_preFrame()) {
			// Check if we got disconnected
			if (np.state == NETPLAY_STATE_DISCONNECTED) {
				Netplay_disconnect(); // Clean up netplay state
				return 1;			  // Continue to run the game normally
			}
			// Stalled - don't run this frame
			return 0;
		}
	}

	return 1; // Run frame
}

NetplayEnd Netplay_takeEnd(void) {
	NetplayEnd end = np.end;
	np.end = NETPLAY_END_NONE;
	return end;
}

void Netplay_endForSleep(void) {
	if (!Netplay_isConnected())
		return;
	note_end(NETPLAY_END_SLEPT);
	Netplay_disconnect();
}

bool Netplay_isWaitingForPeer(void) {
	return np.mode == NETPLAY_HOST && np.state == NETPLAY_STATE_WAITING;
}

bool Netplay_isPaused(void) {
	return np.local_paused || np.remote_paused;
}

//////////////////////////////////////////////////////////////////////////////
// Network Helper Functions
//////////////////////////////////////////////////////////////////////////////

static bool send_packet(uint8_t cmd, uint32_t frame, const void* data, uint16_t size) {
	int fd = np.tcp_fd;
	if (fd < 0)
		return false;
	if (!data)
		size = 0;
	if (size > NETPLAY_MAX_PAYLOAD)
		return false;

	// header + payload in one buffer: one bounded send, never half a packet
	// followed by a separate blocking call
	uint8_t buf[sizeof(PacketHeader) + NETPLAY_MAX_PAYLOAD];
	PacketHeader hdr = {
		.cmd = cmd,
		.frame = htonl(frame),
		.size = htons(size)};
	memcpy(buf, &hdr, sizeof(hdr));
	if (size > 0)
		memcpy(buf + sizeof(hdr), data, size);

	if (NET_sendAll(fd, buf, sizeof(hdr) + size, NETPLAY_PACKET_TIMEOUT_MS) != 1) {
		// Dead or stuck link (the stream may also hold a partial packet now):
		// shut it down so the receive side sees the close and tears the
		// session down through handle_recv_disconnect. The fd stays open
		// until then, so it can't be reused under another thread.
		shutdown(fd, SHUT_RDWR);
		return false;
	}
	return true;
}

// Tears the connection down after a failed read or a hang-up seen while paused
// (called with mutex NOT held). fd is the descriptor the caller was watching:
// only tear down if it is still the current connection - another thread may
// have closed/replaced np.tcp_fd in the meantime.
static void handle_recv_disconnect(int fd) {
	pthread_mutex_lock(&np.mutex);

	// Stale fd: connection already closed or replaced elsewhere, nothing to do
	if (np.tcp_fd != fd) {
		pthread_mutex_unlock(&np.mutex);
		return;
	}

	drop_connection();
	pthread_mutex_unlock(&np.mutex);
}

static bool recv_packet(PacketHeader* hdr, void* data, uint16_t max_size, int timeout_ms) {
	// Snapshot the fd under the mutex - another thread (listen thread accept,
	// disconnect paths) can close/reassign np.tcp_fd concurrently, so reading
	// the global repeatedly could select/recv on the wrong descriptor. All I/O
	// below uses the snapshot; the mutex is NOT held across blocking calls.
	// If the fd is closed mid-call, select/recv fail (e.g. EBADF) and we just
	// return false without touching connection state.
	pthread_mutex_lock(&np.mutex);
	int fd = np.tcp_fd;
	pthread_mutex_unlock(&np.mutex);

	if (fd < 0)
		return false;

	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(fd, &fds);

	struct timeval tv = {
		.tv_sec = timeout_ms / 1000,
		.tv_usec = (timeout_ms % 1000) * 1000};

	if (select(fd + 1, &fds, NULL, NULL, &tv) <= 0) {
		return false; // Timeout or error
	}

	// The header and payload are read whole, with a bounded wait: a packet
	// cut off part way (dead link, corrupt sender) can't be resynchronised,
	// so it ends the session instead of misaligning every later read.
	size_t got = 0;
	int r = NET_recvAll(fd, hdr, sizeof(*hdr), NETPLAY_PACKET_TIMEOUT_MS, &got);
	if (r == 0 && got == 0)
		return false; // spurious wakeup, nothing arrived
	if (r != 1) {
		handle_recv_disconnect(fd);
		return false;
	}

	hdr->frame = ntohl(hdr->frame);
	hdr->size = ntohs(hdr->size);

	if (hdr->size > NETPLAY_MAX_PAYLOAD) {
		LOG_error("Netplay: packet of %u bytes, stream corrupt - disconnecting\n", hdr->size);
		handle_recv_disconnect(fd);
		return false;
	}

	if (hdr->size > 0) {
		// Always consume exactly hdr->size payload bytes. If we can't deliver them
		// to the caller's buffer (none supplied, or larger than max_size), drain
		// them into scratch — leaving them in the stream would make the next
		// read take payload bytes as a header and desync the session for good.
		char scratch[NETPLAY_MAX_PAYLOAD];
		bool deliver = (data && hdr->size <= max_size);
		void* dst = deliver ? data : (void*)scratch;
		if (NET_recvAll(fd, dst, hdr->size, NETPLAY_PACKET_TIMEOUT_MS, NULL) != 1) {
			handle_recv_disconnect(fd);
			return false;
		}
		if (!deliver) {
			// Payload drained but not deliverable: reject this packet while the
			// stream stays aligned for the next header.
			return false;
		}
	}

	return true;
}
