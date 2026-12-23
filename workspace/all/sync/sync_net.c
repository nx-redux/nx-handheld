// Device Sync's link: the UDP messages, discovery over Wi-Fi or the USB cable,
// and the confirm screen's listener.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "defines.h"
#include "api.h"
#include "utils.h"
#include "usblink_state.h"
#include "network_common.h"
#include "sync_internal.h"

#define SYNC_UDP_PORT 19999
#define BROADCAST_INTERVAL_MS 1000
// The client's wait for READY ends after this long without a word from the
// peer.
#define READY_QUIET_SEC 30

// Network state
char own_ip[64] = {0};
char peer_ip[64] = {0};
static char broadcast_ip[64] = {0};
volatile bool peer_found = false;
volatile bool discovery_running = false;
pthread_t discovery_thread = 0;
bool discovery_thread_active = false;
int udp_sock = -1;

volatile bool peer_cancelled = false;

// The confirm screen's listener.
static volatile bool confirm_running = false;
static pthread_t confirm_thread;
static bool confirm_thread_active = false;

volatile bool peer_sync_roms = false;
volatile bool peer_client_only = false;
volatile bool peer_filters = false;

bool usblink_owned = false;

// The Wi-Fi address to advertise, and its subnet broadcast. NET_getLanInfo
// skips loopback, down and virtual interfaces (a VPN or VM address would send
// the peer's READY/rsync traffic somewhere unreachable); the cable's TUN is
// not a Wi-Fi address either.
static int get_own_ip(void) {
	char ip[16];
	char bcast[16] = {0};
	if (NET_getLanInfo(ip, sizeof(ip), bcast, sizeof(bcast)) != 0 || !bcast[0] || sync_ip_is_cable(ip))
		return -1;
	snprintf(own_ip, sizeof(own_ip), "%s", ip);
	snprintf(broadcast_ip, sizeof(broadcast_ip), "%s", bcast);
	return 0;
}

int create_recv_socket(void) {
	int sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock < 0)
		return -1;

	int yes = 1;
	setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
	setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
	setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif

	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(SYNC_UDP_PORT);
	addr.sin_addr.s_addr = htonl(INADDR_ANY);

	if (bind(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		close(sock);
		return -1;
	}

	return sock;
}

static void send_udp_bytes(int sock, const char* msg, size_t len, const char* dest_ip) {
	struct sockaddr_in dest;
	memset(&dest, 0, sizeof(dest));
	dest.sin_family = AF_INET;
	dest.sin_port = htons(SYNC_UDP_PORT);
	inet_pton(AF_INET, dest_ip, &dest.sin_addr);
	sendto(sock, msg, len, 0, (struct sockaddr*)&dest, sizeof(dest));
}

void send_udp_message(int sock, const char* msg, const char* dest_ip) {
	send_udp_bytes(sock, msg, strlen(msg), dest_ip);
}

// DONE or FAIL to the paired peer, repeated (UDP may drop one).
static void notify_peer_repeat(const char* msg, int times, int gap_ms) {
	int sock = NET_createBroadcastSocket();
	if (sock < 0)
		return;
	for (int i = 0; i < times; i++) {
		send_udp_message(sock, msg, peer_ip);
		usleep(gap_ms * 1000);
	}
	close(sock);
}

void notify_peer(const char* msg) {
	notify_peer_repeat(msg, 5, 200);
}

// The server's FAIL: B and quit join the sync thread that sends it, so a short
// burst keeps the screen responsive. The client is already listening for it.
void notify_peer_fail_fast(void) {
	notify_peer_repeat(FAIL_MSG, 5, 20);
}

static void send_ack(int sock) {
	char ack_buf[128];
	int len = sync_format_payload(ack_buf, sizeof(ack_buf), ACK_MSG, own_ip, sync_roms);
	if (len > 0)
		send_udp_bytes(sock, ack_buf, len, peer_ip);
}

// Discovery answers a HELLO with one ACK and stops listening. If that ACK is
// lost the peer keeps searching, sending HELLO and ignoring READY, so a HELLO
// from the paired peer after discovery gets the ACK again.
void reack_lost_hello(int sock, const char* msg, const struct sockaddr_in* from) {
	if (sock < 0 || !peer_ip[0] || sync_msg_kind(msg) != SYNC_MSG_HELLO)
		return;
	char src_ip[INET_ADDRSTRLEN];
	inet_ntop(AF_INET, &from->sin_addr, src_ip, sizeof(src_ip));
	if (strcmp(src_ip, peer_ip) != 0)
		return;
	send_ack(sock);
}

// The cable link's addresses while usblink reports it up, else false.
static bool cable_link(char* local, size_t local_size, char* peer, size_t peer_size) {
	UsbLinkState st;
	if (usblink_state_read(USBLINK_STATE_PATH, &st) != 0 || strcmp(st.link, "up") != 0)
		return false;
	if (!sync_ip_is_cable(st.local_ip) || !sync_ip_is_cable(st.peer_ip))
		return false;
	snprintf(local, local_size, "%s", st.local_ip);
	snprintf(peer, peer_size, "%s", st.peer_ip);
	return true;
}

