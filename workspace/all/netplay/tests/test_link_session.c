// Host-compiled test: link cable sessions. The GBA link runs over loopback, one process for each side, with a stub core;
// the Game Boy link is only what it tells gambatte. Build & run: workspace/all/netplay/tests/run_tests.sh
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../gbalink.h"
#include "../gblink.h"
#include "../siolink.h"
#include "minarch.h"
#include "sio_lockstep.h"

//////////////////////////////////////////////////////////////////////////////
// minarch and the core
//////////////////////////////////////////////////////////////////////////////

static bool in_batch;
static char option_mode[32], option_port[8], option_digits[13];
static int updates; // times the core was made to read its options

char* minarch_getCoreOptionValue(const char* key) {
	return "auto";
}
void minarch_setCoreOptionValue(const char* key, const char* value) {
	assert(in_batch); // one by one, the core could read half of them
	assert(strncmp(key, GBLINK_OPTION_PREFIX, strlen(GBLINK_OPTION_PREFIX)) == 0);
	int digit;
	if (sscanf(key, GBLINK_OPTION_PREFIX "network_server_ip_%d", &digit) == 1) {
		assert(digit >= 1 && digit <= 12 && strlen(value) == 1);
		option_digits[digit - 1] = value[0];
	} else if (strcmp(key, GBLINK_OPTION_PREFIX "mode") == 0)
		snprintf(option_mode, sizeof(option_mode), "%s", value);
	else if (strcmp(key, GBLINK_OPTION_PREFIX "network_port") == 0)
		snprintf(option_port, sizeof(option_port), "%s", value);
}
void minarch_setCoreOptionValueForSession(const char* key, const char* value) {
}
void minarch_beginOptionsBatch(void) {
	in_batch = true;
}
void minarch_endOptionsBatch(void) {
	in_batch = false;
}
void minarch_forceCoreOptionUpdate(void) {
	assert(!in_batch);
	updates++;
}

static int hotspots_stopped;
void stopHotspotAndRestoreWiFiAsync(bool is_host) {
	assert(is_host);
	hotspots_stopped++;
}

// Only a USB Cable session has this second channel.
int siolink_start(void) {
	return -1;
}
int siolink_send(const void* buf, size_t len) {
	return -1;
}
int siolink_drain(void (*deliver)(const void* buf, size_t len, void* ctx), void* ctx) {
	return 0;
}
void siolink_stop(void) {
}

static int started, stopped;
static bool held;
static retro_netpacket_send_t core_send;
static retro_netpacket_poll_receive_t core_poll;

static void core_start(uint16_t id, retro_netpacket_send_t send_fn, retro_netpacket_poll_receive_t poll_fn) {
	started++;
	core_send = send_fn;
	core_poll = poll_fn;
}
static void core_stop(void) {
	stopped++;
}
static void core_receive(const void* buf, size_t len, uint16_t id) {
	SioLsMsg m;
	if (siols_decode(buf, len, &m) == 0 && m.type == SIOLS_HOLD)
		held = m.word != 0;
}
static const struct retro_netpacket_callback core_link = {.start = core_start, .receive = core_receive, .stop = core_stop};

static void core_sendLockstep(uint8_t type, uint32_t word) {
	uint8_t b[SIOLS_MSG_SIZE];
	siols_encode(&(SioLsMsg){.type = type, .word = word}, b);
	core_send(0, b, sizeof(b), RETRO_NETPACKET_BROADCAST);
}

//////////////////////////////////////////////////////////////////////////////
// Helpers
//////////////////////////////////////////////////////////////////////////////

static long now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void frame(void) { // what minarch does with the link once a frame, its menu open or not
	GBALink_update();
	GBALink_pollAndDeliverPackets();
	usleep(2000);
}
#define FRAMES_UNTIL(cond, limit_ms)                      \
	do {                                                  \
		long start_ = now_ms();                           \
		while (!(cond) && now_ms() - start_ < (limit_ms)) \
			frame();                                      \
		assert(cond);                                     \
	} while (0)

static void begin(void) {
	assert(GBALink_checkCoreSupport("gpsp"));
	GBALink_setCoreCallbacks(&core_link);
}
static void host(void) {
	begin();
	assert(GBALink_startHost(NULL, "auto", "127.0.0.1") == 0);
}
static void join(void) {
	begin();
	long start = now_ms();
	while (GBALink_connectToHost("127.0.0.1", GBALINK_DEFAULT_PORT) != GBALINK_CONNECT_OK) {
		assert(now_ms() - start < 5000);
		usleep(20000);
	}
}

static void two_devices(void (*a)(void), void (*b)(void)) {
	void (*side[2])(void) = {a, b};
	for (int i = 0; i < 2; i++) {
		if (fork() == 0) {
			alarm(15); // a side stuck in its wait fails instead of hanging the run
			side[i]();
			_exit(0);
		}
	}
	for (int i = 0; i < 2; i++) {
		int status;
		assert(wait(&status) > 0);
		assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	}
}

