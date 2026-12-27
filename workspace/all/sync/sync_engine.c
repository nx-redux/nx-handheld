#define _GNU_SOURCE // cpu_set_t
// Device Sync's transfer: the log, the rsync daemon, and the sync thread that
// serves the peer or walks the client's phases (sync_client.c).
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "defines.h"
#include "api.h"
#include "utils.h"
#include "sync_affinity.h"
#include "sync_rsyncd.h"
#include "network_common.h"
#include "sync_internal.h"

#define RSYNC_CONF_PATH "/tmp/rsyncd.conf"
#define RSYNC_PID_PATH "/tmp/rsyncd.pid"

char log_lines[LOG_MAX_LINES][LOG_LINE_LEN] = {{0}};
int log_count = 0;
volatile unsigned log_changes = 0;
pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

// Sync state
volatile bool sync_cancel = false;
volatile bool sync_done = false;
volatile int sync_result = 0;
volatile int sync_phase = 0;
pthread_t sync_thread = 0;
bool sync_thread_active = false;
bool is_server = false;
volatile bool client_connected = false;
volatile bool sync_roms = false;

void log_clear(void) {
	pthread_mutex_lock(&log_mutex);
	log_count = 0;
	pthread_mutex_unlock(&log_mutex);
}

void log_add(const char* line) {
	pthread_mutex_lock(&log_mutex);

	if (log_count >= LOG_MAX_LINES) {
		memmove(log_lines[0], log_lines[1], (LOG_MAX_LINES - 1) * LOG_LINE_LEN);
		log_count = LOG_MAX_LINES - 1;
	}

	strncpy(log_lines[log_count], line, LOG_LINE_LEN - 1);
	log_lines[log_count][LOG_LINE_LEN - 1] = '\0';

	int len = strlen(log_lines[log_count]);
	if (len > 0 && log_lines[log_count][len - 1] == '\n')
		log_lines[log_count][len - 1] = '\0';

	log_count++;
	log_changes++;
	pthread_mutex_unlock(&log_mutex);
}

// Adds the rsync daemon's new log lines to the screen's log: the files it sent
// or received and its errors (sync_daemon_log_shown). A connection sets
// client_connected.
static void show_daemon_log(FILE** fp) {
	if (!*fp)
		*fp = fopen("/tmp/rsyncd.log", "r");
	if (!*fp)
		return;
	char logline[512];
	while (sync_tail_line(logline, sizeof(logline), *fp) != NULL) {
		int ll = strlen(logline);
		if (ll > 0 && logline[ll - 1] == '\n')
			logline[ll - 1] = '\0';

		// Strip "YYYY/MM/DD HH:MM:SS [PID] " prefix
		char* msg = logline;
		char* bracket = strchr(msg, ']');
		if (bracket && *(bracket + 1) == ' ')
			msg = bracket + 2;

		if (strstr(msg, "connect from "))
			client_connected = true;
		const char* shown = sync_daemon_log_shown(msg);
		if (shown)
			log_add(shown);
	}
}

