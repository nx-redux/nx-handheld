// Host test for Gambatte's network link (see run_tests.sh). Each case runs in its own process, so that one that is
// killed by a signal or hangs fails alone.
#include "net_serial.h"
#include "gambatte_log.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

void gambatte_log(enum retro_log_level, const char*, ...) {
}

static int failures;

static void expectEq(const char* what, int got, int want) {
	if (got != want) {
		printf("  %s: got 0x%02x, want 0x%02x\n", what, got, want);
		failures++;
	}
}

static void sleepMs(int ms) {
	usleep(ms * 1000);
}

static struct sockaddr_in loopback(int port) {
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = inet_addr("127.0.0.1");
	return a;
}

static int freePort() {
	int s = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in a = loopback(0);
	socklen_t len = sizeof(a);
	if (bind(s, (struct sockaddr*)&a, sizeof(a)) < 0 || getsockname(s, (struct sockaddr*)&a, &len) < 0) {
		perror("freePort");
		_exit(1);
	}
	close(s);
	return ntohs(a.sin_port);
}

// A bare socket as the partner. Reads give up after 3 s.
static int prepare(int s) {
	struct timeval tv = {3, 0};
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	return s;
}

static int dial(int port) {
	struct sockaddr_in a = loopback(port);
	for (int i = 0; i < 200; i++) {
		int s = socket(AF_INET, SOCK_STREAM, 0);
		if (connect(s, (struct sockaddr*)&a, sizeof(a)) == 0) {
			return prepare(s);
		}
		close(s);
		sleepMs(10);
	}
	perror("dial");
	_exit(1);
}

static int acceptFrom(int port, NetSerial& joiner) {
	int l = socket(AF_INET, SOCK_STREAM, 0);
	int on = 1;
	setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	struct sockaddr_in a = loopback(port);
	if (bind(l, (struct sockaddr*)&a, sizeof(a)) < 0 || listen(l, 1) < 0) {
		perror("acceptFrom");
		_exit(1);
	}
	joiner.start(false, port, "127.0.0.1");
	int s = accept(l, NULL, NULL);
	close(l);
	sleepMs(50);
	return prepare(s);
}

static void put(int s, int data, int mark) {
	unsigned char b[2] = {(unsigned char)data, (unsigned char)mark};
	if (write(s, b, 2) != 2) {
		perror("put");
		failures++;
	}
}

// The data byte of the next message, or -1 at the end of the connection and after 3 s.
static int take(int s) {
	unsigned char b[2];
	return recv(s, b, 2, MSG_WAITALL) == 2 ? b[0] : -1;
}

static int waiting(int s) {
	int n = 0;
	ioctl(s, FIONREAD, &n);
	return n;
}

// A game that listens three times a 16 ms frame and loads base + the number of bytes it got.
struct Listener {
	NetSerial& link;
	int base;
	volatile int count;
	volatile bool stop;
	int got[16];
	pthread_t thread;

	Listener(NetSerial& l, int b)
		: link(l), base(b), count(0), stop(false) {
		pthread_create(&thread, NULL, run, this);
	}
	void end() {
		stop = true;
		pthread_join(thread, NULL);
	}
	static void* run(void* self) {
		Listener& g = *(Listener*)self;
		while (!g.stop) {
			for (int i = 0; i < 3; i++) {
				unsigned char in;
				bool fast;
				if (g.link.check(g.base + g.count, in, fast, 0) && g.count < 16) {
					g.got[g.count] = in;
					g.count++;
				}
			}
			sleepMs(16);
		}
		return NULL;
	}
};

// A bare partner that answers one transfer.
struct Answer {
	int fd, data;
	unsigned char got[2]; // the transfer
	pthread_t thread;

	Answer(int f, int d)
		: fd(f), data(d) {
		pthread_create(&thread, NULL, run, this);
	}
	void end() {
		pthread_join(thread, NULL);
	}
	static void* run(void* self) {
		Answer& a = *(Answer*)self;
		recv(a.fd, a.got, 2, MSG_WAITALL);
		put(a.fd, a.data, 128);
		return NULL;
	}
};

