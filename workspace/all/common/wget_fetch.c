#define _GNU_SOURCE
#include "wget_fetch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <sys/stat.h>
#include "defines.h"
#include "api.h"
// CA-bundle resolver shared with http.c: picks the bundle to verify TLS
// against, or NULL on a card without one.
#include "ca_bundle.h"
#include "utils.h" // shellEscapeQuotes

#define MAX_DOWNLOAD_PATH 1024 // WgetDownloadJob.filepath

// Path to wget binary in shared system bin.
static const char* wget_bin_path(void) {
	static char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/wget", SHARED_BIN_PATH);
	return path;
}

// Fetch tool: the vendored wget. Resolved once; downloads are unavailable
// on a card without it.
static int wget_available(void) {
#ifdef NX_DESKTOP
	// desktop: desktop_shell.c runs every wget command as /usr/bin/curl; the
	// vendored aarch64 wget on the SD folder is never run (nor executable there)
	return 1;
#endif
	static int avail = -1;
	if (avail < 0)
		avail = access(wget_bin_path(), X_OK) == 0;
	return avail;
}

// Escape a string for use inside single quotes in shell commands. A string
// that does not fit comes back empty (never cut mid-escape).
static void shell_escape_single(const char* src, char* dst, int dst_size) {
	shellEscapeQuotes(dst, (size_t)dst_size, src);
}

// URLs come from third parties too (podcast feeds, search results): wget reads
// one that starts with '-' as an option, eg. --output-file=<path>, which empties
// that file.
static bool is_http_url(const char* url) {
	if (strncasecmp(url, "http://", 7) == 0 || strncasecmp(url, "https://", 8) == 0)
		return true;
	LOG_error("[WgetFetch] not an http(s) URL, refused: %s\n", url);
	return false;
}

// TLS verification argument for wget. NX Redux ships a CA bundle (the
// firmware carries none), so when nx_ca_bundle_path() finds one we verify
// against it; on a card without any bundle verification is skipped
// (--no-check-certificate). --check-certificate=on is
// required: the vendored wget is built with certificate checks OFF by
// default, and --ca-certificate alone does not turn them on (it accepts
// self-signed and wrong-host certificates).
// Written into a caller-provided buffer so the download threads never share
// state.
static void fetch_tls_arg(char* buf, int buf_size) {
	const char* ca = nx_ca_bundle_path();
	if (!ca) {
		snprintf(buf, buf_size, "%s", "--no-check-certificate");
		return;
	}
	char esc[MAX_PATH * 4];
	shell_escape_single(ca, esc, sizeof(esc));
	snprintf(buf, buf_size, "--check-certificate=on --ca-certificate='%s'", esc);
}

// Creates a unique, empty temp file (mkstemp) for one fetch. Several threads
// of one process (musicplayer: album art, podcast refresh, artwork, search)
// fetch at once, so a per-process name would have them overwrite and delete
// each other's downloads. Returns 0, or -1 if /tmp is unusable.
static int make_tmpfile(char* path, size_t size, const char* prefix) {
	snprintf(path, size, "/tmp/%s_XXXXXX", prefix);
	int fd = mkstemp(path);
	if (fd < 0) {
		LOG_error("[WgetFetch] can't create temp file: %s\n", path);
		return -1;
	}
	close(fd);
	return 0;
}

// Reads a fetched temp file into a new buffer (NUL-terminated). Returns the
// byte count, -1 on a read error or an empty file, or -2 when the file is
// larger than max_size (nothing is returned: a cut body must never be parsed
// as if it were whole).
static int read_tmpfile(const char* tmpfile, int max_size, uint8_t** out) {
	*out = NULL;
	FILE* fp = fopen(tmpfile, "rb");
	if (!fp)
		return -1;
	struct stat st;
	if (fstat(fileno(fp), &st) != 0 || st.st_size <= 0) {
		fclose(fp);
		return -1;
	}
	if (st.st_size > max_size) {
		fclose(fp);
		return -2;
	}
	uint8_t* buf = malloc((size_t)st.st_size + 1);
	if (!buf) {
		fclose(fp);
		return -1;
	}
	size_t n = fread(buf, 1, (size_t)st.st_size, fp);
	fclose(fp);
	if (n != (size_t)st.st_size) {
		free(buf);
		return -1;
	}
	buf[n] = '\0';
	*out = buf;
	return (int)n;
}

