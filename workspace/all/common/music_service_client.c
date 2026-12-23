#include "music_service_client.h"
#include "ipc_unix.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char* MusicService_socketPath(void) {
	const char* path = getenv(MUSIC_SERVICE_SOCKET_ENV);
	return path && path[0] ? path : MUSIC_SERVICE_DEFAULT_SOCKET;
}

int MusicService_connect(const char* socket_path, int timeout_ms) {
	if (!socket_path)
		socket_path = MusicService_socketPath();
	return IpcUnix_connectTimeout(socket_path, timeout_ms > 0 ? timeout_ms : 1);
}

void MusicService_disconnect(int fd) {
	if (fd >= 0)
		close(fd);
}

static void terminate_response_strings(MusicResponseWire* response) {
	/* The response direction is not validated on the wire, so guarantee every
	 * string a client reads is NUL terminated regardless of what the owner sent. */
	response->error[sizeof(response->error) - 1] = '\0';
	response->snapshot.artwork_path[sizeof(response->snapshot.artwork_path) - 1] = '\0';
	response->snapshot.current_file[sizeof(response->snapshot.current_file) - 1] = '\0';
	response->snapshot.queue_path[sizeof(response->snapshot.queue_path) - 1] = '\0';
	response->snapshot.title[sizeof(response->snapshot.title) - 1] = '\0';
	response->snapshot.artist[sizeof(response->snapshot.artist) - 1] = '\0';
	response->snapshot.album[sizeof(response->snapshot.album) - 1] = '\0';
	response->snapshot.podcast_feed_url[sizeof(response->snapshot.podcast_feed_url) - 1] = '\0';
	response->snapshot.podcast_episode_guid[sizeof(response->snapshot.podcast_episode_guid) - 1] = '\0';
}

int MusicService_request(int fd, uint16_t command, const void* payload,
						 size_t payload_length, MusicResponseWire* response,
						 int timeout_ms) {
	if (response)
		memset(response, 0, sizeof(*response));
	if (fd < 0 || !response || payload_length > MUSIC_SERVICE_MAX_FRAME - sizeof(MusicFrameHeader))
		return MUSIC_SERVICE_TRANSPORT_ERROR;
	int wait_ms = timeout_ms > 0 ? timeout_ms : 1;
	MusicFrameHeader header = {
		.magic = MUSIC_SERVICE_MAGIC,
		.version = MUSIC_SERVICE_PROTOCOL_VERSION,
		.command = command,
		.request_id = 1,
		.payload_length = (uint32_t)payload_length};
	if (!IpcUnix_sendAllTimeout(fd, &header, sizeof(header), wait_ms) ||
		(payload_length && !IpcUnix_sendAllTimeout(fd, payload, payload_length, wait_ms)))
		return MUSIC_SERVICE_TRANSPORT_ERROR;
	if (!IpcUnix_recvAllTimeout(fd, &header, sizeof(header), wait_ms) ||
		header.magic != MUSIC_SERVICE_MAGIC || header.version != MUSIC_SERVICE_PROTOCOL_VERSION ||
		header.payload_length != sizeof(*response) || header.payload_length > MUSIC_SERVICE_MAX_FRAME - sizeof(MusicFrameHeader) ||
		header.command != command || !IpcUnix_recvAllTimeout(fd, response, sizeof(*response), wait_ms))
		return MUSIC_SERVICE_TRANSPORT_ERROR;
	terminate_response_strings(response);
	return response->status;
}

int MusicService_isPlaying(void) {
	int fd = MusicService_connect(NULL, 20);
	if (fd < 0)
		return 0;
	MusicResponseWire response;
	int status = MusicService_request(fd, MUSIC_CMD_SNAPSHOT, NULL, 0, &response, 100);
	MusicService_disconnect(fd);
	return status == MUSIC_STATUS_OK && response.snapshot.state == MUSIC_STATE_PLAYING;
}
