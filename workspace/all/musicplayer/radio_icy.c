// Direct Shoutcast/Icecast streams: the HTTP(S) connection, response headers, ICY
// metadata and the thread loop that decodes them. Playback owner (musicplayerd) only.
#define _GNU_SOURCE // For strcasestr
#include "radio_internal.h"
#include "album_art.h"
#include "http_location.h"
#include "tag_meta.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h> // strcasecmp
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// Initialize SSL/TLS (a failed HTTPS connect still falls back to plain HTTP
// in direct_connect)
static int ssl_init(const char* host) {
	if (radio_net_tls_setup(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
							&radio.ctr_drbg, "radio_client", host) != 0) {
		radio_net_tls_free(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
						   &radio.ctr_drbg, false);
		return -1;
	}
	radio.ssl_initialized = true;
	return 0;
}

// Cleanup SSL
void ssl_cleanup(void) {
	if (radio.ssl_initialized) {
		radio_net_tls_free(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
						   &radio.ctr_drbg, true);
		radio.ssl_initialized = false;
	}
}

// Send wrapper (works with both HTTP and HTTPS)
static int radio_send(const void* buf, size_t len) {
	if (radio.use_ssl) {
		return mbedtls_ssl_write(&radio.ssl, buf, len);
	} else {
		return send(radio.socket_fd, buf, len, 0);
	}
}

// Receive wrapper (works with both HTTP and HTTPS)
static int radio_recv(void* buf, size_t len) {
	if (radio.use_ssl) {
		return mbedtls_ssl_read(&radio.ssl, buf, len);
	} else {
		return recv(radio.socket_fd, buf, len, 0);
	}
}

// Connect to stream server (supports HTTP and HTTPS)
static int connect_stream(const char* url) {
	char host[256], path[512];
	int port;
	bool is_https;
	int ret;

	if (radio_net_parse_url(url, host, 256, &port, path, 512, &is_https) != 0) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Invalid URL");
		return -1;
	}

	radio.use_ssl = is_https;

	if (is_https) {
		// Initialize SSL
		if (ssl_init(host) != 0) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL init failed");
			return -1;
		}

		// Bounded connect instead of mbedtls_net_connect, which has no
		// timeout; the fd is handed to mbedTLS
		radio.ssl_net.fd = radio_net_connect(host, port, 10);
		if (radio.ssl_net.fd < 0) {
			LOG_error("radio TCP connect failed/timed out host=%s\n", host);
			ssl_cleanup();
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Connection failed");
			return -1;
		}

		// Set socket for SSL
		mbedtls_ssl_set_bio(&radio.ssl, &radio.ssl_net,
							mbedtls_net_send, mbedtls_net_recv, NULL);

		// SSL handshake. The fd carries SO_RCVTIMEO, so a stalled peer fails
		// it with a receive error after ~10s; WANT_READ/WANT_WRITE only follow
		// a signal, and the deadline caps how long those retries go on.
		time_t handshake_deadline = time(NULL) + 15;
		while ((ret = mbedtls_ssl_handshake(&radio.ssl)) != 0) {
			// TLS 1.3: session ticket received means handshake is complete
			if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
				break;
			}
			if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
				LOG_error("mbedtls_ssl_handshake failed: -0x%04X host=%s\n", -ret, host);
				ssl_cleanup();
				snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL handshake failed (host=%s)", host);
				return -1;
			}
			if (time(NULL) >= handshake_deadline || radio.should_stop) {
				LOG_error("SSL handshake timeout host=%s\n", host);
				ssl_cleanup();
				snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL handshake timeout");
				return -1;
			}
			usleep(50000); // 50ms between retries
		}


		// Store socket fd for select() compatibility
		radio.socket_fd = radio.ssl_net.fd;
	} else {
		radio.socket_fd = radio_net_connect(host, port, 10);
		if (radio.socket_fd < 0) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Connection failed");
			return -1;
		}
	}

	// Send HTTP request with ICY headers
	char request[1024];
	snprintf(request, sizeof(request),
			 "GET %s HTTP/1.0\r\n"
			 "Host: %s\r\n"
			 "User-Agent: MusicPlayer/1.0\r\n"
			 "Accept: */*\r\n"
			 "Icy-MetaData: 1\r\n"
			 "Connection: close\r\n"
			 "\r\n",
			 path, host);

	if (radio_send(request, strlen(request)) < 0) {
		if (radio.use_ssl) {
			ssl_cleanup();
		} else {
			radio_net_close(radio.socket_fd);
		}
		radio.socket_fd = -1;
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Send failed");
		return -1;
	}

	return 0;
}

