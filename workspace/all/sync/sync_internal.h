#ifndef SYNC_INTERNAL_H
#define SYNC_INTERNAL_H
// What Device Sync's own files (sync.c, sync_net.c, sync_engine.c,
// sync_client.c, sync_collections.c, sync_maps.c, sync_backup.c) share.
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

#define SYNC_RSYNC_PORT 18730

// Paths to sync (ROMS_PATH is in defines.h)
#define SAVES_PATH SDCARD_PATH "/Saves"
#define SHARED_DATA_PATH SHARED_USERDATA_PATH
// The card's BIOS folder (Bios/<TAG>/, as minarch's core.bios_dir).
#define BIOS_PATH SDCARD_PATH "/Bios"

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

void log_clear(void);
void log_add(const char* line);
void stop_rsync_daemon(void);
void start_sync(void);
void cancel_sync(void);

// ---- sync_client.c ----

// Progress of the current phase
extern volatile int phase_files_done;
extern volatile int phase_files_total;
extern volatile int phase_files_transferred;
extern bool phase_unknown_module;

// Copy the contents of dir to (push) or from the peer's daemon module. opts,
// extra: rsync options, already shell-quoted; extra may be "". rsync's exit
// code, or -1 when it didn't run.
int run_rsync_copy(bool push, const char* module, const char* dir, const char* opts, const char* extra);
// The same, with each output line handed to fn instead of the log (rsync's
// errors go to both). A line of SYNC_LINE_MAX - 1 bytes was cut there.
#define SYNC_LINE_MAX 4096
typedef void (*SyncLineFn)(const char* line, void* ctx);
int run_rsync_copy_lines(bool push, const char* module, const char* dir, const char* opts, const char* extra,
						 SyncLineFn fn, void* ctx);
bool sync_peer_entries(const char* folder, bool dirs_only, SyncNames* out);
// Whether the peer has roms/<folder>: 1, 0, or -1 when it can't be asked.
// *has_map: the folder holds an alias map (map.txt in any case).
int sync_peer_has_folder(const char* folder, bool* has_map);
// One client phase, as the sync thread runs them in order. 0, or the failing
// exit code; 0 too when sync_cancel stopped it before its transfer. *skipped:
// an older peer lacks the module (BIOS, collections).
int sync_client_phase(int phase, int* transferred, int* scanned, bool* skipped);

// ---- sync_collections.c ----

int sync_collections(int* changed, int* scanned);

// Line files (collections, alias maps), shared with sync_maps.c.

enum SyncRead {
	SYNC_READ_OK,
	SYNC_READ_ABSENT, // no such file (gone since the listing)
	SYNC_READ_NUL,	  // holds a NUL byte (sync_text_is_lines)
	SYNC_READ_BIG,	  // over SYNC_COLLECTION_MAX_BYTES
	SYNC_READ_FAIL,
};
// dir/name's lines (sync_text_lines).
enum SyncRead sync_read_lines(const char* dir, const char* name, SyncNames* out);
// Writes lines to dir/name, one per line, through a temp file in the same
// folder renamed over it: a cut write never leaves a truncated file.
bool sync_write_lines(const char* dir, const char* name, const SyncNames* lines);
// The entry of dir named name in any case (FAT and exFAT match names that way,
// so it is the file a write under name would replace): 1 with its name in
// found, 0 when there's none, -1 when the folder can't be read.
int sync_find_ci(const char* dir, const char* name, char* found, size_t size);

// ---- sync_maps.c ----

// With ROMs on, after both ROM runs: merges the alias maps (map.txt in any
// case: Roms/, each console folder and its subfolders, the top of Ports) with
// the peer's, both ways. Never deletes a name, and never creates a folder for a
// map. Returns 0, rsync's exit code, or -1. *changed: maps written on either
// side; *scanned: all seen.
int sync_maps(int* changed, int* scanned);

// ---- sync_backup.c ----

// Starts this sync's session: deletes the oldest ones over the limit and picks
// the next name. The folder is created with the first copy.
void sync_backup_begin(void);
// The full path of this sync's folder for module, <backup root>/<session>/<module>,
// for rsync's --backup-dir. NULL outside a session or when buf is too small.
const char* sync_backup_dir(const char* module, char* buf, size_t size);
// Before a push of dir to module with opts and extra: fetches the peer's files
// it would replace into the session. 0, or non-zero when a copy can't be made
// or the sync was cancelled: then the push must not run, and this fetch's copies
// are deleted.
int sync_backup_keep_peer(const char* module, const char* dir, const char* opts, const char* extra);
// Ends the session: logs how many files were kept and where, and deletes the
// oldest sessions over the limit. The count.
int sync_backup_end(void);

#endif
