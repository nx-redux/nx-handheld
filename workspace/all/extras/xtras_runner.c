// Xtras' install / uninstall: the pre-flight checks, running an entry's scripts and
// their progress and result pages.
#include <dirent.h>
#include <netdb.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h> // WIFEXITED/WEXITSTATUS on run_entry_script's pclose() status
#include <unistd.h>

#include "defines.h"
#include "api.h"
#include "ui_confirmdialog.h"
#include "ui_downloadprogress.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "utils.h" // escapeSingleQuotes
#include "card_space.h"
#include "extras_internal.h"

bool entry_need_text(const AddonEntry* e, char* out, size_t n) {
	uint64_t cluster = 0;
	if (e->files <= 0 || !card_cluster_bytes(SDCARD_PATH, &cluster))
		return false;
	card_space_format(xtras_need_bytes(e, cluster), out, n);
	return true;
}

// --- pre-flight -----------------------------------------------------------
// Checked right before A on the detail screen: install.sh assumes both a
// working internet connection and enough free space, and fails ugly (partway
// through a download, or mid-extract) when either is missing. Catch the
// common cases up front with a friendly message instead.
const char* preflight(AddonEntry* e) {
	if (!e->version_internal) {
		struct addrinfo* res = NULL;
		struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
		if (getaddrinfo("github.com", "443", &hints, &res) != 0 || !res)
			return "No network - connect WiFi first";
		freeaddrinfo(res);
	}

	uint64_t avail = 0;
	if (fs_avail_bytes(SDCARD_PATH, &avail)) {
		uint64_t cluster = 0;
		(void)card_cluster_bytes(SDCARD_PATH, &cluster);
		if (avail < xtras_need_bytes(e, cluster)) {
			static char msg[96];
			char need[32];
			if (!entry_need_text(e, need, sizeof(need)))
				return "Not enough free space on SD card";
			snprintf(msg, sizeof(msg), "Not enough space: needs %s free on this card", need);
			return msg;
		}
	}
	return NULL;
}

// --- entry-script runner: popen install.sh/uninstall.sh, stream lines -----
// error_line keeps the LAST line that starts with ERROR_LINE_PREFIX, for the
// on-screen failure subtitle. Not simply the last line: fail() can print a
// line after its own "ERROR: ..." (a "launcher removed - re-run install"
// notice), and a script killed by a signal or exiting without an "ERROR: "
// line leaves an ordinary progress line last, which would read as if it
// explained the failure - a fixed generic sentence is shown then.
#define TAIL_LINE_MAX 96
// Convention shared with install.sh/uninstall.sh's fail() helper: a failure's
// real explanation is always its own line starting with exactly this prefix.
#define ERROR_LINE_PREFIX "ERROR: "

// Terminal result dialog: why it ended in `subtitle`, where the log is in `detail` (NULL to omit).
static void show_result(const char* title, const char* subtitle, const char* detail) {
	UI_confirmModalDetail(screen, title, subtitle, detail, (char*[]){"B", "OK", NULL}, NULL, false, true);
}

// show_bar is always true: install.sh/uninstall.sh emit at least one @NN hint before this is
// first called, per their contract.
static void draw_progress_screen(const char* menu_title, const char* status,
								 const char* detail, int progress) {
	GFX_clear(screen);
	UI_renderMenuBarPage(screen, "Xtras", menu_title);
	UI_renderDownloadProgress(screen, &(UIDownloadProgress){
										  .status = status,
										  .detail = detail,
										  .progress = progress,
										  .show_bar = true,
									  });
	GFX_flip(screen);
}

