// Host test: a snapshot request that times out while the owner is busy (track
// change, sink reopen) keeps the last snapshot, so the playing screens stay
// open; an owner that closed its socket, or stays silent past the grace
// period, still reads as stopped. Built with MUSIC_CLIENT_BUSY_GRACE_MS=800.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include "music_client.h"

static int failures;
static void check(int condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL: %s\n", message);
		failures++;
	}
}

static int read_request(int fd) {
	MusicFrameHeader header;
	if (recv(fd, &header, sizeof(header), MSG_WAITALL) != (ssize_t)sizeof(header))
		return -1;
	return header.command;
}

static void answer(int fd, int command, const char* title) {
	MusicFrameHeader header = {.magic = MUSIC_SERVICE_MAGIC,
							   .version = MUSIC_SERVICE_PROTOCOL_VERSION,
							   .command = (uint16_t)command,
							   .request_id = 1};
	MusicResponseWire response;
	memset(&response, 0, sizeof(response));
	response.status = MUSIC_STATUS_OK;
	response.snapshot.loaded = 1;
	response.snapshot.source = MUSIC_SOURCE_LOCAL;
	response.snapshot.state = MUSIC_STATE_PLAYING;
	strncpy(response.snapshot.title, title, sizeof(response.snapshot.title) - 1);
	header.payload_length = sizeof(response);
	send(fd, &header, sizeof(header), 0);
	send(fd, &response, sizeof(response), 0);
}

// Each connection models one owner behaviour, in the order the test drives them.
static void run_owner(int listener) {
	signal(SIGPIPE, SIG_IGN);
	// Busy: answers, then stalls 300 ms on the next request.
	int client = accept(listener, NULL, NULL);
	answer(client, read_request(client), "first");
	int command = read_request(client);
	usleep(300000);
	answer(client, command, "late");
	close(client);
	// Gone: answers once, then closes.
	client = accept(listener, NULL, NULL);
	answer(client, read_request(client), "second");
	close(client);
	// Hung: answers once, then never again, while still listening.
	client = accept(listener, NULL, NULL);
	answer(client, read_request(client), "third");
	sleep(3);
	close(client);
	close(listener);
	_exit(0);
}

int main(void) {
	signal(SIGPIPE, SIG_IGN);
	char socket_path[96];
	snprintf(socket_path, sizeof(socket_path), "/tmp/nx_music_client_busy_%ld.sock", (long)getpid());
	setenv(MUSIC_SERVICE_SOCKET_ENV, socket_path, 1);
	unlink(socket_path);
	int listener = socket(AF_UNIX, SOCK_STREAM, 0);
	struct sockaddr_un address = {.sun_family = AF_UNIX};
	strncpy(address.sun_path, socket_path, sizeof(address.sun_path) - 1);
	if (listener < 0 || bind(listener, (struct sockaddr*)&address, sizeof(address)) != 0 || listen(listener, 4) != 0) {
		fprintf(stderr, "FAIL: fake owner cannot listen\n");
		return 1;
	}
	pid_t owner = fork();
	if (owner == 0)
		run_owner(listener);

	check(MusicClient_init(NULL) == 0, "client attaches to the owner");
	check(MusicClient_snapshot()->state == MUSIC_STATE_PLAYING &&
			  strcmp(MusicClient_snapshot()->title, "first") == 0,
		  "first snapshot is playing");

	MusicClient_updateWithin(0);
	check(!MusicClient_isConnected(), "an unanswered snapshot drops the socket");
	check(MusicClient_snapshot()->state == MUSIC_STATE_PLAYING &&
			  strcmp(MusicClient_snapshot()->title, "first") == 0,
		  "a busy owner's last snapshot is kept");

	usleep(600000);
	MusicClient_updateWithin(0);
	check(MusicClient_isConnected() && strcmp(MusicClient_snapshot()->title, "second") == 0,
		  "the client reattaches once the owner answers again");

	usleep(50000);
	MusicClient_updateWithin(0);
	check(!MusicClient_isConnected() && MusicClient_isStopped() && !MusicClient_snapshot()->loaded,
		  "an owner that closed its socket reads as stopped at once");

	usleep(600000);
	MusicClient_updateWithin(0);
	check(MusicClient_isConnected() && strcmp(MusicClient_snapshot()->title, "third") == 0,
		  "the client attaches to the next owner connection");
	MusicClient_updateWithin(0);
	check(MusicClient_snapshot()->state == MUSIC_STATE_PLAYING, "a stall inside the grace period keeps playing");
	for (int i = 0; i < 30; i++) {
		usleep(50000);
		MusicClient_updateWithin(0);
	}
	check(MusicClient_isStopped() && !MusicClient_snapshot()->loaded,
		  "an owner silent past the grace period reads as stopped");

	MusicClient_quit();
	close(listener);
	kill(owner, SIGKILL);
	waitpid(owner, NULL, 0);
	unlink(socket_path);
	if (!failures)
		printf("test_music_client_busy: all passed\n");
	return failures ? 1 : 0;
}
