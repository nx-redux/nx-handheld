#include "autoart.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

#include "api.h"
#include "defines.h"
#include "utils.h"
#include "wifi.h"

#define AUTOART_IDLE_MS 600u
#define AUTOART_WIFI_POLL_MS 2000u
#define AUTOART_RETRY_BACKOFF_MS 30000u
#define AUTOART_QUEUE_MAX 8

typedef struct {
	AutoArtTarget target;
	unsigned int mask;
} QueueItem;

static AutoArtLandedCb landed_cb = NULL;
static bool enabled = true;
static bool has_sgdb_key = false;
static bool prefs_loaded = false;

static AutoArtTried tried;

// Current focus observation
static char focus_path[MAX_PATH] = "";
static unsigned int focus_mask = 0;
static uint32_t idle_since = 0;
static bool dispatched_for_idle = false;

// Pending queue (index 0 is next to send; cleared on focus/layout change)
static QueueItem pending[AUTOART_QUEUE_MAX];
static int pending_count = 0;

// Worker subprocess state
static pid_t worker_pid = -1;
static int worker_in_fd = -1;
static int worker_out_fd = -1;
static bool in_flight = false;
static AutoArtTarget flight_target;
static unsigned int flight_mask = 0;
static char read_buf[2048];
static size_t read_len = 0;
static uint32_t backoff_until = 0;

// Cached WiFi status (polled at most every 2s)
static uint32_t wifi_checked_at = 0;
static bool wifi_online = false;

static bool checkOnline(uint32_t now_ms) {
	if (wifi_checked_at == 0 || now_ms - wifi_checked_at >= AUTOART_WIFI_POLL_MS) {
		wifi_checked_at = now_ms;
		wifi_online = Wifi_isConnected();
	}
	return wifi_online;
}

static bool hasSgdbKeyInEnv(void) {
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/scraper.env", SHARED_USERDATA_PATH);
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	bool found = false;
	char line[256];
	while (fgets(line, sizeof(line), f)) {
		const char* p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncmp(p, "STEAMGRIDDB_API_KEY=", 20) == 0) {
			p += 20;
			while (*p == ' ' || *p == '\t' || *p == '"' || *p == '\'')
				p++;
			if (*p && *p != '\r' && *p != '\n')
				found = true;
			break;
		}
	}
	fclose(f);
	return found;
}

void AutoArt_reloadPrefs(void) {
	enabled = true;
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/.scraper/download.txt", SHARED_USERDATA_PATH);
	FILE* f = fopen(path, "r");
	if (f) {
		char line[128];
		while (fgets(line, sizeof(line), f)) {
			char key[32];
			int val;
			if (sscanf(line, "%31[^=]=%d", key, &val) == 2 && strcmp(key, "browse") == 0)
				enabled = (val == 1);
		}
		fclose(f);
	}
	has_sgdb_key = hasSgdbKeyInEnv();
	prefs_loaded = true;
	AutoArtTried_clear(&tried);
	LOG_info("AutoArt: prefs loaded (browse=%d, sgdb=%d)\n", enabled ? 1 : 0, has_sgdb_key ? 1 : 0);
}

void AutoArt_init(AutoArtLandedCb on_landed) {
	signal(SIGPIPE, SIG_IGN);
	landed_cb = on_landed;
	AutoArt_reloadPrefs();
	focus_path[0] = '\0';
	focus_mask = 0;
	pending_count = 0;
	in_flight = false;
	read_len = 0;
	backoff_until = 0;
	wifi_checked_at = 0;
}

static void closeWorkerFds(void) {
	if (worker_in_fd >= 0) {
		close(worker_in_fd);
		worker_in_fd = -1;
	}
	if (worker_out_fd >= 0) {
		close(worker_out_fd);
		worker_out_fd = -1;
	}
	in_flight = false;
	read_len = 0;
}

void AutoArt_stop(void) {
	pending_count = 0;
	closeWorkerFds();
	if (worker_pid > 0) {
		kill(worker_pid, SIGTERM);
		int status = 0;
		// Wait briefly for clean exit, then force kill so game launches never stall
		for (int i = 0; i < 15; i++) {
			pid_t r = waitpid(worker_pid, &status, WNOHANG);
			if (r == worker_pid || (r < 0 && errno == ECHILD)) {
				worker_pid = -1;
				return;
			}
			usleep(10000);
		}
		kill(worker_pid, SIGKILL);
		waitpid(worker_pid, &status, 0);
		worker_pid = -1;
	}
}