// Parse HTTP response headers
// Returns: 0 = success, 1 = redirect (check redirect_url), -1 = error
static int parse_headers(void) {
	// 8KB to match radio_net's header buffer — some stations send header blocks
	// larger than 4KB, and a too-small buffer exits before "\r\n\r\n", parsing
	// partial headers and then feeding the rest of the header bytes into the
	// audio decoder (startup garbage / misdetected format).
	char header_buf[8192];
	int header_pos = 0;
	char c;

	radio.redirect_url[0] = '\0';

	// Read headers until \r\n\r\n
	while (header_pos < sizeof(header_buf) - 1) {
		if (radio_recv(&c, 1) != 1) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Header read failed");
			return -1;
		}
		header_buf[header_pos++] = c;

		// Check for end of headers
		if (header_pos >= 4 &&
			header_buf[header_pos - 4] == '\r' && header_buf[header_pos - 3] == '\n' &&
			header_buf[header_pos - 2] == '\r' && header_buf[header_pos - 1] == '\n') {
			break;
		}
	}
	header_buf[header_pos] = '\0';


	// Check for HTTP or ICY response
	if (strncmp(header_buf, "HTTP/1.", 7) != 0 && strncmp(header_buf, "ICY", 3) != 0) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Invalid response");
		return -1;
	}

	// Check HTTP status code for redirects
	int http_status = 0;
	if (strncmp(header_buf, "HTTP/1.", 7) == 0) {
		// Parse status code (e.g., "HTTP/1.1 302 Found")
		char* status_start = header_buf + 9; // Skip "HTTP/1.X "
		http_status = atoi(status_start);

		// Check for redirect (301, 302, 303, 307, 308)
		if (http_status >= 300 && http_status < 400) {
			// Find Location header
			char* loc = strcasestr(header_buf, "\nLocation:");
			if (!loc)
				loc = strcasestr(header_buf, "\rlocation:");
			if (loc) {
				loc += 10; // Skip "Location:"
				while (*loc == ' ' || *loc == '\t')
					loc++; // Skip whitespace

				// Copy until end of line
				char* end = loc;
				while (*end && *end != '\r' && *end != '\n')
					end++;

				int len = end - loc;
				if (len > 0 && len < RADIO_MAX_URL) {
					strncpy(radio.redirect_url, loc, len);
					radio.redirect_url[len] = '\0';
					return 1; // Indicate redirect
				}
			}
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Redirect without Location");
			return -1;
		}

		// Check for error status
		if (http_status >= 400) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "HTTP error %d", http_status);
			return -1;
		}
	}

	// Parse ICY headers
	radio.icy_metaint = 0;
	pthread_mutex_lock(&meta_mutex);
	radio.metadata.bitrate = 0;
	radio.metadata.station_name[0] = '\0';
	radio.metadata.content_type[0] = '\0';

	char* line = strtok(header_buf, "\r\n");
	while (line) {
		if (strncasecmp(line, "icy-metaint:", 12) == 0) {
			radio.icy_metaint = atoi(line + 12);
		} else if (strncasecmp(line, "icy-br:", 7) == 0) {
			radio.metadata.bitrate = atoi(line + 7);
		} else if (strncasecmp(line, "icy-name:", 9) == 0) {
			// Trim leading space
			const char* name = line + 9;
			while (*name == ' ')
				name++;
			TagMeta_streamText(name, strlen(name), radio.metadata.station_name,
							   sizeof(radio.metadata.station_name));
		} else if (strncasecmp(line, "content-type:", 13) == 0) {
			strncpy(radio.metadata.content_type, line + 13, sizeof(radio.metadata.content_type) - 1);
		}
		line = strtok(NULL, "\r\n");
	}
	pthread_mutex_unlock(&meta_mutex);

	radio.bytes_until_meta = radio.icy_metaint;
	radio.icy_meta_len = 0;
	radio.icy_meta_got = 0;

	// Detect audio format from content type
	radio.audio_format = RADIO_FORMAT_MP3; // Default to MP3
	const char* ct = radio.metadata.content_type;
	if (ct[0]) {
		// Skip leading whitespace
		while (*ct == ' ')
			ct++;

		if (strcasestr(ct, "aac") != NULL ||
			strcasestr(ct, "mp4") != NULL ||
			strcasestr(ct, "m4a") != NULL) {
			radio.audio_format = RADIO_FORMAT_AAC;
		} else if (strcasestr(ct, "mpeg") != NULL ||
				   strcasestr(ct, "mp3") != NULL) {
			radio.audio_format = RADIO_FORMAT_MP3;
		} else if (strcasestr(ct, "ogg") != NULL || strcasestr(ct, "opus") != NULL ||
				   strcasestr(ct, "flac") != NULL) {
			// only MP3 and AAC decode; read as MP3 these buffer forever
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Unsupported stream format");
			return -1;
		}
	}

	return 0;
}

