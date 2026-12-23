// The ring of decoded stereo frames between the decode thread and the audio callback.
#include "player_internal.h"
#include "api.h"
#include <stdlib.h>
#include <string.h>

// Circular buffer functions
int circular_buffer_init(CircularBuffer* cb, size_t capacity_frames) {
	cb->buffer = malloc(capacity_frames * sizeof(int16_t) * AUDIO_CHANNELS);
	if (!cb->buffer) {
		LOG_error("Failed to allocate circular buffer (%zu KB)\n",
				  capacity_frames * sizeof(int16_t) * AUDIO_CHANNELS / 1024);
		return -1;
	}
	cb->capacity = capacity_frames;
	cb->write_pos = 0;
	cb->read_pos = 0;
	cb->available = 0;
	pthread_mutex_init(&cb->mutex, NULL);
	return 0;
}

void circular_buffer_free(CircularBuffer* cb) {
	if (cb->buffer) {
		free(cb->buffer);
		cb->buffer = NULL;
	}
	pthread_mutex_destroy(&cb->mutex);
	cb->capacity = 0;
	cb->write_pos = 0;
	cb->read_pos = 0;
	cb->available = 0;
}

void circular_buffer_clear(CircularBuffer* cb) {
	pthread_mutex_lock(&cb->mutex);
	cb->write_pos = 0;
	cb->read_pos = 0;
	cb->available = 0;
	pthread_mutex_unlock(&cb->mutex);
}

size_t circular_buffer_available(CircularBuffer* cb) {
	pthread_mutex_lock(&cb->mutex);
	size_t avail = cb->available;
	pthread_mutex_unlock(&cb->mutex);
	return avail;
}

// Write frames to circular buffer (called by decode thread)
size_t circular_buffer_write(CircularBuffer* cb, int16_t* data, size_t frames) {
	pthread_mutex_lock(&cb->mutex);

	size_t space = cb->capacity - cb->available;
	size_t to_write = (frames < space) ? frames : space;

	if (to_write == 0) {
		pthread_mutex_unlock(&cb->mutex);
		return 0;
	}

	// Write in two parts if wrapping
	size_t first_part = cb->capacity - cb->write_pos;
	if (first_part > to_write)
		first_part = to_write;

	memcpy(&cb->buffer[cb->write_pos * AUDIO_CHANNELS], data,
		   first_part * sizeof(int16_t) * AUDIO_CHANNELS);

	size_t second_part = to_write - first_part;
	if (second_part > 0) {
		memcpy(cb->buffer, &data[first_part * AUDIO_CHANNELS],
			   second_part * sizeof(int16_t) * AUDIO_CHANNELS);
	}

	cb->write_pos = (cb->write_pos + to_write) % cb->capacity;
	cb->available += to_write;

	pthread_mutex_unlock(&cb->mutex);
	return to_write;
}

// Read frames from circular buffer (called by audio callback)
size_t circular_buffer_read(CircularBuffer* cb, int16_t* data, size_t frames) {
	pthread_mutex_lock(&cb->mutex);

	size_t to_read = (frames < cb->available) ? frames : cb->available;

	if (to_read == 0) {
		pthread_mutex_unlock(&cb->mutex);
		return 0;
	}

	// Read in two parts if wrapping
	size_t first_part = cb->capacity - cb->read_pos;
	if (first_part > to_read)
		first_part = to_read;

	memcpy(data, &cb->buffer[cb->read_pos * AUDIO_CHANNELS],
		   first_part * sizeof(int16_t) * AUDIO_CHANNELS);

	size_t second_part = to_read - first_part;
	if (second_part > 0) {
		memcpy(&data[first_part * AUDIO_CHANNELS], cb->buffer,
			   second_part * sizeof(int16_t) * AUDIO_CHANNELS);
	}

	cb->read_pos = (cb->read_pos + to_read) % cb->capacity;
	cb->available -= to_read;

	pthread_mutex_unlock(&cb->mutex);
	return to_read;
}