static bool ensureWorker(uint32_t now_ms) {
	if (worker_pid > 0 && worker_in_fd >= 0 && worker_out_fd >= 0)
		return true;
	if (backoff_until && (int32_t)(now_ms - backoff_until) < 0)
		return false;
	backoff_until = now_ms + AUTOART_RETRY_BACKOFF_MS; // every failure below waits before the next try

#ifndef NX_DESKTOP
	char elf[MAX_PATH];
	snprintf(elf, sizeof(elf), "%s/Tools/Artwork Manager.pak/scraper.elf", PAKS_PATH);
	if (access(elf, X_OK) != 0)
		return false;
#endif

	int to_child[2], from_child[2];
	if (pipe(to_child) != 0)
		return false;
	if (pipe(from_child) != 0) {
		close(to_child[0]);
		close(to_child[1]);
		return false;
	}

#ifdef NX_DESKTOP
	// Set FD_CLOEXEC on parent pipe ends so the spawned child does not inherit them.
	fcntl(to_child[1], F_SETFD, FD_CLOEXEC);
	fcntl(from_child[0], F_SETFD, FD_CLOEXEC);
	pid_t pid = desktop_spawn_scraper_worker(to_child[0], from_child[1]);
	if (pid < 0) {
		close(to_child[0]);
		close(to_child[1]);
		close(from_child[0]);
		close(from_child[1]);
		return false;
	}
#else
	pid_t pid = fork();
	if (pid < 0) {
		close(to_child[0]);
		close(to_child[1]);
		close(from_child[0]);
		close(from_child[1]);
		return false;
	}
	if (pid == 0) {
		dup2(to_child[0], STDIN_FILENO);
		dup2(from_child[1], STDOUT_FILENO);
		int devnull = open("/dev/null", O_WRONLY);
		if (devnull >= 0) {
			dup2(devnull, STDERR_FILENO);
			close(devnull);
		}
		close(to_child[0]);
		close(to_child[1]);
		close(from_child[0]);
		close(from_child[1]);
		char* argv[] = {elf, "--worker", NULL};
		execv(elf, argv);
		_exit(127);
	}
#endif

	close(to_child[0]);
	close(from_child[1]);
	int flags = fcntl(from_child[0], F_GETFL, 0);
	if (flags >= 0)
		fcntl(from_child[0], F_SETFL, flags | O_NONBLOCK);

	worker_pid = pid;
	worker_in_fd = to_child[1];
	worker_out_fd = from_child[0];
	read_len = 0;
	in_flight = false;
	backoff_until = 0;
	return true;
}

