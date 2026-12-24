#ifndef IPC_UNIX_H
#define IPC_UNIX_H

// Portable (Linux + macOS) Unix-domain stream socket helpers with FD_CLOEXEC,
// SO_NOSIGPIPE/MSG_NOSIGNAL, CLOCK_MONOTONIC timeouts, and leak-free stale
// listener bind. No SDL, no defines.h.

#include <stdbool.h>
#include <stddef.h>

int IpcUnix_setCloexec(int fd);
int IpcUnix_setNonblock(int fd);
void IpcUnix_disableSigpipe(int fd);

// Create AF_UNIX SOCK_STREAM socket with FD_CLOEXEC, SO_NOSIGPIPE (when
// available), and optional O_NONBLOCK. Returns fd >= 0, or -1.
int IpcUnix_socket(bool nonblock);

// accept() on `listen_fd`, applying FD_CLOEXEC, SO_NOSIGPIPE, and optional O_NONBLOCK.
int IpcUnix_accept(int listen_fd, bool nonblock);

// Non-blocking connect to `socket_path` bounded by `timeout_ms`.
// Returns connected non-blocking fd >= 0 (FD_CLOEXEC + SO_NOSIGPIPE), or -1.
int IpcUnix_connectTimeout(const char* socket_path, int timeout_ms);

// Create parent directory if needed, bind `socket_path` (unlinking stale dead
// socket on EADDRINUSE after probing liveness), and listen(backlog).
// Always closes fd (and unlinks socket_path if listen fails after bind) on error.
// Returns non-blocking listening fd >= 0, or -1.
int IpcUnix_listenStaleSafe(const char* socket_path, int backlog);

// Send/recv exact `len` bytes on a non-blocking socket within `timeout_ms`.
bool IpcUnix_sendAllTimeout(int fd, const void* buf, size_t len, int timeout_ms);
bool IpcUnix_recvAllTimeout(int fd, void* buf, size_t len, int timeout_ms);

#endif // IPC_UNIX_H
