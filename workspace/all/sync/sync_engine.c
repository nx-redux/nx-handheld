#define _GNU_SOURCE // cpu_set_t
// Device Sync's transfer: the log, the rsync daemon and client runs, the ROM
// excludes, and the sync thread that walks the phases.
#include <dirent.h>
#include <pthread.h>
#include <sched.h>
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
#include "sync_rsyncd.h"
#include "network_common.h"
#include "sync_internal.h"

#define SYNC_RSYNC_PORT 18730
#define RSYNC_CONF_PATH "/tmp/rsyncd.conf"
#define RSYNC_PID_PATH "/tmp/rsyncd.pid"
#define ROMS_EXCLUDES_PATH "/tmp/sync-roms-excludes.txt"

// Paths to sync (ROMS_PATH is in defines.h)
#define SAVES_PATH SDCARD_PATH "/Saves"
#define SHARED_DATA_PATH SHARED_USERDATA_PATH
// The card's BIOS folder (Bios/<TAG>/, as minarch's core.bios_dir).
#define BIOS_PATH SDCARD_PATH "/Bios"

// Single-quote a path for a shell command line, so a path carrying spaces or
// an apostrophe survives the shell; plain paths pass through unchanged.
static const char* shq(const char* path, char* buf, size_t size) {
	shellEscapeQuotes(buf, size, path); // "" if it does not fit
	return buf;
}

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

// A child inherits the affinity of the thread that starts it, and main pins the
// app to the small cores: lift that around starting rsync, which may run on any.
#ifdef __linux__
static bool unpin_thread(cpu_set_t* pinned) {
	if (pthread_getaffinity_np(pthread_self(), sizeof(*pinned), pinned) != 0)
		return false;
	cpu_set_t all;
	CPU_ZERO(&all);
	for (int i = 0; i < CPU_SETSIZE; i++)
		CPU_SET(i, &all);
	return pthread_setaffinity_np(pthread_self(), sizeof(all), &all) == 0;
}

static void repin_thread(const cpu_set_t* pinned) {
	pthread_setaffinity_np(pthread_self(), sizeof(*pinned), pinned);
}
#else
typedef int cpu_set_t;
static bool unpin_thread(cpu_set_t* pinned) {
	(void)pinned;
	return false;
}
static void repin_thread(const cpu_set_t* pinned) {
	(void)pinned;
}
#endif

static FILE* popen_rsync(const char* cmd) {
	cpu_set_t pinned;
	bool unpinned = unpin_thread(&pinned);
	FILE* fp = popen(cmd, "r");
	if (unpinned)
		repin_thread(&pinned);
	return fp;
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

// Progress tracking for current phase
volatile int phase_files_done = 0;
volatile int phase_files_total = 0;
volatile int phase_files_transferred = 0;
// The phase's rsync said "Unknown module" (an older peer, no [bios] or
// [collections]).
bool phase_unknown_module = false;

// Parse "xfr#N, to-chk=X/Y" from rsync --info=progress2 output.
static void parse_progress2(const char* line) {
	int xfr, done, total;
	int got = sync_parse_progress2(line, &xfr, &done, &total);
	if (got & SYNC_PROGRESS_XFR)
		phase_files_transferred = xfr;
	if (got & SYNC_PROGRESS_CHK) {
		phase_files_total = total;
		phase_files_done = done;
	}
}

// The top-level entries of a local folder (only its folders when dirs_only);
// none when it doesn't exist.
static void local_entries(const char* path, bool dirs_only, SyncNames* out) {
	DIR* dir = opendir(path);
	if (!dir)
		return;
	struct dirent* e;
	while ((e = readdir(dir)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (dirs_only) {
			char full[MAX_PATH * 2];
			struct stat st;
			snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
			if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode))
				continue;
		}
		sync_names_add(out, e->d_name);
	}
	closedir(dir);
}