// Runs wget for url into tmpfile. Returns 0 when it produced a non-empty file;
// strict also requires a clean exit (a cut-off transfer leaves a partial file).
static int fetch_to_tmpfile(const char* url, const char* tmpfile, bool strict) {
	if (!is_http_url(url))
		return -1;

	char safe_url[4096];
	shell_escape_single(url, safe_url, sizeof(safe_url));

	char tls_arg[MAX_PATH * 4 + 64];
	fetch_tls_arg(tls_arg, sizeof(tls_arg));

	char cmd[8192];
	snprintf(cmd, sizeof(cmd),
			 "%s %s -q -T 15 -t 2"
			 " -O '%s' -- '%s' 2>/dev/null",
			 wget_bin_path(), tls_arg, tmpfile, safe_url);

	int ret = system(cmd);
	if (ret != 0) {
		// Check if file was created despite non-zero exit (partial download)
		struct stat st;
		if (strict || stat(tmpfile, &st) != 0 || st.st_size == 0) {
			LOG_error("[WgetFetch] Failed to fetch: %s (exit=%d)\n", url, ret);
			return -1;
		}
	}
	return 0;
}

int wget_fetch_alloc(const char* url, int max_size, uint8_t** out) {
	if (!out)
		return -1;
	*out = NULL;
	if (!url || max_size <= 0 || !wget_available())
		return -1;
	char tmpfile[64];
	if (make_tmpfile(tmpfile, sizeof(tmpfile), "wget") != 0)
		return -1;
	int total = -1;
	if (fetch_to_tmpfile(url, tmpfile, true) == 0) {
		total = read_tmpfile(tmpfile, max_size, out);
		if (total == -2)
			LOG_error("[WgetFetch] response over %d bytes, rejected: %s\n", max_size, url);
		else if (total < 0)
			LOG_error("[WgetFetch] Empty response for: %s\n", url);
	}
	unlink(tmpfile);
	return total;
}

int wget_fetch(const char* url, uint8_t* buffer, int buffer_size) {
	if (!url || !buffer || buffer_size <= 0) {
		LOG_error("[WgetFetch] Invalid parameters\n");
		return -1;
	}

	if (!wget_available())
		return -1;

	// A temp file: popen + "-O -" has pipe issues when called from SDL/audio threads
	char tmpfile[64];
	if (make_tmpfile(tmpfile, sizeof(tmpfile), "wget") != 0)
		return -1;
	if (fetch_to_tmpfile(url, tmpfile, false) != 0) {
		unlink(tmpfile);
		return -1;
	}

	// Read temp file into buffer
	FILE* fp = fopen(tmpfile, "rb");
	if (!fp) {
		LOG_error("[WgetFetch] Failed to open temp file for: %s\n", url);
		unlink(tmpfile);
		return -1;
	}

	int total = fread(buffer, 1, buffer_size - 1, fp);
	fclose(fp);
	unlink(tmpfile);

	if (total <= 0) {
		LOG_error("[WgetFetch] Empty response for: %s\n", url);
		return -1;
	}

	return total;
}