// Check which bits of `want_mask` are genuinely missing on disk for `entry_path`.
static unsigned int missingMaskFor(const char* entry_path, unsigned int want_mask) {
	unsigned int missing = 0;
	char p[MAX_PATH];

	bool has_sq = false, has_land = false, has_port = false, has_hero = false;
	bool has_box3d = false, has_box2d = false, has_ss = false, has_wheel = false, has_mix = false;

	if (want_mask & (ARTMASK_SQUARE | ARTMASK_PORTRAIT | ARTMASK_LANDSCAPE | ARTMASK_BACKGROUND |
					 ARTMASK_BOX3D | ARTMASK_BOX2D | ARTMASK_WHEEL | ARTMASK_MIX)) {
		if (want_mask & ARTMASK_SQUARE) {
			has_sq = ROM_findArtVariant(entry_path, "square", p, sizeof(p));
			if (!has_sq) {
				if (has_sgdb_key) {
					missing |= ARTMASK_SQUARE;
				} else {
					has_box2d = ROM_findArtVariant(entry_path, "boxart2d", p, sizeof(p));
					has_ss = ROM_findArtVariant(entry_path, "screenshot", p, sizeof(p));
					if (!has_box2d && !has_ss)
						missing |= ARTMASK_SQUARE;
				}
			}
		}
		if (want_mask & ARTMASK_PORTRAIT) {
			has_port = ROM_findArtVariant(entry_path, "portrait", p, sizeof(p));
			if (!has_port) {
				if (has_sgdb_key) {
					missing |= ARTMASK_PORTRAIT;
				} else {
					if (!has_box2d)
						has_box2d = ROM_findArtVariant(entry_path, "boxart2d", p, sizeof(p));
					if (!has_ss)
						has_ss = ROM_findArtVariant(entry_path, "screenshot", p, sizeof(p));
					if (!has_box2d && !has_ss)
						missing |= ARTMASK_PORTRAIT;
				}
			}
		}
		if (want_mask & ARTMASK_LANDSCAPE) {
			has_land = ROM_findArtVariant(entry_path, "landscape", p, sizeof(p));
			if (!has_land) {
				if (has_sgdb_key) {
					missing |= ARTMASK_LANDSCAPE;
				} else {
					has_hero = ROM_findArtVariant(entry_path, "hero", p, sizeof(p));
					if (!has_hero) {
						if (!has_ss)
							has_ss = ROM_findArtVariant(entry_path, "screenshot", p, sizeof(p));
						if (!has_ss)
							missing |= ARTMASK_LANDSCAPE;
					}
				}
			}
		}
		if (want_mask & ARTMASK_BACKGROUND) {
			if (!has_hero)
				has_hero = ROM_findArtVariant(entry_path, "hero", p, sizeof(p));
			if (!has_hero) {
				if (has_sgdb_key) {
					missing |= ARTMASK_BACKGROUND;
				} else {
					if (!has_land)
						has_land = ROM_findArtVariant(entry_path, "landscape", p, sizeof(p));
					if (!has_land) {
						if (!has_ss)
							has_ss = ROM_findArtVariant(entry_path, "screenshot", p, sizeof(p));
						if (!has_ss)
							missing |= ARTMASK_BACKGROUND;
					}
				}
			}
		}
		if (want_mask & ARTMASK_BOX3D) {
			has_box3d = ROM_findArtVariant(entry_path, "boxart", p, sizeof(p));
			if (!has_box2d)
				has_box2d = ROM_findArtVariant(entry_path, "boxart2d", p, sizeof(p));
			if (!has_box3d && !has_box2d)
				missing |= ARTMASK_BOX3D;
		}
		if (want_mask & ARTMASK_BOX2D) {
			if (!has_box2d)
				has_box2d = ROM_findArtVariant(entry_path, "boxart2d", p, sizeof(p));
			if (!has_box3d)
				has_box3d = ROM_findArtVariant(entry_path, "boxart", p, sizeof(p));
			if (!has_box2d && !has_box3d)
				missing |= ARTMASK_BOX2D;
		}
		if (want_mask & ARTMASK_WHEEL) {
			has_wheel = ROM_findArtVariant(entry_path, "wheel", p, sizeof(p));
			if (!has_wheel)
				missing |= ARTMASK_WHEEL;
		}
		if (want_mask & ARTMASK_MIX) {
			has_mix = ROM_findArtVariant(entry_path, "mix", p, sizeof(p));
			if (!has_mix)
				missing |= ARTMASK_MIX;
		}
	}

	if (want_mask & ARTMASK_INFO) {
		if (!ROM_findInfoJson(entry_path, p, sizeof(p)))
			missing |= ARTMASK_INFO;
	}

	return missing;
}

static void dispatchNext(uint32_t now_ms) {
	if (in_flight || pending_count <= 0)
		return;
	if (!enabled || !checkOnline(now_ms))
		return;
	if (!ensureWorker(now_ms))
		return;

	QueueItem item = pending[0];
	if (pending_count > 1)
		memmove(&pending[0], &pending[1], (size_t)(pending_count - 1) * sizeof(pending[0]));
	pending_count--;

	char line[2048];
	int n = snprintf(line, sizeof(line), "%x\t%s\t%s\t%s\n",
					 item.mask, item.target.tag, item.target.rom_path, item.target.out_png);
	if (n <= 0 || (size_t)n >= sizeof(line))
		return;

	ssize_t w = write(worker_in_fd, line, (size_t)n);
	if (w != (ssize_t)n) {
		AutoArt_stop();
		backoff_until = now_ms + AUTOART_RETRY_BACKOFF_MS;
		return;
	}

	flight_target = item.target;
	flight_mask = item.mask;
	in_flight = true;
	LOG_info("AutoArt: fetching mask=0x%x %s\n", item.mask, item.target.rom_path);
}