// Sends until the partner answers, for up to 4 s.
static int sendUntilAnswered(NetSerial& link, int data) {
	int r = 0xFF;
	for (int i = 0; i < 200 && r == 0xFF; i++) {
		r = link.send(data, false, 0);
		sleepMs(20);
	}
	return r;
}

// Several transfers in one frame: each gets its own answer, and the game gets each byte.
static void oneAnswerPerLoadedByte() {
	int port = freePort();
	NetSerial host;
	host.start(true, port, "0.0.0.0");
	int s = dial(port);
	Listener game(host, 0x10);
	sleepMs(50);
	for (int i = 0; i < 6; i++) {
		put(s, 0xA0 + i, 0);
		expectEq("answer", take(s), 0x10 + i);
	}
	sleepMs(100);
	game.end();
	expectEq("bytes the game got", game.count, 6);
	for (int i = 0; i < game.count; i++) {
		expectEq("byte", game.got[i], 0xA0 + i);
	}
}

// The first frame applies the options again: the link that is up stays.
static void sameSettingsKeepTheLink() {
	int port = freePort();
	NetSerial host, joiner;
	host.start(true, port, "0.0.0.0");
	joiner.start(false, port, "127.0.0.1");
	Listener game(host, 0x20);
	expectEq("answer", sendUntilAnswered(joiner, 1), 0x20);
	host.start(true, port, "0.0.0.0");
	joiner.start(false, port, "127.0.0.1");
	expectEq("answer after both applied the options again", joiner.send(2, false, 0), 0x21);
	game.end();
}

// The host closed first, so its port is in TIME_WAIT.
static void hostAgainAtOnce() {
	int port = freePort();
	{
		NetSerial host;
		host.start(true, port, "0.0.0.0");
		int s = dial(port);
		sleepMs(50);
		host.stop();
		close(s);
	}
	NetSerial host, joiner;
	host.start(true, port, "0.0.0.0");
	joiner.start(false, port, "127.0.0.1");
	Listener game(host, 0x30);
	expectEq("answer", sendUntilAnswered(joiner, 1), 0x30);
	game.end();
}

// Neither game touches the link until it is up.
static void joinerBeforeHost() {
	int port = freePort();
	NetSerial host, joiner;
	joiner.start(false, port, "127.0.0.1");
	sleepMs(300);
	host.start(true, port, "0.0.0.0");
	sleepMs(1500);
	Listener game(host, 0x40);
	expectEq("answer to the first transfer", joiner.send(1, false, 0), 0x40);
	game.end();
}

// Two transfers unanswered when the partner closes: the second answer goes to a closed connection.
static void partnerLeavesMidTransfer() {
	int port = freePort();
	NetSerial host;
	host.start(true, port, "0.0.0.0");
	int s = dial(port);
	sleepMs(50);
	put(s, 1, 0);
	put(s, 2, 0);
	close(s);
	sleepMs(300);
}

// No answer in time: the link ends, so that a late answer cannot be taken for a later transfer's, and comes back.
static void timeoutMakesANewLink() {
	int port = freePort();
	NetSerial host;
	host.start(true, port, "0.0.0.0");
	int s = dial(port);
	sleepMs(50);
	expectEq("transfer without an answer", host.send(1, false, 0), 0xFF);
	expectEq("the transfer", take(s), 1);
	expectEq("the end of the link", take(s), -1);
	close(s);

	s = dial(port);
	sleepMs(50);
	Listener game(host, 0x50);
	put(s, 9, 0);
	expectEq("a transfer on the new link is answered", take(s), 0x50);
	game.end();
	Answer partner(s, 0x53);
	expectEq("and so is the host's", host.send(3, false, 0), 0x53);
	partner.end();
}

// The host knows its partner's address: another caller is turned away and does not take the place.
static void onlyThePartnerIsLetIn() {
	int port = freePort();
	NetSerial host;
	host.start(true, port, "127.0.0.2");
	int s = dial(port);
	unsigned char b;
	expectEq("a stranger's connection is closed", recv(s, &b, 1, 0) == 0, 1);
	host.stop();

	host.start(true, port, "127.0.0.1");
	s = dial(port);
	put(s, 1, 0);
	expectEq("the partner is answered", take(s), 0xFF);
}

