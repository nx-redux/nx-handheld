// The wizard's control channel (line send, frame-paced waits, connect) and the message screens both roles draw.

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>

#include "api.h"
#include "defines.h"
#include "network_common.h"
#include "ui_buttonhintbar.h"
#include "ui_message.h"
#include "ui_notice.h"
#include "utils.h"
#include "wiz_proto.h"
#include "wizard.h"
#include "wizard_net_internal.h"

#define WIZ_NET_ERROR_TIMEOUT_MS 5000
#define WIZ_NET_NOTICE_MS 1500

// Backstop for a peer that reports readable and then stalls mid-line: every
// read here selects first, so this timeout should never be the one that fires.
const NET_TCPConfig WIZ_NET_TCP_CONFIG = {
	.buffer_size = 65536,
	.recv_timeout_us = WIZ_NET_RECV_TIMEOUT_MS * 1000,
	.enable_keepalive = false};

//////////////////////////////////
// Screens
//////////////////////////////////

// Terminal message. Auto-clears so a user who walked away is not left staring
// at it — every caller either returns -1 (the wizard exits and the game starts)
// or drops back to the host list.
void wiz_net_error(const char* message) {
	UI_noticeModal(wiz_screen, "Netplay", message, (char*[]){"A", "OKAY", NULL}, WIZ_NET_ERROR_TIMEOUT_MS, &app_quit);
}

// Non-terminal flash: the host uses it on its way back to the waiting screen,
// where a silent return would read as nothing having happened. It borrows
// wiz_wait_ms rather than sleeping, so it obeys the same frame pacing as every
// other wait here. An SDL_Delay here would be the longest button-dead window
// in the rendezvous outside the documented pull, with PWR_disablePowerOff held
// for the whole run.
void wiz_net_notice(const char* message) {
	wiz_wait_ms(WIZ_NET_NOTICE_MS, false, message);
}

// Message frame used while a control line is outstanding. cancelable drives the
// hint only; the wait loop owns the button.
static void wiz_net_render_wait_status(const char* message, bool cancelable) {
	GFX_clear(wiz_screen);
	UI_renderCenteredMessage(wiz_screen, message);
	if (cancelable)
		UI_renderButtonHintBar(wiz_screen, (char*[]){"B", "CANCEL", NULL});
	GFX_flip(wiz_screen);
}

//////////////////////////////////
// Control channel
//////////////////////////////////

// MSG_NOSIGNAL is load-bearing: setup_signal_handlers() leaves SIGPIPE at its
// default, so writing to a peer that vanished would kill the wizard outright
// and launch.sh would see a signal, not one of its exit codes.
static int wiz_write_all(int fd, const char* buf, size_t len) {
	size_t sent = 0;

	while (sent < len) {
		ssize_t n = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		sent += (size_t)n;
	}

	return 0;
}

int wiz_send_line(int fd, const char* fmt, ...) {
	char line[WIZ_NET_LINE_MAX];
	va_list ap;

	va_start(ap, fmt);
	int len = vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);

	if (len < 0)
		return -1;
	if (len > (int)sizeof(line) - 2)
		len = (int)sizeof(line) - 2; // truncated; the peer will reject it

	line[len] = '\n';
	line[len + 1] = '\0';
	return wiz_write_all(fd, line, (size_t)len + 1);
}

// The one wait primitive for the control channel. Runs the frame loop so the
// power button, the battery indicator and (when cancelable) B stay live while a
// line is outstanding — a blocking recv would freeze all three for its timeout.
// 0 = line in out, -1 = timeout/close/protocol error, -2 = cancelled.
int wiz_wait_line(WizLineReader* r, char* out, size_t out_size,
				  uint32_t timeout_ms, bool cancelable, const char* status) {
	uint32_t start = SDL_GetTicks();
	bool dirty = true;

	while (1) {
		GFX_startFrame();
		PAD_poll();

		if (cancelable && (PAD_justPressed(BTN_B) || app_quit))
			return -2;

		int rc = wiz_reader_poll(r, out, out_size);
		if (rc == 1)
			return 0;
		if (rc < 0)
			return -1;

		if (SDL_GetTicks() - start >= timeout_ms)
			return -1;

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			wiz_net_render_wait_status(status, cancelable);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
}

// Frame-paced sleep. Same reason as wiz_wait_line: an SDL_Delay here would sit
// on the retry gap with the buttons dead. 0 = waited, -2 = cancelled.
int wiz_wait_ms(uint32_t ms, bool cancelable, const char* status) {
	uint32_t start = SDL_GetTicks();
	bool dirty = true;

	while (SDL_GetTicks() - start < ms) {
		GFX_startFrame();
		PAD_poll();

		if (cancelable && (PAD_justPressed(BTN_B) || app_quit))
			return -2;

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			wiz_net_render_wait_status(status, cancelable);
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	return 0;
}

// Non-blocking connect driven from the frame loop. A blocking connect() cannot
// be bounded portably (SO_SNDTIMEO is not specified to apply to it) and would
// hold the UI for the whole SYN retransmit window, which on a hotspot that has
// just come up is most of the interesting case.
// 0 = connected (*out_fd owned by the caller), -1 = failed, -2 = cancelled.
int wiz_connect(const char* ip, uint16_t port, uint32_t timeout_ms,
				const char* status, int* out_fd) {
	struct sockaddr_in addr = {0};
	uint32_t start;
	bool dirty = true;
	int flags;

	*out_fd = -1;

	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFD, FD_CLOEXEC);

	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
		close(fd);
		return -1;
	}

	flags = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, flags | O_NONBLOCK);

	int rc = connect(fd, (struct sockaddr*)&addr, sizeof(addr));
	if (rc < 0 && errno != EINPROGRESS) {
		close(fd);
		return -1;
	}

	start = SDL_GetTicks();
	while (rc != 0) {
		fd_set wfds;
		struct timeval tv = {0, 0};

		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_B) || app_quit) {
			close(fd);
			return -2;
		}

		FD_ZERO(&wfds);
		FD_SET(fd, &wfds);

		int sel = select(fd + 1, NULL, &wfds, NULL, &tv);
		if (sel > 0) {
			// Writable covers both outcomes; SO_ERROR says which.
			int err = 0;
			socklen_t err_len = sizeof(err);
			if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) < 0 || err != 0) {
				close(fd);
				return -1;
			}
			break;
		}
		if (sel < 0 && errno != EINTR) {
			close(fd);
			return -1;
		}
		if (SDL_GetTicks() - start >= timeout_ms) {
			close(fd);
			return -1;
		}

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			wiz_net_render_wait_status(status, true);
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	// Back to blocking for the handshake: reads go through select() first, and
	// WIZ_NET_TCP_CONFIG's SO_RCVTIMEO is what covers the gap between the two.
	fcntl(fd, F_SETFL, flags);
	NET_configureTCPSocket(fd, &WIZ_NET_TCP_CONFIG);

	*out_fd = fd;
	return 0;
}