static int write_rsync_config(void) {
	FILE* fp = fopen(RSYNC_CONF_PATH, "w");
	if (!fp)
		return -1;

	fprintf(fp, "pid file = %s\n", RSYNC_PID_PATH);
	fprintf(fp, "port = %d\n", SYNC_RSYNC_PORT);
	fprintf(fp, "use chroot = no\n");
	// A home network rarely names its devices: the lookup only puts an error in the log on screen.
	fprintf(fp, "reverse lookup = no\n");
	fprintf(fp, "read only = no\n");
	fprintf(fp, "uid = 0\n");
	fprintf(fp, "gid = 0\n");
	fprintf(fp, "log file = /tmp/rsyncd.log\n");
	fprintf(fp, "transfer logging = yes\n");
	fprintf(fp, "log format = %%o %%f (%%l bytes)\n");
	// Writable as root and unauthenticated: only the paired peer may connect.
	fprintf(fp, "hosts allow = %s\n\n", peer_ip);
	fprintf(fp, "[shared]\n");
	fprintf(fp, "  path = %s\n", SHARED_DATA_PATH);
	fprintf(fp, "  read only = no\n");
	// Only for a peer that filters too: the daemon refuses excluded files, and
	// old firmware fails its whole sync on that (rsync exit 23).
	char rules[1024];
	if (peer_filters && sync_shared_daemon_filter(rules, sizeof(rules)) > 0)
		fprintf(fp, "  filter = %s\n", rules);
	fprintf(fp, "\n");
	fprintf(fp, "[saves]\n");
	fprintf(fp, "  path = %s\n", SAVES_PATH);
	fprintf(fp, "  read only = no\n");
	if (peer_filters)
		fprintf(fp, "  exclude = %s\n", SYNC_JUNK_DAEMON_EXCLUDE);
	fprintf(fp, "\n");
	// Every sync, ROMs on or off. Writable: a phone client pushes and pulls
	// Bios/<TAG>/ here (--ignore-existing, as the handheld client does).
	fprintf(fp, "[bios]\n");
	fprintf(fp, "  path = %s\n", BIOS_PATH);
	fprintf(fp, "  read only = no\n");
	fprintf(fp, "  exclude = %s%s%s\n", SYNC_BIOS_EXCLUDE_PATTERN, peer_filters ? " " : "",
			peer_filters ? SYNC_JUNK_DAEMON_EXCLUDE : "");
	fprintf(fp, "\n");
	// Every sync too. The client pulls Collections/*.txt, merges, and pushes
	// back the ones it added lines to (a phone client does the same).
	// The alias map (map.txt, any case) stays out for every client: it can't
	// be pulled or replaced. Old firmware never uses this module.
	fprintf(fp, "[collections]\n");
	fprintf(fp, "  path = %s\n", COLLECTIONS_PATH);
	fprintf(fp, "  read only = no\n");
	fprintf(fp, "  exclude = %s%s%s\n", SYNC_COLLECTIONS_DAEMON_EXCLUDE, peer_filters ? " " : "",
			peer_filters ? SYNC_JUNK_DAEMON_EXCLUDE : "");
	fprintf(fp, "\n");
	fprintf(fp, "[roms]\n");
	fprintf(fp, "  path = %s\n", ROMS_PATH);
	fprintf(fp, "  read only = no\n");
	if (peer_filters)
		fprintf(fp, "  exclude = %s\n", SYNC_JUNK_DAEMON_EXCLUDE);

	return fclose(fp) == 0 ? 0 : -1;
}

static int start_rsync_daemon(void) {
	if (access(sync_rsyncd_bin(), X_OK) != 0)
		return -1;

	if (write_rsync_config() != 0)
		return -1;
	cpu_set_t pinned;
	bool unpinned = unpin_thread(&pinned);
	int ret = sync_rsyncd_start(RSYNC_CONF_PATH, RSYNC_PID_PATH);
	if (unpinned)
		repin_thread(&pinned);
	return ret;
}

void stop_rsync_daemon(void) {
	sync_rsyncd_stop(RSYNC_PID_PATH, RSYNC_CONF_PATH);
}

// Writes everything the sync put on the card. Waits for it, unless the user
// cancels: then it carries on in the background (cancel_sync joins this thread
// on the UI thread, and a flush after a ROM sync can take a while).
static void flush_card(void) {
	static pid_t child = 0; // the last flush's, still to be reaped after a cancel
	if (child > 0)
		waitpid(child, NULL, WNOHANG);
	if (!sync_cancel)
		log_add("Writing to the card...");
	child = fork();
	if (child == 0) {
		sync();
		_exit(0);
	}
	if (child < 0) {
		if (!sync_cancel)
			sync();
		return;
	}
	while (waitpid(child, NULL, WNOHANG) == 0) {
		if (sync_cancel)
			return;
		usleep(50000);
	}
	child = 0;
}