// Both games clock a byte at the same moment, as two that look for each other do. The host's transfer counts: it gets
// what the joiner's game loaded to listen with, and the joiner's transfer is not answered.
static void hostLeadsWhenBothSend() {
	int port = freePort();
	NetSerial host;
	host.start(true, port, "0.0.0.0");
	int s = dial(port);
	sleepMs(50);
	put(s, 0x01, 0); // sent before the joiner saw the host's
	put(s, 0x02, 128);
	expectEq("the host gets the answer", host.send(0x01, false, 0), 0x02);
	expectEq("the host's transfer", take(s), 0x01);
	sleepMs(100);
	expectEq("bytes sent back", waiting(s), 0);
}

static void joinerFollowsWhenBothSend() {
	NetSerial joiner;
	int s = acceptFrom(freePort(), joiner);
	unsigned char in;
	bool fast;
	joiner.check(0x02, in, fast, 0);
	joiner.check(0x01, in, fast, 0); // the byte of its own transfer, just before it starts
	Answer partner(s, 0x51);
	joiner.send(0x7F, false, 0); // the listening ends
	partner.end();
	put(s, 0x01, 0);
	expectEq("the joiner gets the host's byte", joiner.send(0x01, false, 0), 0x01);
	expectEq("the joiner's transfer", take(s), 0x01);
	expectEq("the answer to the host", take(s), 0x02);
}

// The network brought two transfers at once that the partner's game sent a frame apart.
static void keepsThePartnersPace() {
	const unsigned long FRAME = 70224;
	NetSerial joiner;
	int s = acceptFrom(freePort(), joiner);
	unsigned char in;
	bool fast;
	put(s, 0x01, 0);
	put(s, 0x02, 34 << 1 | 1);
	unsigned long now = 10 * FRAME;
	bool taken = false;
	for (int i = 0; i < 100 && !taken; i++) {
		taken = joiner.check(0x11, in, fast, now);
		sleepMs(taken ? 0 : 2);
	}
	expectEq("the first byte is taken", taken, 1);
	expectEq("its answer", take(s), 0x11);
	for (int i = 0; i < 9; i++) {
		now += FRAME / 10;
		expectEq("the second waits", joiner.check(0xFE, in, fast, now), 0);
		sleepMs(10);
	}
	expectEq("no answer yet", waiting(s), 0);
	expectEq("a frame later it is taken", joiner.check(0x22, in, fast, now + FRAME / 10), 1);
	expectEq("the second byte", in, 0x02);
	expectEq("its speed", fast, 1);
	expectEq("its answer", take(s), 0x22);
	// The game drives the clock itself: a frame, then a long time, since the last one.
	Answer first(s, 0);
	joiner.send(0, false, now);
	first.end();
	Answer second(s, 0);
	joiner.send(0, false, now + FRAME);
	second.end();
	expectEq("the gap it sends", second.got[1], 35 << 1);
	Answer third(s, 0);
	joiner.send(0, true, now + 100 * FRAME);
	third.end();
	expectEq("the longest gap", third.got[1], 63 << 1 | 1);
}

static bool runCase(const char* name, void (*f)()) {
	fflush(stdout);
	pid_t pid = fork();
	if (pid == 0) {
		alarm(20);
		f();
		fflush(stdout);
		_exit(failures ? 1 : 0);
	}
	int st = 0;
	waitpid(pid, &st, 0);
	if (WIFSIGNALED(st)) {
		printf("  killed by signal %d\n", WTERMSIG(st));
	}
	bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	return ok;
}

#define CASE(f) ok &= runCase(#f, f)

int main() {
	bool ok = true;
	signal(SIGPIPE, SIG_DFL); // as on the Smart Pro S
	CASE(oneAnswerPerLoadedByte);
	CASE(sameSettingsKeepTheLink);
	CASE(hostAgainAtOnce);
	CASE(joinerBeforeHost);
	CASE(partnerLeavesMidTransfer);
	CASE(timeoutMakesANewLink);
	CASE(onlyThePartnerIsLetIn);
	CASE(hostLeadsWhenBothSend);
	CASE(joinerFollowsWhenBothSend);
	CASE(keepsThePartnersPace);
	return ok ? 0 : 1;
}