// Parse ICY metadata block
static void parse_icy_metadata(const uint8_t* data, int len) {
	// Format: StreamTitle='Artist - Title';StreamUrl='...';
	char meta[4096];
	if (len >= sizeof(meta))
		len = sizeof(meta) - 1;
	memcpy(meta, data, len);
	meta[len] = '\0';

	// Find StreamTitle
	char* title_start = strstr(meta, "StreamTitle='");
	if (!title_start)
		return;
	title_start += 13;
	char* title_end = strchr(title_start, '\'');
	if (!title_end)
		return;
	*title_end = '\0';

	// Parse "Artist - Title" into locals, then publish under the lock so
	// the UI thread never sees a half-written pair
	char new_artist[256] = "";
	char new_title[256];
	TagMeta_streamText(title_start, strlen(title_start), new_title, sizeof(new_title));

	char* separator = strstr(new_title, " - ");
	if (separator) {
		*separator = '\0';
		strncpy(new_artist, new_title, sizeof(new_artist) - 1);
		new_artist[sizeof(new_artist) - 1] = '\0';
		memmove(new_title, separator + 3, strlen(separator + 3) + 1);
	}

	pthread_mutex_lock(&meta_mutex);
	int changed = strcmp(radio.metadata.artist, new_artist) != 0 ||
				  strcmp(radio.metadata.title, new_title) != 0;
	strcpy(radio.metadata.artist, new_artist);
	strcpy(radio.metadata.title, new_title);
	pthread_mutex_unlock(&meta_mutex);

	// Fetch album art if metadata changed
	if (changed)
		album_art_fetch(new_artist, new_title);
}

// Find MP3 sync word in buffer
// Returns offset to sync word, or -1 if not found
static int find_mp3_sync(const uint8_t* buf, int size) {
	for (int i = 0; i < size - 1; i++) {
		// MP3 sync: 0xFF followed by 0xE0-0xFF (11 bits set)
		if (buf[i] == 0xFF && (buf[i + 1] & 0xE0) == 0xE0) {
			return i;
		}
	}
	return -1;
}

