// Host test for ipc_unix.{c,h} (stale-safe listen, live refusal, connect/send/recv timeouts).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "../ipc_unix.h"

#define SOCK_DIR "/tmp/nx_fx_ipc_unix"
#define SOCK_PATH SOCK_DIR "/test.sock"

int main(void) {
	assert(system("rm -rf " SOCK_DIR " && mkdir -p " SOCK_DIR) == 0);

	// Create a stale dead socket file first to verify stale recovery.
	int dead = socket(AF_UNIX, SOCK_STREAM, 0);
	assert(dead >= 0);
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strcpy(addr.sun_path, SOCK_PATH);
	assert(bind(dead, (struct sockaddr*)&addr, sizeof(addr)) == 0);
	close(dead);

	// Stale socket is unlinked and replaced cleanly
	int srv = IpcUnix_listenStaleSafe(SOCK_PATH, 4);
	assert(srv >= 0);

	// Second listener while first is alive must refuse without stealing the socket
	assert(IpcUnix_listenStaleSafe(SOCK_PATH, 4) < 0);
	// Drain the liveness probe connection queued on srv
	int probed = IpcUnix_accept(srv, true);
	if (probed >= 0)
		close(probed);

	// Connect, accept, and round-trip payload
	int cli = IpcUnix_connectTimeout(SOCK_PATH, 500);
	assert(cli >= 0);
	int acc = IpcUnix_accept(srv, true);
	assert(acc >= 0);

	const char msg[] = "ping-ipc-unix";
	char buf[32] = {0};
	assert(IpcUnix_sendAllTimeout(cli, msg, sizeof(msg), 500));
	assert(IpcUnix_recvAllTimeout(acc, buf, sizeof(msg), 500));
	assert(strcmp(buf, msg) == 0);

	// Timeout when peer sends nothing
	assert(!IpcUnix_recvAllTimeout(cli, buf, 4, 30));

	close(acc);
	close(cli);
	close(srv);
	assert(system("rm -rf " SOCK_DIR) == 0);
	printf("test_ipc_unix: OK\n");
	return 0;
}