// The top-level entries of the peer's roms/<folder> ("" = roms/ itself),
// from its daemon. --8-bit-output: names raw, not with each non-ASCII byte as
// \#ooo. False when rsync fails; its reason (the first "rsync:" or "@ERROR"
// line) goes to the log.
static bool peer_entries(const char* folder, bool dirs_only, SyncNames* out) {
	char cmd[MAX_PATH * 8 + 256];
	char bin_q[MAX_PATH * 4];
	char dir_q[MAX_PATH * 4];
	snprintf(cmd, sizeof(cmd), "'%s' --list-only --8-bit-output --timeout=30 'rsync://%s:%d/roms/%s%s' 2>&1",
			 shq(sync_rsyncd_bin(), bin_q, sizeof(bin_q)), peer_ip, SYNC_RSYNC_PORT, shq(folder, dir_q, sizeof(dir_q)),
			 folder[0] ? "/" : "");
	FILE* fp = popen_rsync(cmd);
	if (!fp)
		return false;
	char line[MAX_PATH * 2];
	char name[MAX_PATH];
	char reason[LOG_LINE_LEN] = "";
	while (fgets(line, sizeof(line), fp)) {
		bool is_dir = false;
		if (sync_list_line_name(line, name, sizeof(name), &is_dir)) {
			if (is_dir || !dirs_only)
				sync_names_add(out, name);
		} else if (!reason[0] && (!strncmp(line, "rsync:", 6) || !strncmp(line, "@ERROR", 6))) {
			snprintf(reason, sizeof(reason), "%.*s", (int)sizeof(reason) - 1, line);
		}
	}
	int status = pclose(fp);
	bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	if (!ok && reason[0] && !sync_cancel)
		log_add(reason);
	return ok;
}

// A folder's entries on this device (local) or the peer.
static bool side_entries(bool local, const char* folder, SyncNames* out) {
	if (!local)
		return peer_entries(folder, false, out);
	char path[MAX_PATH * 2];
	snprintf(path, sizeof(path), "%s/%s", ROMS_PATH, folder);
	local_entries(path, false, out);
	return true;
}

// One side's folders, each listed at most once per phase (a folder is the
// sibling of several others).
typedef struct {
	bool local;
	const SyncNames* folders;
	SyncNames* lists;
	bool* listed;
} FolderListings;

// The entries of folders->items[i], or NULL when listing fails.
static const SyncNames* folder_listing(FolderListings* c, int i) {
	if (!c->listed[i]) {
		if (!side_entries(c->local, c->folders->items[i], &c->lists[i]))
			return NULL;
		c->listed[i] = true;
	}
	return &c->lists[i];
}

static bool append_names(SyncNames* to, const SyncNames* from) {
	for (int i = 0; i < from->count; i++)
		if (!sync_names_add(to, from->items[i]))
			return false;
	return true;
}

