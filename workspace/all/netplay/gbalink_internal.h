// Shared by the gbalink*.c files only: the link state and the functions they call in each other.
#ifndef GBALINK_INTERNAL_H
#define GBALINK_INTERNAL_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/time.h>

#include "gbalink.h"
#include "gbalink_stream.h"
#include "sio_lockstep.h"

// Network commands
enum {
	CMD_SIO_DATA = 0x01, // SIO packet data from core
	CMD_PING = 0x02,
	CMD_PONG = 0x03,
	CMD_DISCONNECT = 0x04,
	CMD_READY = 0x05,	  // Signal ready for SIO exchange
	CMD_HEARTBEAT = 0x06, // Keepalive during idle periods
	CMD_PAUSE = 0x07,	  // 1 byte: 1 = our menu is open (wait for us), 0 = resumed
};

// Packet header for TCP communication
typedef struct __attribute__((packed)) {
	uint8_t cmd;
	uint16_t size;
	uint16_t client_id; // Source client ID
} PacketHeader;
_Static_assert(sizeof(PacketHeader) == GBALINK_WIRE_HDR_SIZE, "gbalink_stream.h reads this header");

// Receive buffer for incoming packets
// GBA wireless packets vary in size: trades ~32 bytes, battles ~200 bytes max
// 2048 bytes is sufficient headroom
#define RECV_BUFFER_SIZE 2048
typedef struct {
	uint8_t data[RECV_BUFFER_SIZE];
	size_t len;
	uint16_t client_id;
} ReceivedPacket;

// Pending packet queue - needs enough slots to handle burst traffic during
// trade/battle setup. 32 slots with 2KB buffers = 64KB
#define MAX_PENDING_PACKETS 32

// Limit packets per poll to prevent frame stalls during high traffic
// 64 packets allows same-frame delivery of packet bursts during trade/battle
// This prevents Pokemon Union Room trade failures caused by buffering packets until next frame
#define MAX_PACKETS_PER_POLL 64

// Main GBA Link state
typedef struct {
	GBALinkMode mode;
	GBALinkState state;

	// Sockets
	int tcp_fd;	   // Main TCP connection
	int listen_fd; // Server listen socket

	// Connection info
	char allowed_ip[16]; // host: the one peer the wizard paired with ("" = anyone)
	uint16_t port;

	// Hotspot mode
	bool using_hotspot; // True if hotspot was started for this session

	// Netpacket interface (from core)
	bool core_registered;
	uint16_t local_client_id;

	// Receive buffer for delivering to core
	ReceivedPacket pending_packets[MAX_PENDING_PACKETS];
	int pending_count;
	int pending_read_idx;
	int pending_write_idx;

	// Threading
	pthread_t listen_thread;
	pthread_mutex_t mutex;
	volatile bool running;

	// Streaming receive buffer for handling partial TCP reads
	// Uses read/write indices to avoid memmove on every packet
	uint8_t stream_buf[RECV_BUFFER_SIZE + sizeof(PacketHeader)];
	size_t stream_buf_read_idx;	 // Where to read next packet from
	size_t stream_buf_write_idx; // Where to write incoming data
	size_t stream_buf_skip;		 // Remaining bytes of an oversized packet to discard

	// Heartbeat/keepalive tracking - critical for RFU protocol
	// The host must send data (even dummy) so clients can respond
	struct timeval last_packet_sent;
	struct timeval last_packet_received;

	// Deferred connection notification (listen thread sets, main thread processes)
	// Required because core callbacks must be called from main thread
	volatile bool pending_host_connected;

	// Initialization flag
	bool initialized;

	// Core netpacket callbacks (set by minarch when core registers)
	struct retro_netpacket_callback core_callbacks;
	bool has_core_callbacks;

	// Netpacket bridging state
	bool netpacket_active;
	uint16_t remote_client_id; // Cached: 1 if we're host, 0 if we're client

	// Link core from the .so name ("gpsp" / "mgba"): picks the link-mode option
	char core_name[32];

	// Link mode synchronization (host's gpsp_serial value sent to client;
	// empty for cores with no link-mode option)
	char link_mode[32];

	// Pending reload state (when client's link mode differs from host's)
	bool needs_reload;
	char pending_link_mode[32]; // Host's mode (what to change to)

	// Performance optimization: reduce getsockopt frequency
	int error_check_counter;

	// Cached frame time to avoid multiple gettimeofday() calls per frame
	struct timeval frame_time;
	bool frame_time_valid;

	// Deferred disconnect notification (set by recv_packet, processed after mutex release)
	volatile bool pending_disconnect_notify;
} GBALinkContext;
extern GBALinkContext gl; // gbalink.c

// gpSP lockstep packets that arrived over TCP (the peer's siolink is not up,
// or refused a send). Kept apart from pending_packets so the core's mid-frame
// poll can take them without waiting behind, or reordering, RFU / mul_*
// packets, which keep their once-per-frame FIFO. Guarded by gl.mutex.
#define LS_PENDING 16
typedef struct {
	uint8_t b[LS_PENDING][SIOLS_MSG_SIZE];
	int head, n;
	bool hb_echo_owed; // a heartbeat the mid-frame poll read; the frame poll echoes it
} GBALinkLockstepQueue;
extern GBALinkLockstepQueue gl_ls; // gbalink_sio_lockstep.c

// gbalink.c
const struct timeval* get_frame_time(void);
void cache_frame_time(void);
// Caller holds gl.mutex for both.
bool send_packet(uint8_t cmd, const void* data, uint16_t size, uint16_t client_id);
bool recv_packet(PacketHeader* hdr, void* data, uint16_t max_size, int timeout_ms);

// gbalink_conn.c
void gbalink_handle_remote_gone(bool sync_notify); // caller holds gl.mutex

// gbalink_sio_lockstep.c
// Caller holds gl.mutex for these five.
void reset_ls_queue(void);
void queue_received(const uint8_t* data, uint16_t size, uint16_t client_id);
bool receive_queues_full(void);
int take_ls_queue(uint8_t out[LS_PENDING][SIOLS_MSG_SIZE]);
void note_peer_pause(const uint8_t* data, uint16_t size);
// Main thread only, gl.mutex not held.
void note_delivery(const void* buf, size_t len);
void deliver_to_core(const void* buf, size_t len, void* ctx);

#endif