// install.sh/uninstall.sh's shared env contract:
// PLATFORM and SDCARD_PATH are already C-level build/platform constants
// (defines.h / -DPLATFORM), so they're used directly. LOGS_PATH has no such
// constant - it only exists as a shell var exported by MinUI.pak's
// launch.sh and inherited down the process tree that eventually execs
// extras.elf - so it's read at runtime via getenv(), with a fallback built
// the same way launch.sh derives it (USERDATA_PATH/logs) in case extras.elf
// is ever launched with a bare environment.
//
// `title` is a verb stem ("Install"/"Uninstall") shared by both callers
// below; every on-screen string is built from it by plain concatenation -
// "Installing...", "Installed", "Install failed".
//
// The fgets() loop below blocks on the child's stdout with no watchdog of
// its own; its boundedness is entirely the script's own responsibility per
// its contract comment - every network command it runs must carry a
// timeout, or a stalled/half-open connection hangs this whole UI (no
// redraw, no power button) for as long as the connection stays open.
// uninstall.sh's contract requires no network access at all, so in practice
// this only bites install.sh.
static int run_entry_script(AddonEntry* e, const char* script_name, const char* title) {
	const char* logs_path = getenv("LOGS_PATH");
	// "<USERDATA_PATH>/logs", resolved into a local buffer via snprintf.
	char logs_path_buf[MAX_PATH];
	if (!logs_path) {
		snprintf(logs_path_buf, sizeof(logs_path_buf), "%s/logs", USERDATA_PATH);
		logs_path = logs_path_buf;
	}

	char state_dir[MAX_PATH];
	xtras_state_dir(state_dir, sizeof(state_dir));

	// Escape the catalog id before it goes into the single-quoted CATALOG_DIR
	// and sh-path arguments below (worst case each quote expands to 4 chars).
	char id_esc[sizeof(e->id) * 4];
	snprintf(id_esc, sizeof(id_esc), "%s", e->id);
	escapeSingleQuotes(id_esc, sizeof(id_esc));

	// EXTRAS_DATA_DIR is the per-entry payload root for native standalone games
	// (e.g. gen1recomp's LOVE engine + saves live in .data/<id>/). Named .data,
	// not .ports: native entries own their whole runtime and don't touch
	// PortMaster. A PortMaster-dependent extra is expected to install into the
	// normal Roms/Ports (PORTS) tree from its own install.sh (as a TOOL entry
	// may install outside Tools/), so "Xtra Games (EXTRAS)" stays native-only.
	char cmd[MAX_PATH * 4];
	snprintf(cmd, sizeof(cmd),
			 "PLATFORM='%s' SDCARD_PATH='%s' LOGS_PATH='%s' "
			 "EXTRAS_ROMS_DIR='%s/Roms/" EXTRAS_ROMS_DIRNAME "' "
			 "EXTRAS_DATA_DIR='%s/Roms/" EXTRAS_ROMS_DIRNAME "/.data' "
			 "XTRAS_STATE_DIR='%s' "
			 "CATALOG_DIR='%s/catalog/%s' "
			 "sh '%s/catalog/%s/%s' 2>&1",
			 PLATFORM, SDCARD_PATH, logs_path,
			 SDCARD_PATH, SDCARD_PATH, state_dir, pak_dir, id_esc, pak_dir, id_esc, script_name);

	FILE* p = popen(cmd, "r");
	if (!p)
		return -1;

	char progress_title[32];
	snprintf(progress_title, sizeof(progress_title), "%sing...", title);

	// status/detail/progress: fed by xtras_parse_hint(), this is the exact
	// state UI_renderDownloadProgress needs each frame. status starts as
	// progress_title so the bar reads something sane for the brief instant
	// before the script's first @NN hint line arrives.
	char status[64];
	snprintf(status, sizeof(status), "%s", progress_title);
	char detail[TAIL_LINE_MAX] = "";
	int progress = 0;

	char error_line[TAIL_LINE_MAX] = "";
	char buf[512];
	while (fgets(buf, sizeof(buf), p)) {
		char* nl = strchr(buf, '\n');
		if (nl)
			*nl = '\0';
		// The child's stdout is only this popen() pipe (consumed line-by-line
		// below, never touches a file) - the pak's launch.sh redirects
		// extras.elf's own stderr into $LOGS_PATH/Xtras.txt, so mirroring
		// every line there is what actually gives the full run a persistent
		// record on disk, not just the on-screen tail. The RAW line (hint
		// prefix included, if any) is tee'd unchanged - the on-disk log
		// keeps full fidelity even though the on-screen UI below strips it.
		fprintf(stderr, "%s\n", buf);
		if (!buf[0])
			continue;

		int pct;
		const char *status_text, *stripped;
		const char* display; // hint-stripped text, for error_line below
		if (xtras_parse_hint(buf, &pct, &status_text, &stripped)) {
			progress = pct;
			snprintf(status, sizeof(status), "%s", status_text);
			display = status_text;
		} else if (stripped) {
			// Malformed but digit-leading "@..." syntax: never show the raw
			// hint token - route whatever's left after stripping it (often
			// nothing) to the detail line like ordinary output, or drop the
			// line entirely if nothing's left.
			if (!stripped[0])
				continue;
			snprintf(detail, sizeof(detail), "%s", stripped);
			display = stripped;
		} else {
			snprintf(detail, sizeof(detail), "%s", buf);
			display = buf;
		}

		// The LAST "ERROR: " line wins if the script ever prints more than
		// one (see TAIL_LINE_MAX's comment).
		if (!strncmp(display, ERROR_LINE_PREFIX, sizeof(ERROR_LINE_PREFIX) - 1))
			snprintf(error_line, sizeof(error_line), "%s", display);
		// Non-interactive: B is disabled while the script runs (nothing reads
		// PAD state here), but PAD_poll() still runs every rendered frame so
		// the input core doesn't go stale across a long popen read - same as
		// every other blocking flow in this tree.
		PAD_poll();
		draw_progress_screen(e->name, status, detail, progress);
	}
	int wstatus = pclose(p);
	int code = (wstatus >= 0 && WIFEXITED(wstatus)) ? WEXITSTATUS(wstatus) : -1;
#ifdef NX_DESKTOP
	// desktop_shell skipped the script (logged; only curl/wget run there) and its
	// empty pipe exits 0: show that as a failure, not "Installed"
	code = 1;
	snprintf(error_line, sizeof(error_line), "ERROR: catalog scripts don't run on the desktop");
#endif

	if (code == 0) {
		char ok_title[24];
		snprintf(ok_title, sizeof(ok_title), "%sed", title); // "Installed"/"Uninstalled"
		char subtitle[128];
		if (!strcmp(title, "Install") && e->done_msg[0])
			// Entry-provided override (meta.txt done_msg) for payloads that
			// don't land in the category's default folder - see the struct
			// field's own comment.
			snprintf(subtitle, sizeof(subtitle), "%s", e->done_msg);
		else if (!strcmp(title, "Install"))
			// GAME entries land in EXTRAS_ROMS_DIRNAME ("Xtra Games (EXTRAS)",
			// shown to the user without the "(EXTRAS)" tag suffix - see that
			// macro's own comment); TOOL entries land in Tools/ instead
			// (extras.c's header comment). Both are the friendly,
			// user-facing folder name, not a literal path.
			snprintf(subtitle, sizeof(subtitle), "Find it in %s.",
					 !strcmp(e->category, "TOOL") ? "Tools" : "Xtra Games");
		else
			snprintf(subtitle, sizeof(subtitle), "%s",
					 e->uninstall_msg[0] ? e->uninstall_msg : "Saves and ROMs kept.");
		show_result(ok_title, subtitle, NULL);
	} else {
		char fail_title[24];
		snprintf(fail_title, sizeof(fail_title), "%s failed", title); // "Install failed"/"Uninstall failed"
		char log_detail[128];
#ifdef NX_DESKTOP
		// the app runs the tool with stderr into its log pane: no Xtras.txt
		snprintf(log_detail, sizeof(log_detail), "Full log: the app's log pane");
#else
		snprintf(log_detail, sizeof(log_detail), "Full log: %s/Xtras.txt", logs_path);
#endif
		const char* reason;
		if (error_line[0])
			reason = error_line;
		else if (!strcmp(title, "Install"))
			reason = "The installer stopped unexpectedly.";
		else
			reason = "The uninstaller stopped unexpectedly.";
		show_result(fail_title, reason, log_detail);
	}
	return code;
}