// Brought up the way the netplay wizard does. `start` waits up to ~3 s for
// the daemon's first state, so it runs on the discovery thread; stopping joins
// that thread first, so a quick back can't stop the link before it started.
static void cable_link_start(void) {
	usblink_ctl_start();
}

void cable_link_stop(void) {
	if (usblink_owned)
		usblink_ctl_stop();
	usblink_owned = false;
}

// The usblink error to show while waiting for the cable, or NULL.
const char* cable_link_error(void) {
	UsbLinkState st;
	if (usblink_state_read(USBLINK_STATE_PATH, &st) != 0 || strcmp(st.link, "error") != 0)
		return NULL;
	return usblink_state_error_message(&st);
}

bool wifi_ready(void) {
	int is_online = 0;
	PLAT_getNetworkStatus(&is_online);
	return is_online && get_own_ip() == 0;
}

// Discovery runs on the link the user picked. Over the cable it waits for
// usblink to report the link up, then sends HELLO straight to the peer's
// address; on Wi-Fi HELLO is broadcast. Packets from the other link are
// ignored.
static void* discovery_thread_func(void* arg) {
	(void)arg;
	char send_buf[128];
	char recv_buf[256];
	char cable_peer[16] = {0};

	if (via_cable)
		cable_link_start();

	uint32_t last_broadcast = SDL_GetTicks() - BROADCAST_INTERVAL_MS;

	while (discovery_running && !app_quit) {
		uint32_t now = SDL_GetTicks();
		if (now - last_broadcast >= BROADCAST_INTERVAL_MS) {
			last_broadcast = now;
			char local[16];
			bool cable = via_cable;
			if (cable) {
				if (cable_link(local, sizeof(local), cable_peer, sizeof(cable_peer)))
					snprintf(own_ip, sizeof(own_ip), "%s", local);
				else
					own_ip[0] = cable_peer[0] = '\0';
			} else if (get_own_ip() != 0) {
				own_ip[0] = '\0';
			}

			if (own_ip[0]) {
				// Rebuilt every time: own_ip can change while searching.
				int n = sync_format_payload(send_buf, sizeof(send_buf), HELLO_MSG, own_ip, sync_roms);
				if (n > 0)
					send_udp_bytes(udp_sock, send_buf, n, cable ? cable_peer : broadcast_ip);
			}
		}

		fd_set readfds;
		FD_ZERO(&readfds);
		FD_SET(udp_sock, &readfds);
		struct timeval tv = {0, 200000};

		int ret = select(udp_sock + 1, &readfds, NULL, NULL, &tv);
		if (ret <= 0 || !FD_ISSET(udp_sock, &readfds))
			continue;

		struct sockaddr_in from;
		socklen_t fromlen = sizeof(from);
		ssize_t n = recvfrom(udp_sock, recv_buf, sizeof(recv_buf) - 1, 0,
							 (struct sockaddr*)&from, &fromlen);
		if (n <= 0)
			continue;
		recv_buf[n] = '\0';

		bool hello = strncmp(recv_buf, HELLO_MSG, strlen(HELLO_MSG)) == 0;
		size_t prefix_len = hello ? strlen(HELLO_MSG) : strlen(ACK_MSG);
		if (!hello && strncmp(recv_buf, ACK_MSG, prefix_len) != 0)
			continue;

		SyncPeer sender;
		if (!sync_parse_payload(recv_buf + prefix_len, n - prefix_len, &sender))
			continue;

		// The packet must come from the address it advertises (it ends up in
		// rsync URLs and hosts allow), over the link being discovered on.
		char src_ip[INET_ADDRSTRLEN];
		inet_ntop(AF_INET, &from.sin_addr, src_ip, sizeof(src_ip));
		if (strcmp(sender.ip, src_ip) != 0 || strcmp(sender.ip, own_ip) == 0)
			continue;
		if (!own_ip[0] || (via_cable ? strcmp(sender.ip, cable_peer) != 0 : sync_ip_is_cable(sender.ip)))
			continue;

		if (hello) {
			char ack_buf[128];
			int len = sync_format_payload(ack_buf, sizeof(ack_buf), ACK_MSG, own_ip, sync_roms);
			if (len > 0)
				send_udp_bytes(udp_sock, ack_buf, len, sender.ip);
		}

		if (!peer_found) {
			snprintf(peer_ip, sizeof(peer_ip), "%s", sender.ip);
			peer_sync_roms = sender.roms;
			peer_client_only = sender.client_only;
			peer_filters = sender.filters;
			__sync_synchronize();
			peer_found = true;
			discovery_running = false;
		}
	}

	return NULL;
}

// Undoes start_discovery's sleep / auto-sleep / power-off block; every path
// that ends a discovery or sync calls it.
void allow_power(void) {
	PWR_enableSleep();
	PWR_enableAutosleep();
	PWR_enablePowerOff();
}

