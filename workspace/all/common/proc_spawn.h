#ifndef PROC_SPAWN_H
#define PROC_SPAWN_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

// Fork and exec argv[0] (an absolute path; no shell, no PATH search) with
// argv as its arguments. The child's stdout and stderr go to /dev/null, and
// its stdin is `stdin_fd` (closed in the child after the dup) or /dev/null
// when stdin_fd < 0. `new_session` detaches the child with setsid() first.
// Descriptors are otherwise inherited, so mark any the child must not keep
// (a pipe's write end) FD_CLOEXEC. An exec failure exits the child with 127.
// Returns the child's pid, or -1 when fork fails; waiting (and killing) is
// left to the caller.
pid_t spawn_quiet(char* const argv[], int stdin_fd, bool new_session);

// spawn_quiet with stdin on /dev/null, then wait: true when the child exited 0.
bool spawn_quiet_wait(char* const argv[], bool new_session);

// PATH-resolving variants (uses execv when argv[0] contains '/', execvp
// otherwise). Same stdio redirection and setsid semantics as spawn_quiet.
pid_t spawn_quiet_vp(char* const argv[], int stdin_fd, bool new_session);
bool spawn_quiet_vp_wait(char* const argv[], bool new_session);

// Fork, optionally redirect stdin/stdout (pass < 0 to inherit) and stderr
// (to /dev/null when quiet_stderr is true), execv/execvp argv, and wait.
// Returns child's WEXITSTATUS (0..255, 127 on exec failure), or -1 on
// fork/wait/signal failure.
int spawn_vp_status(char* const argv[], int stdin_fd, int stdout_fd, bool quiet_stderr);

// Double-fork fire-and-forget (grandchild reparented to init so parent SIGCHLD
// disposition is untouched). Inherits stdio; uses execv/execvp.
void spawn_async_vp(char* const argv[]);

// Run argv in its own process group with a wall-clock deadline (`timeout_s` > 0).
// Captures stdout into `output` (when non-NULL and output_len > 0; always
// NUL-terminated), sends stderr to /dev/null, and SIGKILLs the process group
// on timeout. Returns exit status (0..255) or -1 on error/timeout.
int proc_run_deadline(char* const argv[], char* output, size_t output_len, int timeout_s);

#endif // PROC_SPAWN_H