int wget_fetch_headers_noredirect(const char* url, char* buffer, int buffer_size) {
	if (!url || !buffer || buffer_size <= 0) {
		LOG_error("[WgetFetch] Invalid parameters\n");
		return -1;
	}

	if (!is_http_url(url) || !wget_available())
		return -1;
	char tmpfile[64];
	if (make_tmpfile(tmpfile, sizeof(tmpfile), "wget_hdr") != 0)
		return -1;

	char safe_url[4096];
	shell_escape_single(url, safe_url, sizeof(safe_url));

	// -S writes server headers to stderr; with --max-redirect=0 wget exits
	// non-zero on a redirect, so success is judged by the captured headers,
	// not the exit code.
	char tls_arg[MAX_PATH * 4 + 64];
	fetch_tls_arg(tls_arg, sizeof(tls_arg));

	char cmd[8192];
	snprintf(cmd, sizeof(cmd),
			 "%s %s -S --max-redirect=0 -T 15 -t 2"
			 " -O /dev/null -- '%s' 2>'%s'",
			 wget_bin_path(), tls_arg, safe_url, tmpfile);

	system(cmd);

	FILE* fp = fopen(tmpfile, "rb");
	if (!fp) {
		LOG_error("[WgetFetch] Failed to open header dump for: %s\n", url);
		unlink(tmpfile);
		return -1;
	}

	int total = fread(buffer, 1, buffer_size - 1, fp);
	fclose(fp);
	unlink(tmpfile);

	if (total <= 0) {
		LOG_error("[WgetFetch] Empty header dump for: %s\n", url);
		return -1;
	}

	buffer[total] = '\0';
	return total;
}

// Stops a background download started by wget_download_file: kills the wget
// whose PID the launch shell wrote to pid_file, then waits briefly for the
// shell to drop its done marker so the caller can remove it.
static void kill_download(const char* pid_file, const char* done_marker) {
	for (int i = 0; i < 10; i++) { // the shell writes the PID right after the fork
		FILE* f = fopen(pid_file, "r");
		long pid = 0;
		if (f) {
			int got = fscanf(f, "%ld", &pid);
			fclose(f);
			if (got == 1 && pid > 1) {
				if (access(done_marker, F_OK) != 0) // not finished (and reaped) already
					kill((pid_t)pid, SIGTERM);
				break;
			}
		}
		usleep(100000);
	}
	for (int i = 0; i < 20 && access(done_marker, F_OK) != 0; i++)
		usleep(50000);
	unlink(pid_file);
}

#define GONE_POLLS 25	 // 5 s of 200 ms polls
#define NO_PID_POLLS 150 // 30 s

// How many polls to wait for the done marker when no wget seems to be behind
// pid_file; 0 while one may be. Long when the file is missing: the card may have
// gone read-only, or be so slow that the shell is still creating it with wget
// running, and a caller that tries again too early would have two of them write
// one file. An empty file (full card) says nothing.
static int download_gone_limit(const char* pid_file) {
	FILE* f = fopen(pid_file, "r");
	if (!f)
		return errno == ENOENT ? NO_PID_POLLS : 0;
	long pid = 0;
	int got = fscanf(f, "%ld", &pid);
	fclose(f);
	return got == 1 && pid > 1 && kill((pid_t)pid, 0) != 0 && errno == ESRCH ? GONE_POLLS : 0;
}

// wget_headers_file_size of a dump on disk, 0 when it cannot be read.
static long headers_file_size(const char* headers_file) {
	FILE* hf = fopen(headers_file, "r");
	if (!hf)
		return 0;
	long size = wget_headers_file_size(hf);
	fclose(hf);
	return size;
}

