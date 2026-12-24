#include "ipc_unix.h"
#include "file_util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static int64_t ipc_now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int IpcUnix_setCloexec(int fd) {
	if (fd < 0)
		return -1;
	int fl = fcntl(fd, F_GETFD, 0);
	if (fl < 0)
		return -1;
	return fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
}

int IpcUnix_setNonblock(int fd) {
	if (fd < 0)
		return -1;
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl < 0)
		return -1;
	return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

void IpcUnix_disableSigpipe(int fd) {
#ifdef SO_NOSIGPIPE
	if (fd >= 0) {
		int one = 1;
		(void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	}
#else
	(void)fd;
#endif
}

int IpcUnix_socket(bool nonblock) {
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	(void)IpcUnix_setCloexec(fd);
	IpcUnix_disableSigpipe(fd);
	if (nonblock && IpcUnix_setNonblock(fd) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

int IpcUnix_accept(int listen_fd, bool nonblock) {
	int fd = accept(listen_fd, NULL, NULL);
	if (fd < 0)
		return -1;
	(void)IpcUnix_setCloexec(fd);
	IpcUnix_disableSigpipe(fd);
	if (nonblock && IpcUnix_setNonblock(fd) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static bool fill_sun(struct sockaddr_un* addr, const char* path) {
	if (!path || !path[0] || strlen(path) >= sizeof(addr->sun_path))
		return false;
	memset(addr, 0, sizeof(*addr));
	addr->sun_family = AF_UNIX;
	strcpy(addr->sun_path, path);
	return true;
}

int IpcUnix_connectTimeout(const char* socket_path, int timeout_ms) {
	struct sockaddr_un addr;
	if (!fill_sun(&addr, socket_path))
		return -1;
	int fd = IpcUnix_socket(true);
	if (fd < 0)
		return -1;

	if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) == 0)
		return fd;
	if (errno != EINPROGRESS) {
		close(fd);
		return -1;
	}

	int64_t deadline = ipc_now_ms() + timeout_ms;
	for (;;) {
		int remaining = (int)(deadline - ipc_now_ms());
		if (remaining <= 0) {
			close(fd);
			return -1;
		}
		struct pollfd pfd = {.fd = fd, .events = POLLOUT};
		int ready = poll(&pfd, 1, remaining);
		if (ready < 0 && errno == EINTR)
			continue;
		if (ready <= 0) {
			close(fd);
			return -1;
		}
		int err = 0;
		socklen_t err_len = sizeof(err);
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) != 0 || err != 0) {
			close(fd);
			return -1;
		}
		return fd;
	}
}

int IpcUnix_listenStaleSafe(const char* socket_path, int backlog) {
	struct sockaddr_un addr;
	if (!fill_sun(&addr, socket_path))
		return -1;
	mkdir_parent_mode(socket_path, 0755);

	int fd = IpcUnix_socket(true);
	if (fd < 0)
		return -1;

	if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
		if (errno != EADDRINUSE) {
			close(fd);
			return -1;
		}
		int probe = IpcUnix_connectTimeout(socket_path, 100);
		if (probe >= 0) {
			close(probe);
			close(fd);
			return -1;
		}
		unlink(socket_path);
		if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
			close(fd);
			return -1;
		}
	}

	if (listen(fd, backlog) != 0) {
		close(fd);
		unlink(socket_path);
		return -1;
	}
	return fd;
}

static int wait_fd_until(int fd, short events, int64_t deadline) {
	for (;;) {
		int remaining = (int)(deadline - ipc_now_ms());
		if (remaining <= 0)
			return 0;
		struct pollfd pfd = {.fd = fd, .events = events};
		int ready = poll(&pfd, 1, remaining);
		if (ready < 0 && errno == EINTR)
			continue;
		return ready;
	}
}

bool IpcUnix_sendAllTimeout(int fd, const void* buf, size_t len, int timeout_ms) {
	const unsigned char* p = (const unsigned char*)buf;
	int64_t deadline = ipc_now_ms() + timeout_ms;
	while (len > 0) {
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL | MSG_DONTWAIT);
		if (n > 0) {
			p += (size_t)n;
			len -= (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			if (wait_fd_until(fd, POLLOUT, deadline) > 0)
				continue;
		}
		return false;
	}
	return true;
}

bool IpcUnix_recvAllTimeout(int fd, void* buf, size_t len, int timeout_ms) {
	unsigned char* p = (unsigned char*)buf;
	int64_t deadline = ipc_now_ms() + timeout_ms;
	while (len > 0) {
		ssize_t n = recv(fd, p, len, MSG_DONTWAIT);
		if (n > 0) {
			p += (size_t)n;
			len -= (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			if (wait_fd_until(fd, POLLIN, deadline) > 0)
				continue;
		}
		return false;
	}
	return true;
}