bool AutoArt_due(uint32_t now_ms, const char* entry_path, unsigned int slot_mask) {
	if (!prefs_loaded)
		AutoArt_reloadPrefs();
	if (!enabled || !entry_path || !entry_path[0] || slot_mask == 0) {
		if (focus_path[0] || pending_count > 0) {
			focus_path[0] = '\0';
			focus_mask = 0;
			pending_count = 0;
			dispatched_for_idle = false;
		}
		return false;
	}

	if (strcmp(focus_path, entry_path) != 0 || focus_mask != slot_mask) {
		snprintf(focus_path, sizeof(focus_path), "%s", entry_path);
		focus_mask = slot_mask;
		idle_since = now_ms;
		pending_count = 0; // drop unstarted neighbors so the new focus always wins
		dispatched_for_idle = false;
		return false;
	}

	if (dispatched_for_idle || now_ms - idle_since < AUTOART_IDLE_MS || !checkOnline(now_ms))
		return false;
	dispatched_for_idle = true;
	return true;
}

void AutoArt_queue(uint32_t now_ms, const AutoArtTarget* targets, int count) {
	pending_count = 0;
	for (int i = 0; i < count && pending_count < AUTOART_QUEUE_MAX; i++) {
		if (!targets[i].rom_path[0] || !targets[i].tag[0] || !targets[i].out_png[0])
			continue;
		// Focused item may already be in flight from a previous dwell
		if (in_flight && strcmp(flight_target.rom_path, targets[i].rom_path) == 0)
			continue;
		unsigned int missing = missingMaskFor(targets[i].entry_path, focus_mask);
		unsigned int already = AutoArtTried_get(&tried, targets[i].rom_path);
		unsigned int rem = missing & ~already;
		if (rem == 0)
			continue;
		pending[pending_count].target = targets[i];
		pending[pending_count].mask = rem;
		pending_count++;
	}

	dispatchNext(now_ms);
}

// The worker died or its pipe broke: the request it was on counts as tried, or a ROM that crashes it would be sent
// again on every return to the game.
static void workerLost(uint32_t now_ms) {
	if (in_flight)
		AutoArtTried_mark(&tried, flight_target.rom_path, flight_mask);
	AutoArt_stop();
	backoff_until = now_ms + AUTOART_RETRY_BACKOFF_MS;
}

bool AutoArt_poll(uint32_t now_ms) {
	bool any_landed = false;

	if (worker_out_fd >= 0) {
		for (;;) {
			if (read_len >= sizeof(read_buf) - 1)
				read_len = 0;
			ssize_t r = read(worker_out_fd, read_buf + read_len, sizeof(read_buf) - 1 - read_len);
			if (r > 0) {
				read_len += (size_t)r;
				read_buf[read_len] = '\0';

				char* line_start = read_buf;
				char* nl;
				while ((nl = strchr(line_start, '\n')) != NULL) {
					*nl = '\0';
					if (strncmp(line_start, "AUTOART\t", 8) == 0) {
						char* status = line_start + 8;
						char* rom = strchr(status, '\t');
						char* out = rom ? strchr(rom + 1, '\t') : NULL;
						if (rom)
							*rom++ = '\0';
						if (out)
							*out++ = '\0';
						in_flight = false;
						if (flight_mask) {
							AutoArtTried_mark(&tried, flight_target.rom_path, flight_mask);
							flight_mask = 0;
						}
						if (strcmp(status, "OK") == 0 && landed_cb && rom && out) {
							const char* entry_path =
								(strcmp(rom, flight_target.rom_path) == 0) ? flight_target.entry_path : rom;
							landed_cb(entry_path, out);
							any_landed = true;
						}
					}
					line_start = nl + 1;
				}
				size_t leftover = strlen(line_start);
				if (leftover > 0 && line_start != read_buf)
					memmove(read_buf, line_start, leftover);
				read_len = leftover;
				read_buf[read_len] = '\0';
			} else if (r == 0) {
				workerLost(now_ms);
				break;
			} else {
				if (errno == EAGAIN || errno == EWOULDBLOCK)
					break;
				workerLost(now_ms);
				break;
			}
		}
	}

	if (!in_flight && pending_count > 0)
		dispatchNext(now_ms);

	return any_landed;
}