void start_discovery(void) {
	sync_roms = roms_toggle;
	peer_found = false;
	peer_sync_roms = false;
	peer_client_only = false;
	peer_filters = false;
	peer_cancelled = false;
	sync_cancel = false;
	peer_ip[0] = '\0';
	discovery_running = true;

	// Prevent sleep and power off during discovery and sync
	PWR_disableSleep();
	PWR_disableAutosleep();
	PWR_disablePowerOff();

	udp_sock = create_recv_socket();
	if (udp_sock < 0) {
		allow_power();
		state = STATE_ERROR;
		return;
	}

	if (pthread_create(&discovery_thread, NULL, discovery_thread_func, NULL) != 0) {
		close(udp_sock);
		udp_sock = -1;
		allow_power();
		state = STATE_ERROR;
		return;
	}
	discovery_thread_active = true;
	state = STATE_WAITING;
}

void stop_discovery(void) {
	discovery_running = false;
	if (discovery_thread_active) {
		pthread_join(discovery_thread, NULL);
		discovery_thread_active = false;
	}
	if (udp_sock >= 0) {
		close(udp_sock);
		udp_sock = -1;
	}
	// Note: sleep is re-enabled later when sync completes/cancels/errors,
	// or immediately if discovery is stopped without syncing (B to exit).
}

static bool from_peer(const struct sockaddr_in* from) {
	char src_ip[INET_ADDRSTRLEN];
	inet_ntop(AF_INET, &from->sin_addr, src_ip, sizeof(src_ip));
	return peer_ip[0] && strcmp(src_ip, peer_ip) == 0;
}

// One datagram from the paired peer into buf within timeout_ms: its kind, or
// -1 when none came. Only the paired peer counts: another device on the LAN
// syncing at the same time must not steer this session.
int recv_peer_msg(int sock, char* buf, size_t size, int timeout_ms, struct sockaddr_in* from) {
	fd_set readfds;
	FD_ZERO(&readfds);
	FD_SET(sock, &readfds);
	struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
	if (select(sock + 1, &readfds, NULL, NULL, &tv) <= 0)
		return -1;
	socklen_t fromlen = sizeof(*from);
	ssize_t n = recvfrom(sock, buf, size - 1, 0, (struct sockaddr*)from, &fromlen);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	if (!from_peer(from))
		return -1;
	return sync_msg_kind(buf);
}

// The client's wait for READY. The peer's user may still be on the confirm
// screen: a new peer resends its ACK meanwhile and one still searching resends
// HELLO, so the wait only gives up after READY_QUIET_SEC without a word from
// the peer. 0 = READY, 1 = the peer cancelled, -1 = timeout or cancelled here.
int wait_for_ready(void) {
	int sock = create_recv_socket();
	if (sock < 0)
		return -1;

	char buf[256];
	time_t heard = time(NULL);
	int ret = -1;
	while (!sync_cancel && !app_quit && time(NULL) - heard <= READY_QUIET_SEC) {
		struct sockaddr_in from;
		int kind = recv_peer_msg(sock, buf, sizeof(buf), 1000, &from);
		if (kind < 0)
			continue;
		heard = time(NULL);
		if (kind == SYNC_MSG_READY) {
			ret = 0;
			break;
		}
		if (kind == SYNC_MSG_FAIL) {
			ret = 1;
			break;
		}
		reack_lost_hello(sock, buf, &from);
	}

	close(sock);
	return ret;
}

// While the confirm screen shows: the ACK every second keeps a waiting peer
// client from timing out and pairs a peer whose first ACK was lost (old
// firmware ignores an ACK outside discovery). A FAIL from the peer means its
// user said no.
static void* confirm_thread_func(void* arg) {
	(void)arg;
	int sock = create_recv_socket();
	uint32_t last_ack = SDL_GetTicks() - BROADCAST_INTERVAL_MS;
	char buf[256];
	while (confirm_running && !app_quit) {
		if (sock < 0) {
			usleep(200000);
			continue;
		}
		uint32_t now = SDL_GetTicks();
		if (now - last_ack >= BROADCAST_INTERVAL_MS) {
			send_ack(sock);
			last_ack = now;
		}
		struct sockaddr_in from;
		int kind = recv_peer_msg(sock, buf, sizeof(buf), 200, &from);
		if (kind == SYNC_MSG_FAIL)
			peer_cancelled = true;
		else if (kind == SYNC_MSG_HELLO)
			send_ack(sock);
	}
	if (sock >= 0)
		close(sock);
	return NULL;
}

void start_confirm(void) {
	peer_cancelled = false;
	confirm_running = true;
	confirm_thread_active = pthread_create(&confirm_thread, NULL, confirm_thread_func, NULL) == 0;
	state = STATE_CONFIRM;
}

// Joined before the sync thread binds the port: two sockets sharing it with
// SO_REUSEPORT would split the peer's messages between them.
void stop_confirm(void) {
	confirm_running = false;
	if (confirm_thread_active) {
		pthread_join(confirm_thread, NULL);
		confirm_thread_active = false;
	}
}