// Streaming thread
void* stream_thread_func(void* arg) {
	(void)arg; // Unused
	uint8_t recv_buf[8192];

	while (!radio.should_stop && radio.socket_fd >= 0) {
		bool has_data = false;

		// Verify SSL context is valid before use
		if (radio.use_ssl && !radio.ssl_initialized) {
			radio_state_store(RADIO_STATE_ERROR);
			snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL context invalid");
			break;
		}

		// For SSL, check if there's pending data in the SSL buffer first
		if (radio.use_ssl && radio.ssl_initialized && mbedtls_ssl_get_bytes_avail(&radio.ssl) > 0) {
			has_data = true;
		}

		// If no pending SSL data, use select to wait for socket data
		if (!has_data) {
			fd_set read_fds;
			FD_ZERO(&read_fds);
			FD_SET(radio.socket_fd, &read_fds);

			struct timeval tv = {0, 100000}; // 100ms timeout
			int ret = select(radio.socket_fd + 1, &read_fds, NULL, NULL, &tv);

			if (ret < 0) {
				radio_state_store(RADIO_STATE_ERROR);
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Select error");
				break;
			}

			if (ret == 0)
				continue; // Timeout, check should_stop
			has_data = true;
		}

		// Receive data
		int bytes_read = radio_recv(recv_buf, sizeof(recv_buf));
		if (bytes_read <= 0) {
			// For SSL, check if it's a non-fatal error
			if (radio.use_ssl && (bytes_read == MBEDTLS_ERR_SSL_WANT_READ ||
								  bytes_read == MBEDTLS_ERR_SSL_WANT_WRITE ||
								  bytes_read == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)) {
				continue; // Retry
			}
			// No reconnection: the user retries
			radio_state_store(RADIO_STATE_ERROR);
			if (bytes_read == 0) {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Stream ended - server closed connection");
			} else {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Network error - connection lost");
			}
			break;
		}

		// Process received data
		int i = 0;
		while (i < bytes_read && !radio.should_stop) {
			// Collecting a metadata block (possibly across recv boundaries):
			// take what's here, parse only once the whole block has arrived.
			if (radio.icy_meta_len > 0) {
				int need = radio.icy_meta_len - radio.icy_meta_got;
				int avail = bytes_read - i;
				int take = avail < need ? avail : need;
				memcpy(radio.icy_meta_buf + radio.icy_meta_got, &recv_buf[i], take);
				radio.icy_meta_got += take;
				i += take;
				if (radio.icy_meta_got == radio.icy_meta_len) {
					parse_icy_metadata(radio.icy_meta_buf, radio.icy_meta_len);
					radio.icy_meta_len = 0;
					radio.icy_meta_got = 0;
					radio.bytes_until_meta = radio.icy_metaint;
				}
				continue;
			}

			if (radio.icy_metaint > 0 && radio.bytes_until_meta == 0) {
				// Metadata length byte (block size = byte * 16, max 4080)
				int meta_len = recv_buf[i++] * 16;
				if (meta_len > 4080) {
					LOG_error("ICY metadata too large: %d bytes\n", meta_len);
					meta_len = 0; // Skip invalid metadata
				}
				if (meta_len == 0) {
					// Zero-length block: no metadata change this interval
					radio.bytes_until_meta = radio.icy_metaint;
				} else {
					// Start collecting; the block above finishes it (this recv
					// or a later one), so a straddling block is never dropped.
					radio.icy_meta_len = meta_len;
					radio.icy_meta_got = 0;
				}
			} else {
				// Calculate how many bytes to copy
				int bytes_to_copy = bytes_read - i;
				if (radio.icy_metaint > 0 && bytes_to_copy > radio.bytes_until_meta) {
					bytes_to_copy = radio.bytes_until_meta;
				}

				// Add to stream buffer if space available
				if (radio.stream_buffer_pos + bytes_to_copy <= radio.stream_buffer_size) {
					memcpy(radio.stream_buffer + radio.stream_buffer_pos, &recv_buf[i], bytes_to_copy);
					radio.stream_buffer_pos += bytes_to_copy;
				}

				i += bytes_to_copy;
				if (radio.icy_metaint > 0) {
					radio.bytes_until_meta -= bytes_to_copy;
				}
			}
		}

		// Initialize decoder once we have enough data
		if (radio.stream_buffer_pos >= 16384) {
			if (radio.audio_format == RADIO_FORMAT_AAC && !radio.aac_initialized) {
				// Initialize FDK-AAC decoder (TT_MP4_ADTS for ADTS-framed AAC streams)
				radio.aac_decoder = aacDecoder_Open(TT_MP4_ADTS, 1);
				if (radio.aac_decoder) {
					// decode_buf holds 2048 stereo frames: mix multichannel to stereo
					aacDecoder_SetParam(radio.aac_decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
					radio.aac_initialized = true;
					radio.aac_inbuf_size = 0;
					radio.aac_sample_rate = 0; // Will be set on first frame
					radio_state_store(RADIO_STATE_BUFFERING);
				} else {
					LOG_error("AAC decoder init failed\n");
				}
			} else if (radio.audio_format == RADIO_FORMAT_MP3 && !radio.mp3_initialized) {
				// Initialize low-level MP3 decoder for streaming

				// Find MP3 sync word first
				int sync_offset = find_mp3_sync(radio.stream_buffer, radio.stream_buffer_pos);
				if (sync_offset >= 0) {
					// Skip to sync word
					if (sync_offset > 0) {
						memmove(radio.stream_buffer, radio.stream_buffer + sync_offset,
								radio.stream_buffer_pos - sync_offset);
						radio.stream_buffer_pos -= sync_offset;
					}

					// Initialize low-level decoder
					drmp3dec_init(&radio.mp3_decoder);
					radio.mp3_initialized = true;
					radio.mp3_sample_rate = 0; // Will be set on first frame
					radio_state_store(RADIO_STATE_BUFFERING);
				} else {
					LOG_error("No MP3 sync found in buffer\n");
				}
			}
		}

		// Decode audio based on format
		if (radio.audio_format == RADIO_FORMAT_AAC && radio.aac_initialized && radio.stream_buffer_pos >= 4096) {
			// AAC decoding
			// Copy data to AAC input buffer
			int copy_size = radio.stream_buffer_pos;
			if (radio.aac_inbuf_size + copy_size > sizeof(radio.aac_inbuf)) {
				copy_size = sizeof(radio.aac_inbuf) - radio.aac_inbuf_size;
			}
			if (copy_size > 0) {
				memcpy(radio.aac_inbuf + radio.aac_inbuf_size, radio.stream_buffer, copy_size);
				radio.aac_inbuf_size += copy_size;
				// Shift stream buffer
				memmove(radio.stream_buffer, radio.stream_buffer + copy_size, radio.stream_buffer_pos - copy_size);
				radio.stream_buffer_pos -= copy_size;
			}

			// Decode AAC frames using FDK-AAC (handles ADTS sync internally)
			while (radio.aac_inbuf_size >= 768) {
				// Feed data to FDK-AAC
				UCHAR* inBuffer[] = {radio.aac_inbuf};
				UINT inBufferLength[] = {(UINT)radio.aac_inbuf_size};
				UINT bytesValid[] = {(UINT)radio.aac_inbuf_size};

				aacDecoder_Fill(radio.aac_decoder, inBuffer, inBufferLength, bytesValid);

				// Decode one frame
				INT_PCM decode_buf[2048 * 2]; // HE-AAC can output 2048 frames stereo
				AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(radio.aac_decoder, decode_buf, sizeof(decode_buf) / sizeof(INT_PCM), 0);

				// Consume the data that FDK-AAC processed
				int consumed = radio.aac_inbuf_size - bytesValid[0];
				if (consumed > 0) {
					memmove(radio.aac_inbuf, radio.aac_inbuf + consumed, bytesValid[0]);
					radio.aac_inbuf_size = bytesValid[0];
				}

				if (IS_OUTPUT_VALID(err)) {
					CStreamInfo* info = aacDecoder_GetStreamInfo(radio.aac_decoder);

					// Update sample rate/channels on first successful decode
					if (info && radio.aac_sample_rate == 0 && info->sampleRate > 0) {
						radio.aac_sample_rate = info->sampleRate;
						// Open device at a sink-compatible rate; resample in-app
						if (!radio_configure_rate(info->sampleRate))
							return NULL;
					} else if (info && info->sampleRate > 0 && info->sampleRate != radio.aac_sample_rate) {
						// Station changed rate mid-stream — rebuild resampler only
						radio.aac_sample_rate = info->sampleRate;
						radio_update_stream_rate(info->sampleRate);
					}

					if (info && info->frameSize > 0) {
						radio_push_samples(decode_buf, info->frameSize, info->numChannels);
					}
				} else if (err == AAC_DEC_NOT_ENOUGH_BITS) {
					// Need more data
					break;
				} else if (err == AAC_DEC_TRANSPORT_SYNC_ERROR) {
					// Sync lost, skip a byte if nothing was consumed
					if (consumed == 0 && radio.aac_inbuf_size > 0) {
						memmove(radio.aac_inbuf, radio.aac_inbuf + 1, radio.aac_inbuf_size - 1);
						radio.aac_inbuf_size--;
					}
				} else {
					// Other error, skip a byte and try again
					if (consumed == 0 && radio.aac_inbuf_size > 0) {
						memmove(radio.aac_inbuf, radio.aac_inbuf + 1, radio.aac_inbuf_size - 1);
						radio.aac_inbuf_size--;
					}
				}
			}

			// Update state based on buffer level
			radio_start_playing_if_buffered();
		} else if (radio.audio_format == RADIO_FORMAT_MP3 && radio.mp3_initialized && radio.stream_buffer_pos >= 1024) {
			// MP3 decoding using low-level frame decoder
			// DRMP3_MAX_SAMPLES_PER_FRAME = 1152*2 = 2304
			int16_t decode_buf[2304 * 2]; // Stereo samples
			drmp3dec_frame_info frame_info;

			// Decode frames while we have data
			while (radio.stream_buffer_pos >= 512) {
				// Find sync word
				int sync_offset = find_mp3_sync(radio.stream_buffer, radio.stream_buffer_pos);
				if (sync_offset < 0) {
					// No sync found, keep last few bytes in case sync spans buffer boundary
					if (radio.stream_buffer_pos > 4) {
						memmove(radio.stream_buffer, radio.stream_buffer + radio.stream_buffer_pos - 4, 4);
						radio.stream_buffer_pos = 4;
					}
					break;
				}

				// Skip to sync
				if (sync_offset > 0) {
					memmove(radio.stream_buffer, radio.stream_buffer + sync_offset,
							radio.stream_buffer_pos - sync_offset);
					radio.stream_buffer_pos -= sync_offset;
				}

				// Decode frame
				int samples = drmp3dec_decode_frame(&radio.mp3_decoder,
													radio.stream_buffer,
													radio.stream_buffer_pos,
													decode_buf,
													&frame_info);

				if (samples > 0 && frame_info.frame_bytes > 0) {
					// Update sample rate/channels on first successful decode
					if (radio.mp3_sample_rate == 0) {
						radio.mp3_sample_rate = frame_info.sample_rate;
						// Open device at a sink-compatible rate; resample in-app
						if (!radio_configure_rate(frame_info.sample_rate))
							return NULL;
					} else if (frame_info.sample_rate > 0 &&
							   frame_info.sample_rate != radio.mp3_sample_rate) {
						// Station changed rate mid-stream — rebuild resampler only
						radio.mp3_sample_rate = frame_info.sample_rate;
						radio_update_stream_rate(frame_info.sample_rate);
					}

					// Consume the frame
					memmove(radio.stream_buffer, radio.stream_buffer + frame_info.frame_bytes,
							radio.stream_buffer_pos - frame_info.frame_bytes);
					radio.stream_buffer_pos -= frame_info.frame_bytes;

					radio_push_samples(decode_buf, samples, frame_info.channels);
				} else if (frame_info.frame_bytes > 0) {
					// Invalid frame, skip it
					memmove(radio.stream_buffer, radio.stream_buffer + frame_info.frame_bytes,
							radio.stream_buffer_pos - frame_info.frame_bytes);
					radio.stream_buffer_pos -= frame_info.frame_bytes;
				} else {
					// Need more data
					break;
				}
			}

			// Update state based on buffer level
			radio_start_playing_if_buffered();
		}

		// If buffering and have enough data
		if (radio_state_load() == RADIO_STATE_CONNECTING && radio.stream_buffer_pos > 0) {
			radio_state_store(RADIO_STATE_BUFFERING);
		}
	}

	return NULL;
}

// Resolve + connect + parse headers for a direct (Shoutcast/Icecast) stream,
// following redirects (network I/O; runs on the stream thread). Returns 0 with
// the socket connected and headers consumed, -1 on error.
int direct_connect(void) {
	char current_url[RADIO_MAX_URL];
	strncpy(current_url, radio.current_url, RADIO_MAX_URL - 1);
	current_url[RADIO_MAX_URL - 1] = '\0';

	// For HTTPS URLs, pre-resolve redirects using radio_net's TLS stack
	// (handles TLS 1.3 servers that radio_icy.c's built-in SSL may struggle with)
	if (strncmp(current_url, "https://", 8) == 0) {
		char resolved[RADIO_MAX_URL];
		if (radio_net_resolve_url(current_url, resolved, RADIO_MAX_URL) == 0) {
			LOG_info("Resolved stream URL: %s\n", resolved);
			strncpy(current_url, resolved, RADIO_MAX_URL - 1);
			current_url[RADIO_MAX_URL - 1] = '\0';
		}
	}

	int max_redirects = 5;
	bool tried_http_fallback = false;

connect_attempt:
	for (int redirect_count = 0; redirect_count <= max_redirects; redirect_count++) {
		if (radio.should_stop)
			return -1;

		// Connect to stream
		if (connect_stream(current_url) != 0) {
			// If HTTPS connection failed, try HTTP fallback
			if (!tried_http_fallback && strncmp(current_url, "https://", 8) == 0) {
				LOG_info("HTTPS stream connection failed, trying HTTP fallback\n");
				tried_http_fallback = true;

				char http_url[RADIO_MAX_URL];
				char host[256], path[512];
				int port;
				bool is_https;
				if (radio_net_parse_url(current_url, host, 256, &port, path, 512, &is_https) == 0) {
					if (port == 443)
						port = 80;
					if (port == 80)
						snprintf(http_url, RADIO_MAX_URL, "http://%s%s", host, path);
					else
						snprintf(http_url, RADIO_MAX_URL, "http://%s:%d%s", host, port, path);
					strncpy(current_url, http_url, RADIO_MAX_URL - 1);
					current_url[RADIO_MAX_URL - 1] = '\0';
					goto connect_attempt;
				}
			}
			return -1; // connect_stream set error_msg
		}

		int header_result = parse_headers();
		if (header_result == 0) {
			return 0; // headers parsed, ready to stream
		} else if (header_result == 1) {
			// Redirect - cleanup current connection and try the new URL
			if (radio.use_ssl) {
				ssl_cleanup();
				radio.use_ssl = false;
			} else {
				radio_net_close(radio.socket_fd);
			}
			radio.socket_fd = -1;

			if (radio.redirect_url[0] == '\0') {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Empty redirect URL");
				return -1;
			}
			// a relative Location is resolved against the URL just requested
			char next_url[RADIO_MAX_URL];
			HttpLocation_resolve(current_url, radio.redirect_url, next_url, sizeof(next_url));
			snprintf(current_url, RADIO_MAX_URL, "%s", next_url);

			if (redirect_count == max_redirects) {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Too many redirects");
				return -1;
			}
		} else {
			// Error - cleanup connection
			if (radio.use_ssl) {
				ssl_cleanup();
				radio.use_ssl = false;
			} else {
				radio_net_close(radio.socket_fd);
			}
			radio.socket_fd = -1;
			return -1;
		}
	}
	return -1;
}