// No second copy across a console's emulator folders: writes the ROM run's
// --exclude-from file for SYNC_PHASE_ROMS_PUSH (we send) or _PULL (the peer
// sends). For each sending folder with a sibling on the receiving side, the
// games the receiver keeps in a sibling but not in that folder stay out
// (sync_proto.c). Returns the number of games left out, or -1 when a listing
// or the file fails.
static int write_roms_excludes(int phase) {
	bool push = phase == SYNC_PHASE_ROMS_PUSH;
	SyncNames mine = {0}, theirs = {0}, excludes = {0};
	FolderListings recv = {!push, NULL, NULL, NULL};
	int ret = -1;
	local_entries(ROMS_PATH, true, &mine);
	if (!peer_entries("", true, &theirs))
		goto done;
	const SyncNames* senders = push ? &mine : &theirs;
	recv.folders = push ? &theirs : &mine;
	recv.lists = calloc(recv.folders->count + 1, sizeof(*recv.lists));
	recv.listed = calloc(recv.folders->count + 1, sizeof(*recv.listed));
	if (!recv.lists || !recv.listed)
		goto done;
	for (int i = 0; i < senders->count && !sync_cancel; i++) {
		const char* folder = senders->items[i];
		SyncNames siblings = {0}, sent = {0};
		const SyncNames* kept = NULL;
		static const SyncNames none = {0};
		bool ok = true;
		for (int j = 0; j < recv.folders->count && ok; j++) {
			const SyncNames* list = NULL;
			if (sync_is_sibling(folder, recv.folders->items[j]))
				ok = (list = folder_listing(&recv, j)) && append_names(&siblings, list);
		}
		if (ok && siblings.count) {
			ok = side_entries(push, folder, &sent);
			int x = sync_names_find(recv.folders, folder);
			if (ok && x >= 0)
				ok = (kept = folder_listing(&recv, x)) != NULL;
			if (ok)
				ok = sync_sibling_excludes(folder, &sent, kept ? kept : &none, &siblings, &excludes) >= 0;
		}
		sync_names_free(&siblings);
		sync_names_free(&sent);
		if (!ok)
			goto done;
	}
	if (sync_cancel)
		goto done;

	FILE* fp = fopen(ROMS_EXCLUDES_PATH, "w");
	if (!fp)
		goto done;
	for (int i = 0; i < excludes.count; i++)
		fprintf(fp, "%s\n", excludes.items[i]);
	ret = fclose(fp) == 0 ? excludes.count : -1;

done:
	if (recv.lists)
		for (int i = 0; i < recv.folders->count; i++)
			sync_names_free(&recv.lists[i]);
	free(recv.lists);
	free(recv.listed);
	sync_names_free(&mine);
	sync_names_free(&theirs);
	sync_names_free(&excludes);
	return ret;
}

static int run_rsync_cmd(const char* cmd);

// Copy the contents of `dir` to (push) or from the peer's daemon `module`.
// opts, extra: rsync options, already shell-quoted; extra may be "".
int run_rsync_copy(bool push, const char* module, const char* dir, const char* opts, const char* extra) {
	char cmd[MAX_PATH * 8 + 768]; // two quoted runtime paths + rsync options
	char bin_q[MAX_PATH * 4];
	char dir_q[MAX_PATH * 4];
	shq(sync_rsyncd_bin(), bin_q, sizeof(bin_q));
	shq(dir, dir_q, sizeof(dir_q));
	if (push)
		snprintf(cmd, sizeof(cmd), "'%s' %s %s '%s'/ rsync://%s:%d/%s/ 2>&1",
				 bin_q, opts, extra, dir_q, peer_ip, SYNC_RSYNC_PORT, module);
	else
		snprintf(cmd, sizeof(cmd), "'%s' %s %s rsync://%s:%d/%s/ '%s'/ 2>&1",
				 bin_q, opts, extra, peer_ip, SYNC_RSYNC_PORT, module, dir_q);
	return run_rsync_cmd(cmd);
}

// Run one phase's rsync; the collections phase has its own.
// extra: options the BIOS and ROM phases add, "" for the others.
static int run_rsync_phase(int phase, const char* extra) {
	// --modify-window=1: FAT32 cards keep mtimes at 2-second resolution, so a
	// received file's timestamp rounds down and would otherwise count as
	// changed (and be re-sent) on every later run.
	// No --inplace: a cut transfer would leave a truncated file with a fresh
	// mtime, which --update then prefers over the good copy on both devices.
	// The receiver writes a temp file beside it and renames it when complete.
	const char* rsync_opts = "-rtv --update --no-perms --omit-dir-times --modify-window=1 --info=progress2 " SYNC_RSYNC_TIMEOUT_ARGS " " SYNC_JUNK_CLIENT_ARGS;
	// Of .userdata/shared only the save states and their slot pictures and
	// markers travel (sync_proto.c); settings, recents and RA data stay put.
	char shared_filter[1024];
	if (sync_shared_client_args(shared_filter, sizeof(shared_filter)) < 0)
		return -1;

	switch (phase) {
	case 1:
		return run_rsync_copy(true, "shared", SHARED_DATA_PATH, rsync_opts, shared_filter);
	case 2:
		return run_rsync_copy(true, "saves", SAVES_PATH, rsync_opts, extra);
	case 3:
		return run_rsync_copy(false, "shared", SHARED_DATA_PATH, rsync_opts, shared_filter);
	case 4:
		return run_rsync_copy(false, "saves", SAVES_PATH, rsync_opts, extra);
	case SYNC_PHASE_BIOS_PUSH:
		return run_rsync_copy(true, "bios", BIOS_PATH, rsync_opts, extra);
	case SYNC_PHASE_BIOS_PULL:
		return run_rsync_copy(false, "bios", BIOS_PATH, rsync_opts, extra);
	case SYNC_PHASE_ROMS_PUSH:
		return run_rsync_copy(true, "roms", ROMS_PATH, rsync_opts, extra);
	case SYNC_PHASE_ROMS_PULL:
		return run_rsync_copy(false, "roms", ROMS_PATH, rsync_opts, extra);
	default:
		return -1;
	}
}