int run_install(AddonEntry* e) {
	return run_entry_script(e, "install.sh", "Install");
}

// Uninstall fallback for an entry that ships no uninstall.sh (catalog
// contract: "removes only the launcher + marker (safest possible)").
// Never touches anything under EXTRAS_DATA_DIR/<id>/ beyond the marker
// itself, so any user data such an entry might have written there is left
// completely alone. The installed launcher name(s) are derived from
// install.sh's own convention rather than hardcoded here: install.sh cp's
// each file under catalog/<id>/files/ into EXTRAS_ROMS_DIR under the SAME
// basename (see gen1recomp/install.sh's launcher copy), so listing that
// directory recovers exactly what got registered without this app needing
// its own separate record of it. Best-effort/idempotent like uninstall.sh
// itself: remove() on an already-missing path is silently ignored, and this
// always reports success (nothing here can meaningfully fail in a way the
// user needs to know about).
static int uninstall_generic(AddonEntry* e) {
	char files_dir[MAX_PATH];
	snprintf(files_dir, sizeof(files_dir), "%s/catalog/%s/files", pak_dir, e->id);
	DIR* d = opendir(files_dir);
	if (d) {
		struct dirent* de;
		while ((de = readdir(d))) {
			if (de->d_name[0] == '.')
				continue;
			char launcher[MAX_PATH];
			snprintf(launcher, sizeof(launcher), "%s/Roms/" EXTRAS_ROMS_DIRNAME "/%s",
					 SDCARD_PATH, de->d_name);
			remove(launcher);
		}
		closedir(d);
	}

	char marker[MAX_PATH];
	snprintf(marker, sizeof(marker),
			 "%s/Roms/" EXTRAS_ROMS_DIRNAME "/.data/%s/.nx_addon_version",
			 SDCARD_PATH, e->id);
	remove(marker);

	// The update-tracking installed-version record (the legacy marker above
	// is its pre-migration location; both must go or the entry reads as
	// still installed).
	char state_dir[MAX_PATH];
	xtras_state_dir(state_dir, sizeof(state_dir));
	snprintf(marker, sizeof(marker), "%s/%s.version", state_dir, e->id);
	remove(marker);

	UI_showMessage(screen, "Saves and ROMs kept.", EXTRAS_MESSAGE_MS);
	return 0;
}

// X on the detail screen: run the entry's own uninstall.sh if it
// ships one (streamed the same way install.sh is), else fall back to the
// generic launcher+marker removal above.
int run_uninstall(AddonEntry* e) {
	char script[MAX_PATH];
	snprintf(script, sizeof(script), "%s/catalog/%s/uninstall.sh", pak_dir, e->id);
	if (access(script, F_OK) == 0)
		return run_entry_script(e, "uninstall.sh", "Uninstall");
	return uninstall_generic(e);
}