int wget_download_file(const char* url, const char* filepath,
					   volatile int* progress_pct, volatile bool* should_stop,
					   volatile int* speed_bps_out, volatile int* eta_sec_out) {
	if (!url || !filepath) {
		LOG_error("[WgetFetch] download: invalid parameters\n");
		return -1;
	}

	if (progress_pct)
		*progress_pct = 0;
	if (speed_bps_out)
		*speed_bps_out = 0;
	if (eta_sec_out)
		*eta_sec_out = 0;

	if (!is_http_url(url))
		return -1;

	// Shell-escape URL and filepath for safe use in shell commands
	char safe_url[4096];
	char safe_filepath[2048];
	shell_escape_single(url, safe_url, sizeof(safe_url));
	shell_escape_single(filepath, safe_filepath, sizeof(safe_filepath));

	// A cut marker name could collide with the download itself, so a path too
	// long for the marker buffers is refused.
	char done_marker[MAX_DOWNLOAD_PATH + 16];
	char headers_file[MAX_DOWNLOAD_PATH + 16];
	char pid_file[MAX_DOWNLOAD_PATH + 16];
	if (strlen(filepath) >= MAX_DOWNLOAD_PATH) {
		LOG_error("[WgetFetch] download: path too long: %s\n", filepath);
		return -1;
	}
	char cmd[8192];
	snprintf(done_marker, sizeof(done_marker), "%s.done", filepath);
	snprintf(headers_file, sizeof(headers_file), "%s.headers", filepath);
	snprintf(pid_file, sizeof(pid_file), "%s.pid", filepath);
	char safe_done_marker[2048];
	char safe_headers_file[2048];
	char safe_pid_file[2048];
	shell_escape_single(done_marker, safe_done_marker, sizeof(safe_done_marker));
	shell_escape_single(headers_file, safe_headers_file, sizeof(safe_headers_file));
	shell_escape_single(pid_file, safe_pid_file, sizeof(safe_pid_file));

	// Remove any stale markers
	unlink(done_marker);
	unlink(headers_file);
	unlink(pid_file);

	// Download with -S to capture response headers (Content-Length) via stderr.
	if (!wget_available())
		return -1;
	char tls_arg[MAX_PATH * 4 + 64];
	fetch_tls_arg(tls_arg, sizeof(tls_arg));
	// On a read-only card the shell below can create none of its files, so
	// wget never starts and the done marker never comes.
	FILE* hf = fopen(headers_file, "w");
	if (!hf) {
		LOG_error("[WgetFetch] download: can't write %s: %s\n", headers_file, strerror(errno));
		return -1;
	}
	fclose(hf);
	// wget's PID goes to pid_file so a cancel or stall can kill exactly it
	snprintf(cmd, sizeof(cmd),
			 "(%s %s -S -T 30 -t 2"
			 " -O '%s' -- '%s' 2>'%s' & echo $! >'%s'; wait $!; touch '%s') &",
			 wget_bin_path(), tls_arg, safe_filepath, safe_url, safe_headers_file, safe_pid_file, safe_done_marker);
	if (system(cmd) != 0) {
		LOG_error("[WgetFetch] download: can't start the shell: %s\n", url);
		unlink(headers_file);
		return -1;
	}

	int result = -1;
	long total_size = 0;
	bool headers_parsed = false;
	long prev_size = 0;
	struct timespec prev_time;
	clock_gettime(CLOCK_MONOTONIC, &prev_time);
	struct timespec stall_start = prev_time;
	long stall_size = 0; // File size when stall tracking started
	int gone_polls = 0;	 // polls without data, a wget process or a done marker
	int gone_limit = 0;	 // the limit they count towards

	// Check initial file size
	struct stat init_st;
	if (stat(filepath, &init_st) == 0) {
		prev_size = init_st.st_size;
		stall_size = init_st.st_size;
	}

	while (!(should_stop && *should_stop)) {
		// Check if download is complete
		if (access(done_marker, F_OK) == 0) {
			break;
		}

		// Size for progress. A retry can answer with another size, so the size
		// check after the download parses again.
		if (!headers_parsed) {
			long cl = headers_file_size(headers_file);
			// Only trust if it looks like a real file size (> 1KB)
			if (cl > 1024) {
				total_size = cl;
				headers_parsed = true;
			}
		}

		struct stat st;
		long curr_size = 0;
		if (stat(filepath, &st) == 0) {
			curr_size = st.st_size;

			// Update progress
			if (progress_pct && total_size > 0) {
				int pct = (int)((curr_size * 100) / total_size);
				if (pct > 99)
					pct = 99;
				*progress_pct = pct;
			}
		}

		// Speed and ETA calculation (every poll cycle)
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		double elapsed = (now.tv_sec - prev_time.tv_sec) +
						 (now.tv_nsec - prev_time.tv_nsec) / 1e9;

		if (elapsed >= 1.0) {
			long bytes_delta = curr_size - prev_size;
			int speed = (int)(bytes_delta / elapsed);
			if (speed < 0)
				speed = 0;
			if (speed_bps_out)
				*speed_bps_out = speed;
			if (eta_sec_out && speed > 0 && total_size > 0) {
				*eta_sec_out = (int)((total_size - curr_size) / speed);
			} else if (eta_sec_out) {
				*eta_sec_out = 0;
			}
			prev_size = curr_size;
			prev_time = now;
		}

		// Stall detection: only after data has started flowing
		if (curr_size != stall_size) {
			stall_size = curr_size;
			stall_start = now;
		} else if (curr_size > 0) {
			double stall_elapsed = (now.tv_sec - stall_start.tv_sec) +
								   (now.tv_nsec - stall_start.tv_nsec) / 1e9;
			if (stall_elapsed >= 60.0) {
				LOG_error("[WgetFetch] download stalled for 60s, killing: %s\n", url);
				kill_download(pid_file, done_marker);
				unlink(done_marker);
				unlink(headers_file);
				if (speed_bps_out)
					*speed_bps_out = 0;
				if (eta_sec_out)
					*eta_sec_out = 0;
				return -1;
			}
		}

		// No data yet: no time limit while wget runs (it may try several slow
		// addresses), but once it is gone the marker follows at once or never.
		int limit = curr_size > 0 ? 0 : download_gone_limit(pid_file);
		if (limit != gone_limit) { // a PID file that turns up late starts a new count
			gone_limit = limit;
			gone_polls = 0;
		}
		if (limit > 0 && ++gone_polls >= limit) {
			LOG_error("[WgetFetch] download ended without a result: %s\n", url);
			unlink(headers_file);
			unlink(pid_file);
			return -1;
		}

		usleep(200000); // 200ms polling interval
	}

	if (should_stop && *should_stop) {
		kill_download(pid_file, done_marker);
		unlink(done_marker);
		unlink(headers_file);
		unlink(filepath);
		if (speed_bps_out)
			*speed_bps_out = 0;
		if (eta_sec_out)
			*eta_sec_out = 0;
		return -1;
	}

	// Verify download against the file size the server gave (0 = none)
	total_size = headers_file_size(headers_file);
	unlink(done_marker);
	unlink(headers_file);
	unlink(pid_file);
	if (speed_bps_out)
		*speed_bps_out = 0;
	if (eta_sec_out)
		*eta_sec_out = 0;

	struct stat st;
	if (stat(filepath, &st) == 0 && st.st_size > 0) {
		// If the server told us the size, reject a truncated file: a mid-transfer
		// disconnect otherwise reports success and the episode plays half.
		if (total_size > 0 && st.st_size < total_size) {
			LOG_error("[WgetFetch] truncated download (%ld/%ld bytes): %s\n",
					  (long)st.st_size, total_size, url);
			return -1;
		}
		result = (int)st.st_size;
		if (progress_pct)
			*progress_pct = 100;
	} else {
		LOG_error("[WgetFetch] download failed: %s\n", url);
	}

	return result;
}

static void* wget_job_thread(void* arg) {
	WgetDownloadJob* job = arg;
	job->result = wget_download_file(job->url, job->filepath, &job->progress, &job->cancel, &job->speed, &job->eta);
	job->done = true;
	return NULL;
}

bool wget_job_start(WgetDownloadJob* job, const char* url, const char* filepath, int initial_progress) {
	memset(job, 0, sizeof(*job));
	snprintf(job->url, sizeof(job->url), "%s", url);
	snprintf(job->filepath, sizeof(job->filepath), "%s", filepath);
	job->progress = initial_progress;
	return pthread_create(&job->thread, NULL, wget_job_thread, job) == 0;
}

void wget_job_join(WgetDownloadJob* job) {
	pthread_join(job->thread, NULL);
}