// Run one rsync command line and capture its output line by line
// into the log buffer, the progress into the phase counters. rsync's exit code.
static int run_rsync_cmd(const char* cmd) {
	phase_files_done = 0;
	phase_files_total = 0;
	phase_files_transferred = 0;
	phase_unknown_module = false;

	FILE* fp = popen_rsync(cmd);
	if (!fp)
		return -1;

	char line[512];
	while (sync_read_line_cr(line, sizeof(line), fp) != NULL) {
		if (sync_cancel)
			break;

		if (sync_line_is_unknown_module(line))
			phase_unknown_module = true;

		// Skip blank lines and rsync noise
		if (line[0] == '\0')
			continue;
		if (strncmp(line, "sending incremental", 19) == 0)
			continue;
		if (strncmp(line, "receiving incremental", 20) == 0)
			continue;
		if (strncmp(line, "sent ", 5) == 0)
			continue;
		if (strncmp(line, "total size", 10) == 0)
			continue;

		// Check for progress2 info (contains "to-chk=" or "xfr#")
		if (strstr(line, "to-chk=") || strstr(line, "to-check=")) {
			parse_progress2(line);
			continue; // don't add raw progress lines to log
		}

		// Skip lines that are just progress percentages (e.g. "  1,234,567  50%  ...")
		if (line[0] == ' ' && strstr(line, "%"))
			continue;

		log_add(line);
	}

	int status = pclose(fp);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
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
		sync_phase = 0; // 0 = no phase yet; UI shows "Waiting for client..."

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

			// Tail the rsync daemon log for new lines
			if (!daemon_log)
				daemon_log = fopen("/tmp/rsyncd.log", "r");
			if (daemon_log) {
				char logline[512];
				while (sync_tail_line(logline, sizeof(logline), daemon_log) != NULL) {
					int ll = strlen(logline);
					if (ll > 0 && logline[ll - 1] == '\n')
						logline[ll - 1] = '\0';
					if (!logline[0])
						continue;

					// Strip "YYYY/MM/DD HH:MM:SS [PID] " prefix
					const char* msg = logline;
					const char* bracket = strchr(msg, ']');
					if (bracket && *(bracket + 1) == ' ')
						msg = bracket + 2;

					// For transfer lines ("send X" / "recv X"), show just the path
					if (strncmp(msg, "send ", 5) == 0)
						msg += 5;
					else if (strncmp(msg, "recv ", 5) == 0)
						msg += 5;

					if (strstr(msg, "connect from "))
						client_connected = true;
					if (msg[0] && strncmp(msg, "sent ", 5) != 0) // a connection's byte totals
						log_add(msg);
				}
			}

			struct sockaddr_in from;
			int kind = recv_peer_msg(done_sock, buf, sizeof(buf), 200, &from);
			if (kind < 0)
				continue;
			// The client's user may still be on the confirm screen; its ACKs
			// keep this wait going.
			start = time(NULL);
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
		for (int phase = 1; phase <= total_phases && !sync_cancel; phase++) {
			sync_phase = phase;
			log_add(phase_names[phase]);
			bool roms_phase = sync_is_roms_phase(phase);
			bool bios_phase = sync_is_bios_phase(phase);
			int result = 0;
			// A game the receiving side keeps in another emulator folder of
			// the console isn't copied again (no second copy).
			if (roms_phase) {
				int kept = write_roms_excludes(phase);
				if (kept < 0 && sync_cancel) {
					// B during the listing: end as a cancel between phases
					// does (the loop exit below, FAIL to the server included).
					unlink(ROMS_EXCLUDES_PATH);
					break;
				} else if (kept < 0) {
					log_add("ERROR: Couldn't list the ROM folders");
					result = -1;
				} else if (kept > 0) {
					char msg[LOG_LINE_LEN];
					snprintf(msg, sizeof(msg), "  %d games already in another emulator folder", kept);
					log_add(msg);
				}
			}
			const char* extra = "";
			if (roms_phase)
				extra = SYNC_ROMS_NO_ART_ARGS " --exclude-from=" ROMS_EXCLUDES_PATH;
			else if (bios_phase)
				extra = SYNC_BIOS_ARGS;
			int coll_changed = 0, coll_scanned = 0;
			if (phase == SYNC_PHASE_COLLECTIONS) {
				result = sync_collections(&coll_changed, &coll_scanned);
				// B mid-merge: end as a cancel between phases does (FAIL
				// to the server included).
				if (sync_cancel)
					break;
			} else if (result == 0)
				result = run_rsync_phase(phase, extra);
			unlink(ROMS_EXCLUDES_PATH);
			// An older peer has no [bios] or [collections] module (rsync exit
			// 5, "Unknown module"): go on without them rather than fail the
			// sync. Both BIOS phases go: the pull would only fail the same way.
			if (!sync_cancel && sync_phase_skippable(phase, result, phase_unknown_module)) {
				log_add(phase == SYNC_PHASE_COLLECTIONS ? "Collections skipped: update the other device"
														: "BIOS skipped: update the other device");
				if (phase == SYNC_PHASE_BIOS_PUSH)
					phase = SYNC_PHASE_BIOS_PULL;
				continue;
			}
			int phase_transferred = phase_files_transferred;
			int phase_scanned = phase_files_total;
			if (phase == SYNC_PHASE_COLLECTIONS) {
				phase_transferred = coll_changed;
				phase_scanned = coll_scanned;
			}
			// Then the art this side or the peer has none of (never replaced).
			if (result == 0 && roms_phase && !sync_cancel) {
				log_add(phase == SYNC_PHASE_ROMS_PUSH ? "  Pushing missing art" : "  Pulling missing art");
				result = run_rsync_phase(phase, SYNC_ROMS_ART_ARGS);
				phase_transferred += phase_files_transferred;
				phase_scanned += phase_files_total;
			}
			if (result != 0) {
				if (!sync_cancel) { // a cancel kills rsync: its exit code is no error
					char err[LOG_LINE_LEN];
					snprintf(err, sizeof(err), "ERROR: Phase %d failed (exit %d)", phase, result);
					log_add(err);
				}
				notify_peer(FAIL_MSG);
				sync_result = -1;
				sync_done = true;
				return NULL;
			}
			total_transferred += phase_transferred;
			total_scanned += phase_scanned;

			char summary[LOG_LINE_LEN];
			snprintf(summary, sizeof(summary), "  Done: %d files changed out of %d",
					 phase_transferred, phase_scanned);
			log_add(summary);
		}

		if (!sync_cancel) {
			char final_summary[LOG_LINE_LEN];
			snprintf(final_summary, sizeof(final_summary),
					 "Sync complete: %d files changed out of %d total",
					 total_transferred, total_scanned);
			log_add(final_summary);
		}

		// A cancel tells the server it didn't finish: a phone server shows it
		// as failed rather than done.
		notify_peer(sync_cancel ? FAIL_MSG : DONE_MSG);

		sync_result = 0;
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
	snprintf(msg, sizeof(msg), "Syncing with %s via %s", peer_ip, via_cable ? "cable" : "Wi-Fi");
	log_add(msg);
	snprintf(msg, sizeof(msg), "Role: %s", is_server ? "Server" : "Client");
	log_add(msg);
	if (sync_roms)
		log_add("ROMs sync: enabled");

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