static void* sync_thread_func(void* arg) {
	(void)arg;

	mkdir_p(SHARED_DATA_PATH);
	mkdir_p(SAVES_PATH);
	// Before the daemon starts too: a module whose folder is missing fails
	// the peer's phase (rsync exit 5, "chdir failed").
	mkdir_p(BIOS_PATH);
	mkdir_p(COLLECTIONS_PATH);
	if (sync_roms)
		mkdir_p(ROMS_PATH);

	if (is_server) {
		log_add("Starting as server...");

		// Truncate daemon log before starting daemon so we read a clean file
		FILE* trunc = fopen("/tmp/rsyncd.log", "w");
		if (trunc)
			fclose(trunc);

		if (start_rsync_daemon() != 0) {
			log_add("ERROR: Failed to start rsync daemon");
			notify_peer_fail_fast(); // a waiting client shows a cancel, not a timeout
			sync_result = -1;
			sync_done = true;
			return NULL;
		}

		log_add("rsync daemon started, waiting for client...");
		sync_phase = 0; // 0 = no phase yet; UI shows "Waiting for the other device..."

		int notify_sock = NET_createBroadcastSocket();
		int done_sock = create_recv_socket();
		if (done_sock < 0) {
			if (notify_sock >= 0)
				close(notify_sock);
			stop_rsync_daemon();
			log_add("ERROR: Failed to create socket");
			notify_peer_fail_fast();
			sync_result = -1;
			sync_done = true;
			return NULL;
		}

		char buf[256];
		time_t start = time(NULL);
		int ret = -1;
		uint32_t last_ready = 0;
		uint32_t last_busy_check = 0;
		bool peer_failed = false; // the client sent FAIL: it needs none back

		FILE* daemon_log = fopen("/tmp/rsyncd.log", "r");

		while (!sync_cancel && !app_quit) {
			if (time(NULL) - start > 3600) {
				log_add("ERROR: Timeout waiting for client");
				break;
			}

			uint32_t now = SDL_GetTicks();
			if (notify_sock >= 0 && now - last_ready >= 1000) {
				send_udp_message(notify_sock, READY_MSG, peer_ip);
				last_ready = now;
			}
			// The client sends no datagram while its rsync runs, and the daemon
			// logs a file only once it is done: a live connection is the sign
			// of progress. A vanished client's connection ends on the --timeout
			// its rsync passes to the daemon.
			if (now - last_busy_check >= 1000) {
				last_busy_check = now;
				if (sync_rsyncd_busy(RSYNC_PID_PATH))
					start = time(NULL);
			}

			show_daemon_log(&daemon_log);

			struct sockaddr_in from;
			int kind = recv_peer_msg(done_sock, buf, sizeof(buf), 200, &from);
			if (kind < 0)
				continue;
			// The client's user may still be on the confirm screen; its ACKs
			// keep this wait going.
			start = time(NULL);
			// The daemon may have written its last lines during the wait.
			if (kind == SYNC_MSG_DONE || kind == SYNC_MSG_FAIL)
				show_daemon_log(&daemon_log);
			if (kind == SYNC_MSG_DONE) {
				log_add("Client finished sync");
				ret = 0;
				break;
			}
			if (kind == SYNC_MSG_FAIL) {
				peer_failed = true;
				if (client_connected) {
					log_add("ERROR: The other device's sync failed");
				} else {
					log_add("The other device cancelled the sync.");
					peer_cancelled = true;
				}
				break;
			}
			reack_lost_hello(notify_sock, buf, &from);
		}

		if (daemon_log)
			fclose(daemon_log);
		if (notify_sock >= 0)
			close(notify_sock);
		close(done_sock);
		stop_rsync_daemon();
		flush_card();
		if (ret != 0 && !peer_failed)
			notify_peer_fail_fast();

		sync_result = (ret == 0) ? 0 : -1;
		sync_done = true;
	} else {
		log_add("Starting as client...");
		log_add("Waiting for server...");
		sync_phase = 0;

		int ret = wait_for_ready();
		if (ret == 1) {
			log_add("The other device cancelled the sync.");
			peer_cancelled = true;
		}
		if (ret != 0) {
			if (ret < 0 && !sync_cancel)
				log_add("ERROR: Server not ready (timeout)");
			sync_result = -1;
			sync_done = true;
			return NULL;
		}

		log_add("Server ready!");
		usleep(500000);

		int total_phases = sync_phase_count(sync_roms);
		const char* phase_names_7[] = {
			"",
			"[1/7] Pushing states",
			"[2/7] Pushing saves",
			"[3/7] Pulling states",
			"[4/7] Pulling saves",
			"[5/7] Sending BIOS",
			"[6/7] Receiving BIOS",
			"[7/7] Syncing collections",
		};
		const char* phase_names_9[] = {
			"",
			"[1/9] Pushing states",
			"[2/9] Pushing saves",
			"[3/9] Pulling states",
			"[4/9] Pulling saves",
			"[5/9] Sending BIOS",
			"[6/9] Receiving BIOS",
			"[7/9] Syncing collections",
			"[8/9] Pushing ROMs",
			"[9/9] Pulling ROMs",
		};
		const char** phase_names = sync_roms ? phase_names_9 : phase_names_7;

		int total_transferred = 0;
		int total_scanned = 0;
		bool failed = false;
		sync_backup_begin();
		for (int phase = 1; phase <= total_phases && !sync_cancel; phase++) {
			sync_phase = phase;
			log_add(phase_names[phase]);
			int phase_transferred, phase_scanned;
			bool skipped;
			int result = sync_client_phase(phase, &phase_transferred, &phase_scanned, &skipped);
			if (result == 0 && sync_cancel)
				break;
			if (skipped) {
				// Both BIOS phases go: the pull would only fail the same way.
				if (phase == SYNC_PHASE_BIOS_PUSH)
					phase = SYNC_PHASE_BIOS_PULL;
				continue;
			}
			if (result != 0) {
				if (!sync_cancel) { // a cancel kills rsync: its exit code is no error
					char err[LOG_LINE_LEN];
					snprintf(err, sizeof(err), "ERROR: Phase %d failed (exit %d)", phase, result);
					log_add(err);
				}
				failed = true;
				break;
			}
			total_transferred += phase_transferred;
			total_scanned += phase_scanned;

			char summary[LOG_LINE_LEN];
			snprintf(summary, sizeof(summary), "  Done: %d files changed out of %d",
					 phase_transferred, phase_scanned);
			log_add(summary);
		}

		sync_backup_end();
		// Before the result shows on either device: the user may switch them off then.
		flush_card();

		if (!sync_cancel && !failed) {
			char final_summary[LOG_LINE_LEN];
			snprintf(final_summary, sizeof(final_summary),
					 "Sync complete: %d files changed out of %d total",
					 total_transferred, total_scanned);
			log_add(final_summary);
		}

		// A cancel tells the server it didn't finish: a phone server shows it
		// as failed rather than done.
		notify_peer(failed || sync_cancel ? FAIL_MSG : DONE_MSG);

		sync_result = failed ? -1 : 0;
		sync_done = true;
	}

	return NULL;
}