//////////////////////////////////////////////////////////////////////////////
// GBA link
//////////////////////////////////////////////////////////////////////////////

// The partner leaves from its open menu while our game waits for it inside retro_run.
static void held_then_left_host(void) {
	host();
	FRAMES_UNTIL(started, 5000);
	core_sendLockstep(SIOLS_START, 0);
	long start = now_ms();
	while (!held && now_ms() - start < 5000)
		core_poll();
	assert(held);
	while (held && now_ms() - start < 5000) // the core's own wait: only its poll runs
		core_poll();
	assert(!held);
	assert(!stopped); // never from inside the core
	frame();
	assert(stopped == 1 && !GBALink_isConnected());
}
static void held_then_left_joiner(void) {
	join();
	core_sendLockstep(SIOLS_START, 0);
	usleep(100000);
	frame(); // the host's packet: the real cable is in use
	GBALink_setPaused(true);
	usleep(300000);
	GBALink_disconnect(); // no resume first, as NX Redux Mobile leaves
}

// The wireless adapter has no hold: that message must never reach it.
static void adapter_left_host(void) {
	host();
	FRAMES_UNTIL(started, 5000);
	held = true; // would be cleared by a release
	long start = now_ms();
	while (now_ms() - start < 500)
		core_poll();
	assert(held && !stopped);
	frame();
	assert(stopped == 1);
}
static void adapter_left_joiner(void) {
	join();
	usleep(100000);
	GBALink_disconnect();
}

// A host that hangs up once, then lets us in.
static void hangs_up_host(void) {
	int l = socket(AF_INET, SOCK_STREAM, 0), on = 1;
	setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(GBALINK_DEFAULT_PORT)};
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	assert(bind(l, (struct sockaddr*)&addr, sizeof(addr)) == 0 && listen(l, 4) == 0);
	close(accept(l, NULL, NULL));
	int c = accept(l, NULL, NULL);
	uint8_t ready[5];
	assert(recv(c, ready, sizeof(ready), MSG_WAITALL) == 5);
	assert(send(c, (uint8_t[]){5, 0, 0, 0, 0}, 5, 0) == 5);
	uint8_t rest;
	while (recv(c, &rest, 1, 0) > 0)
		;
}
static void hangs_up_joiner(void) {
	join();
	for (int i = 0; i < 50; i++)
		frame();
	assert(started == 1 && !stopped && GBALink_isConnected());
	GBALink_disconnect();
}

// The host sits in its menu while the joiner connects, reloads and connects again.
static void menu_open_host(void) {
	host();
	GBALink_setPaused(true); // nobody there yet
	FRAMES_UNTIL(started == 2, 8000);
	FRAMES_UNTIL(stopped == 2, 5000);
}
static void menu_open_joiner(void) {
	for (int i = 0; i < 2; i++) {
		join();
		FRAMES_UNTIL(GBALink_peerPaused(), 2000);
		GBALink_disconnect();
	}
}

//////////////////////////////////////////////////////////////////////////////
// Game Boy link
//////////////////////////////////////////////////////////////////////////////

static void expect_core(const char* mode, const char* digits) {
	assert(!in_batch);
	assert(strcmp(option_mode, mode) == 0);
	assert(strcmp(option_digits, digits) == 0);
}

static void test_gb_options(void) {
	assert(GBLink_startHost(NULL, "192.168.1.100") == 0);
	expect_core("Network Server", "192168001100");
	assert(strcmp(option_port, "56400") == 0 && updates == 1);
	GBLink_stopAllFast();
	expect_core("Not Connected", "000000000000");

	assert(GBLink_startHost(NULL, NULL) == 0); // no address known: anyone may join
	expect_core("Network Server", "000000000000");
	GBLink_stopAllFast();
	assert(GBLink_startHost(NULL, "not an address") == 0);
	expect_core("Network Server", "000000000000");
	GBLink_stopAllFast();

	assert(GBLink_connectToHost("10.0.0.7", GBLINK_DEFAULT_PORT) == 0);
	expect_core("Network Client", "010000000007");
	GBLink_quit();
	assert(!hotspots_stopped);
}

// The hotspot goes at quit, also when sleep ended the link long before.
static void test_gb_hotspot(void) {
	assert(GBLink_startHost("192.168.49.1", "192.168.49.2") == 0);
	GBLink_stopAllFast();
	assert(!hotspots_stopped);
	GBLink_quit();
	assert(hotspots_stopped == 1);
}

int main(void) {
	two_devices(held_then_left_host, held_then_left_joiner);
	two_devices(adapter_left_host, adapter_left_joiner);
	two_devices(hangs_up_host, hangs_up_joiner);
	two_devices(menu_open_host, menu_open_joiner);
	test_gb_options();
	test_gb_hotspot();
	printf("link session tests passed\n");
	return 0;
}
