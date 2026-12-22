// Desktop build: what nextui's and the tools' system()/popen()/execvp() calls are sent to
// (nx_desktop.h redirects them). A command runs for real only when
// desktop_shell_classify() allows it:
//   - ALLOW_FILEOP: file operations (mkdir/rm/cp/mv/touch/ln) on paths under /tmp/; run
//     only without NXDESKTOP_ROOT (headless / tests).
//   - ALLOW_NET: one curl or wget command (the tools' fetches, see desktop_shell.c's
//     audit); run in both modes, always as /usr/bin/curl (wget translated), with every
//     file path argument rewritten through the path mapper into NXDESKTOP_ROOT.
// Everything else (the device's killall, date -s, *.elf, suspend, ...) is logged as
// "[desktop] skipped: <cmd>" on stderr and reported as a success.
#ifndef DESKTOP_SHELL_H
#define DESKTOP_SHELL_H

#include <stdbool.h>
#include <stdio.h>

typedef enum {
	DESKTOP_SHELL_SKIP = 0,
	DESKTOP_SHELL_ALLOW_FILEOP,
	DESKTOP_SHELL_ALLOW_NET,
} DesktopShellClass;

// What cmd is, for the current NXDESKTOP_ROOT (a network command's paths must map into
// it; unset: they must be under /tmp/). No side effects besides reading the
// environment and checking whether a --cacert / --ca-certificate file exists.
DesktopShellClass desktop_shell_classify(const char* cmd);

// classify != SKIP. (ALLOW_FILEOP: every segment of cmd, split on ; && || | &, is an
// allowlisted file operation confined to /tmp/.)
bool desktop_shell_allowed(const char* cmd);

// The /bin/sh command line an allowed network command really runs as, for root (NULL
// or "" = no root: paths stay as they are and must be under /tmp/): /usr/bin/curl with
// PATH pinned and curl's host-file variables unset (SSLKEYLOGFILE, CURL_CA_BUNDLE,
// SSL_CERT_FILE, CURL_HOME; proxies kept), every argument single-quoted, paths mapped. malloc'd; NULL when cmd is
// not an allowed network command (or out of memory).
char* desktop_shell_net_command(const char* cmd, const char* root);

// Allowed: the real system(). Skipped: logs and returns 0.
int desktop_system(const char* cmd);
// Allowed: the real popen(). Skipped: logs and returns popen(":", mode), an empty real
// pipe, so the caller's pclose() works.
FILE* desktop_popen(const char* cmd, const char* mode);
// Artwork Manager's fetchart.sh (launcher.c's forked grandchild) becomes the native
// tools/scraper --fetch, when that binary sits beside nextui. Anything else (the Settings
// updater's 7zzs child, ...) is skipped: logs and _exit(127)s, as a failed exec would.
int desktop_execvp(const char* file, char* const argv[]);
// The other exec family calls (proc_spawn.c's execv of ffmpeg, mediaplayer's ffplay,
// music_client's execl, generic_bt's execl of /bin/sh, ...): never run a device binary.
// Artwork Manager's scraper.elf --worker through execv becomes the native tools/scraper.
// Each other call logs "[desktop] skipped: <argv>" on stderr and _exit(127)s, as a failed
// exec in a forked child would end (every caller execs from a fork child and _exit(127)s
// itself when exec returns). The execl* forms take the args up to the NULL (execle's envp
// after it is ignored).
int desktop_execv(const char* path, char* const argv[]);
int desktop_execve(const char* path, char* const argv[], char* const envp[]);
int desktop_execl(const char* path, const char* arg0, ...);
int desktop_execlp(const char* file, const char* arg0, ...);
int desktop_execle(const char* path, const char* arg0, ...);
// posix_spawn/posix_spawnp: logged as skipped, nothing started; returns EPERM (posix_spawn
// reports failure as an error number, not -1) and leaves *pid untouched.
int desktop_posix_spawn(void* pid, const char* path, const void* file_actions, const void* attrp,
						char* const argv[], char* const envp[]);

#endif
