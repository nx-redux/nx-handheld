#ifndef SYNC_INTERNAL_H
#define SYNC_INTERNAL_H
// What Device Sync's own files (sync.c, sync_net.c, sync_engine.c,
// sync_collections.c) share.
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#include "sync_proto.h"

enum SyncState {
	STATE_NO_WIFI,
	STATE_READY,
	STATE_WAITING,
	STATE_CONFIRM,
	STATE_PEER_CANCELLED,
	STATE_SYNCING,
	STATE_ERROR,
	STATE_DONE,
};

// ---- sync.c ----

extern enum SyncState state;

// Sync options
extern bool roms_toggle; // the user's choice on the Ready screen
// The link the user picked on the Ready screen; the cable is the default.
// Both devices must pick the same one.
extern volatile bool via_cable;

// ---- sync_net.c ----

extern char own_ip[64];
extern char peer_ip[64];
extern volatile bool peer_found;
extern volatile bool discovery_running;
extern pthread_t discovery_thread;
extern bool discovery_thread_active;
extern int udp_sock;
// The peer sent FAIL before any transfer: its user said no.
extern volatile bool peer_cancelled;
extern volatile bool peer_sync_roms;
// The peer must be the rsync client (a phone: its ROMs are not plain files).
extern volatile bool peer_client_only;
// The peer filters .userdata/shared itself, so our daemon may filter too. Old
// firmware doesn't: its pushes would fail (exit 23) on refused files, so for
// it the daemon stays open.
extern volatile bool peer_filters;
// USB cable link (usblink.elf, shared with netplay): started only when the
// user picks the cable, stopped when that session ends unless it was already
// running before (someone else's).
extern bool usblink_owned;

int create_recv_socket(void);
void send_udp_message(int sock, const char* msg, const char* dest_ip);
void notify_peer(const char* msg);
void notify_peer_fail_fast(void);
void reack_lost_hello(int sock, const char* msg, const struct sockaddr_in* from);
void cable_link_stop(void);
const char* cable_link_error(void);
bool wifi_ready(void);
void allow_power(void);
void start_discovery(void);
void stop_discovery(void);
int recv_peer_msg(int sock, char* buf, size_t size, int timeout_ms, struct sockaddr_in* from);
int wait_for_ready(void);
void start_confirm(void);
void stop_confirm(void);

// ---- sync_engine.c ----

// Log buffer for terminal-like display
#define LOG_MAX_LINES 20
#define LOG_LINE_LEN 128

extern char log_lines[LOG_MAX_LINES][LOG_LINE_LEN];
extern int log_count;
extern volatile unsigned log_changes; // bumped by every log_add
extern pthread_mutex_t log_mutex;

extern volatile bool sync_cancel;
extern volatile bool sync_done;
extern volatile int sync_result; // 0=success, -1=error
extern volatile int sync_phase;	 // 1-9 for progress display (sync_proto.h)
extern pthread_t sync_thread;
extern bool sync_thread_active;
extern bool is_server;
// Server: the peer's rsync reached our daemon.
extern volatile bool client_connected;
// This session's: the toggle, or on because the peer has it on.
extern volatile bool sync_roms;

// Progress of the current phase
extern volatile int phase_files_done;
extern volatile int phase_files_total;
extern volatile int phase_files_transferred;
extern bool phase_unknown_module;

void log_clear(void);
void log_add(const char* line);
int run_rsync_copy(bool push, const char* module, const char* dir, const char* opts, const char* extra);
void stop_rsync_daemon(void);
void start_sync(void);
void cancel_sync(void);

// ---- sync_collections.c ----

int sync_collections(int* changed, int* scanned);

#endif