void start_sync(void) {
	// A handheld is never client-only; a phone is (its ROMs are not plain
	// files a daemon could serve).
	is_server = sync_is_server(false, peer_client_only, own_ip, peer_ip);

	// Either device enabling ROMS sync activates it for both
	if (peer_sync_roms)
		sync_roms = true;

	sync_cancel = false;
	sync_done = false;
	sync_result = 0;
	sync_phase = 0;
	client_connected = false;

	log_clear();
	char msg[LOG_LINE_LEN];
	snprintf(msg, sizeof(msg), "Role: %s", is_server ? "Server" : "Client");
	log_add(msg);
	if (sync_roms)
		log_add("ROMs sync: enabled");
	if (!sync_clock_is_set(time(NULL)))
		log_add("WARNING: this device's clock is not set");

	// Sleep already disabled from start_discovery(), ensure it stays disabled
	PWR_disableSleep();
	PWR_disableAutosleep();

	state = STATE_SYNCING;
	if (pthread_create(&sync_thread, NULL, sync_thread_func, NULL) != 0) {
		allow_power();
		state = STATE_ERROR;
		return;
	}
	sync_thread_active = true;
}

void cancel_sync(void) {
	sync_cancel = true;
	stop_rsync_daemon(); // kills daemon + killall rsync, unblocks popen in sync thread
	if (sync_thread_active) {
		pthread_join(sync_thread, NULL);
		sync_thread_active = false;
	}
	allow_power();
}
