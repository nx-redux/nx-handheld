#define _GNU_SOURCE
#include "radio_net.h"
#include "http_chunk.h"
#include "http_location.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include "api.h"

// zlib for gzip decompression (some CDNs send gzip despite Accept-Encoding: identity)
#include <zlib.h>

// mbedTLS for HTTPS support
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include <pthread.h>
#include "ca_bundle.h"

// CA bundle parsed once per process and shared by every TLS connection
// (read-only after parsing)
static mbedtls_x509_crt tls_ca_chain;
static bool tls_ca_loaded;
static pthread_once_t tls_ca_once = PTHREAD_ONCE_INIT;

static __thread RadioNetCancel* bound_cancel;

void radio_net_cancel_init(RadioNetCancel* c) {
	pthread_mutex_init(&c->lock, NULL);
	c->stop = false;
	c->fd = -1;
}

void radio_net_cancel_bind(RadioNetCancel* c) {
	bound_cancel = c;
}

void radio_net_cancel(RadioNetCancel* c) {
	pthread_mutex_lock(&c->lock);
	c->stop = true;
	// shutdown, not close: the bound thread may be inside a call on this fd,
	// and a closed fd number can be reused by another thread's open
	if (c->fd >= 0)
		shutdown(c->fd, SHUT_RDWR);
	pthread_mutex_unlock(&c->lock);
}

void radio_net_cancel_reset(RadioNetCancel* c) {
	pthread_mutex_lock(&c->lock);
	c->stop = false;
	c->fd = -1;
	pthread_mutex_unlock(&c->lock);
}

static bool cancel_requested(void) {
	RadioNetCancel* c = bound_cancel;
	if (!c)
		return false;
	pthread_mutex_lock(&c->lock);
	bool stop = c->stop;
	pthread_mutex_unlock(&c->lock);
	return stop;
}

// Records fd as the bound thread's socket, unless a stop has already come
// (it would never be shut down otherwise)
static bool cancel_track(int fd) {
	RadioNetCancel* c = bound_cancel;
	if (!c)
		return true;
	pthread_mutex_lock(&c->lock);
	bool ok = !c->stop;
	if (ok)
		c->fd = fd;
	pthread_mutex_unlock(&c->lock);
	return ok;
}

static void cancel_forget(int fd) {
	RadioNetCancel* c = bound_cancel;
	if (!c || fd < 0)
		return;
	pthread_mutex_lock(&c->lock);
	if (c->fd == fd)
		c->fd = -1;
	pthread_mutex_unlock(&c->lock);
}

void radio_net_close(int fd) {
	if (fd < 0)
		return;
	cancel_forget(fd);
	close(fd);
}

int radio_net_connect(const char* host, int port, int timeout_sec) {
	if (cancel_requested())
		return -1;

	struct addrinfo hints, *result = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	char port_str[16];
	snprintf(port_str, sizeof(port_str), "%d", port);
	int gai_ret = getaddrinfo(host, port_str, &hints, &result);
	if (gai_ret != 0 || !result) {
		LOG_error("[RadioNet] getaddrinfo failed for host: %s (error: %d)\n", host, gai_ret);
		if (result)
			freeaddrinfo(result);
		return -1;
	}

	int fd = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
	if (fd < 0 || !cancel_track(fd)) {
		if (fd >= 0)
			close(fd);
		freeaddrinfo(result);
		return -1;
	}

	// Non-blocking so the wait below is bounded: a blocking connect to a host
	// that drops SYNs lasts the kernel's multi-minute retry limit
	int flags = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	int rc = connect(fd, result->ai_addr, result->ai_addrlen);
	freeaddrinfo(result);
	if (rc < 0 && errno != EINPROGRESS) {
		radio_net_close(fd);
		return -1;
	}
	if (rc < 0) {
		// Short slices so a stop request is seen promptly
		bool ready = false;
		for (int waited_ms = 0; waited_ms < timeout_sec * 1000 && !cancel_requested(); waited_ms += 200) {
			struct pollfd pfd = {.fd = fd, .events = POLLOUT};
			int n = poll(&pfd, 1, 200);
			if (n > 0) {
				ready = true;
				break;
			}
			if (n < 0 && errno != EINTR)
				break;
		}
		int soerr = 0;
		socklen_t slen = sizeof(soerr);
		if (!ready || cancel_requested() ||
			getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) != 0 || soerr != 0) {
			radio_net_close(fd);
			return -1;
		}
	}

	fcntl(fd, F_SETFL, flags);
	struct timeval tv = {timeout_sec, 0};
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	return fd;
}

static void tls_ca_load(void) {
	mbedtls_x509_crt_init(&tls_ca_chain);
	const char* bundle = nx_ca_bundle_path();
	if (!bundle)
		return;
	// > 0 = some entries were skipped (e.g. a curve this build leaves out):
	// the rest still verify
	int ret = mbedtls_x509_crt_parse_file(&tls_ca_chain, bundle);
	tls_ca_loaded = ret >= 0 && tls_ca_chain.raw.len > 0;
	if (!tls_ca_loaded)
		LOG_error("[RadioNet] CA bundle %s not loaded (-0x%04X): TLS unverified\n", bundle, -ret);
}

static void tls_verify(mbedtls_ssl_config* conf) {
	pthread_once(&tls_ca_once, tls_ca_load);
	if (tls_ca_loaded) {
		mbedtls_ssl_conf_ca_chain(conf, &tls_ca_chain, NULL);
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_REQUIRED);
	} else {
		mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_NONE);
	}
}

int radio_net_tls_setup(mbedtls_net_context* net, mbedtls_ssl_context* ssl,
						mbedtls_ssl_config* conf, mbedtls_entropy_context* entropy,
						mbedtls_ctr_drbg_context* ctr_drbg, const char* pers,
						const char* host) {
	mbedtls_net_init(net);
	mbedtls_ssl_init(ssl);
	mbedtls_ssl_config_init(conf);
	mbedtls_entropy_init(entropy);
	mbedtls_ctr_drbg_init(ctr_drbg);

	const char* step = "mbedtls_ctr_drbg_seed";
	int ret = mbedtls_ctr_drbg_seed(ctr_drbg, mbedtls_entropy_func, entropy,
									(const unsigned char*)pers, strlen(pers));
	if (ret == 0) {
		step = "mbedtls_ssl_config_defaults";
		ret = mbedtls_ssl_config_defaults(conf, MBEDTLS_SSL_IS_CLIENT,
										  MBEDTLS_SSL_TRANSPORT_STREAM,
										  MBEDTLS_SSL_PRESET_DEFAULT);
	}
	if (ret == 0) {
		tls_verify(conf);
		mbedtls_ssl_conf_rng(conf, mbedtls_ctr_drbg_random, ctr_drbg);
		step = "mbedtls_ssl_setup";
		ret = mbedtls_ssl_setup(ssl, conf);
	}
	if (ret == 0) {
		step = "mbedtls_ssl_set_hostname";
		ret = mbedtls_ssl_set_hostname(ssl, host);
	}
	if (ret != 0)
		LOG_error("[RadioNet] %s failed: -0x%04X (%s)\n", step, -ret, pers);
	return ret;
}

void radio_net_tls_free(mbedtls_net_context* net, mbedtls_ssl_context* ssl,
						mbedtls_ssl_config* conf, mbedtls_entropy_context* entropy,
						mbedtls_ctr_drbg_context* ctr_drbg, bool close_notify) {
	if (close_notify)
		mbedtls_ssl_close_notify(ssl);
	cancel_forget(net->fd);
	mbedtls_net_free(net);
	mbedtls_ssl_free(ssl);
	mbedtls_ssl_config_free(conf);
	mbedtls_ctr_drbg_free(ctr_drbg);
	mbedtls_entropy_free(entropy);
}

// TLS 1.3: mbedtls_ssl_read/write may return non-fatal errors that require retry
#define SSL_READ_IS_RETRYABLE(r)          \
	((r) == MBEDTLS_ERR_SSL_WANT_READ ||  \
	 (r) == MBEDTLS_ERR_SSL_WANT_WRITE || \
	 (r) == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
// SSL context for fetch operations (heap allocated to save stack space)
typedef struct {
	mbedtls_net_context net;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config conf;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context ctr_drbg;
	bool initialized;
} FetchSSLContext;

static int fetch_ssl_setup(FetchSSLContext* ctx, const char* pers, const char* host) {
	return radio_net_tls_setup(&ctx->net, &ctx->ssl, &ctx->conf, &ctx->entropy, &ctx->ctr_drbg,
							   pers, host);
}

// close_notify only after a completed handshake
static void fetch_ssl_free(FetchSSLContext* ctx) {
	radio_net_tls_free(&ctx->net, &ctx->ssl, &ctx->conf, &ctx->entropy, &ctx->ctr_drbg,
					   ctx->initialized);
	free(ctx);
}

// Maximum redirect depth to prevent infinite redirect loops
#define RADIO_NET_MAX_REDIRECTS 10

// Network timeout in seconds (configurable for slow WiFi connections)
#define RADIO_NET_TIMEOUT_SECONDS 15

// On these blocking sockets a receive timeout fails the handshake outright;
// WANT_READ/WANT_WRITE only come back after a signal, and the deadline caps
// how long such retries can go on
static int tls_handshake(mbedtls_ssl_context* ssl, const char* host) {
	time_t deadline = time(NULL) + RADIO_NET_TIMEOUT_SECONDS;
	int ret;
	while ((ret = mbedtls_ssl_handshake(ssl)) != 0) {
		// TLS 1.3: session ticket received means handshake is complete
		if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
			return 0;
		if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
			LOG_error("[RadioNet] SSL handshake failed: -0x%04X host=%s\n", -ret, host);
			return ret;
		}
		if (time(NULL) >= deadline || cancel_requested()) {
			LOG_error("[RadioNet] SSL handshake timeout host=%s\n", host);
			return -1;
		}
	}
	return 0;
}

// After the body filled the buffer: whether more of it follows
static bool body_continues(FetchSSLContext* ssl_ctx, int sock_fd) {
	unsigned char c;
	for (int tries = 0; tries < 10; tries++) {
		int r = ssl_ctx ? mbedtls_ssl_read(&ssl_ctx->ssl, &c, 1) : (int)recv(sock_fd, &c, 1, 0);
		if (!ssl_ctx || !SSL_READ_IS_RETRYABLE(r))
			return r > 0;
	}
	return false;
}

// Internal fetch with redirect depth tracking
static int radio_net_fetch_internal(const char* url, uint8_t* buffer, int buffer_size,
									char* content_type, int ct_size, RadioNetBody* body,
									int redirect_depth);

// Fetch content from URL into buffer
// Returns bytes read, or -1 on error
int radio_net_fetch(const char* url, uint8_t* buffer, int buffer_size,
					char* content_type, int ct_size) {
	return radio_net_fetch_internal(url, buffer, buffer_size, content_type, ct_size, NULL, 0);
}

int radio_net_fetch_body(const char* url, uint8_t* buffer, int buffer_size, RadioNetBody* body) {
	body->truncated = false;
	body->cut_short = false;
	return radio_net_fetch_internal(url, buffer, buffer_size, NULL, 0, body, 0);
}

// Internal fetch with redirect depth tracking
static int radio_net_fetch_internal(const char* url, uint8_t* buffer, int buffer_size,
									char* content_type, int ct_size, RadioNetBody* body,
									int redirect_depth) {
	if (!url || !buffer || buffer_size <= 0) {
		LOG_error("[RadioNet] Invalid parameters\n");
		return -1;
	}

	// Check redirect depth limit
	if (redirect_depth >= RADIO_NET_MAX_REDIRECTS) {
		LOG_error("[RadioNet] Too many redirects (max %d)\n", RADIO_NET_MAX_REDIRECTS);
		return -1;
	}

	// Use heap for URL components to reduce stack usage
	char* host = (char*)malloc(256);
	char* path = (char*)malloc(512);
	if (!host || !path) {
		LOG_error("[RadioNet] Failed to allocate host/path buffers\n");
		free(host);
		free(path);
		return -1;
	}

	int port;
	bool is_https;

	if (radio_net_parse_url(url, host, 256, &port, path, 512, &is_https) != 0) {
		LOG_error("[RadioNet] Failed to parse URL: %s\n", url);
		free(host);
		free(path);
		return -1;
	}

	int sock_fd = -1;
	FetchSSLContext* ssl_ctx = NULL;
	char* header_buf = NULL;

	if (is_https) {
		// Allocate SSL context on heap to avoid stack overflow
		ssl_ctx = (FetchSSLContext*)calloc(1, sizeof(FetchSSLContext));
		if (!ssl_ctx) {
			LOG_error("[RadioNet] Failed to allocate SSL context\n");
			free(host);
			free(path);
			return -1;
		}

		if (fetch_ssl_setup(ssl_ctx, "radio_net_fetch", host) != 0)
			goto cleanup;

		ssl_ctx->net.fd = radio_net_connect(host, port, RADIO_NET_TIMEOUT_SECONDS);
		if (ssl_ctx->net.fd < 0) {
			LOG_error("[RadioNet] connect failed (host=%s, port=%d)\n", host, port);
			goto cleanup;
		}

		mbedtls_ssl_set_bio(&ssl_ctx->ssl, &ssl_ctx->net, mbedtls_net_send, mbedtls_net_recv, NULL);
		if (tls_handshake(&ssl_ctx->ssl, host) != 0)
			goto cleanup;

		ssl_ctx->initialized = true;
		sock_fd = ssl_ctx->net.fd;
	} else {
		sock_fd = radio_net_connect(host, port, RADIO_NET_TIMEOUT_SECONDS);
		if (sock_fd < 0) {
			LOG_error("[RadioNet] connect failed (host=%s, port=%d)\n", host, port);
			goto cleanup;
		}
	}

	// Send HTTP request (use HTTP/1.1 with proper headers for CDN compatibility)
	char request[1024];
	snprintf(request, sizeof(request),
			 "GET %s HTTP/1.1\r\n"
			 "Host: %s\r\n"
			 "User-Agent: Mozilla/5.0 (Linux) AppleWebKit/537.36\r\n"
			 "Accept: */*\r\n"
			 "Accept-Encoding: identity\r\n"
			 "Connection: close\r\n"
			 "\r\n",
			 path, host);

	int sent;
	if (is_https) {
		int write_retries = 0;
		do {
			sent = mbedtls_ssl_write(&ssl_ctx->ssl, (unsigned char*)request, strlen(request));
		} while (SSL_READ_IS_RETRYABLE(sent) && ++write_retries < 10);
	} else {
		sent = send(sock_fd, request, strlen(request), 0);
	}

	if (sent < 0) {
		LOG_error("[RadioNet] Failed to send HTTP request: %d\n", sent);
		goto cleanup;
	}

// Read response - allocate header buffer on heap to reduce stack pressure
// 8KB to handle servers with many headers (e.g., megaphone.fm CDNs)
#define HEADER_BUF_SIZE 8192
	header_buf = (char*)malloc(HEADER_BUF_SIZE);
	if (!header_buf) {
		LOG_error("[RadioNet] Failed to allocate header buffer\n");
		goto cleanup;
	}
	int header_pos = 0;
	bool headers_done = false;

	// Read headers with timeout protection
	int header_retries = 0;
	const int max_header_retries = 150; // 150 * 10ms = 1.5 seconds max for headers
	while (header_pos < HEADER_BUF_SIZE - 1) {
		char c;
		int r;
		if (is_https) {
			r = mbedtls_ssl_read(&ssl_ctx->ssl, (unsigned char*)&c, 1);
			if (SSL_READ_IS_RETRYABLE(r)) {
				if (++header_retries > max_header_retries) {
					LOG_error("[RadioNet] Header read timeout\n");
					break;
				}
				usleep(10000); // 10ms
				continue;
			}
			header_retries = 0;
		} else {
			r = recv(sock_fd, &c, 1, 0);
		}
		if (r != 1)
			break;

		header_buf[header_pos++] = c;
		if (header_pos >= 4 &&
			header_buf[header_pos - 4] == '\r' && header_buf[header_pos - 3] == '\n' &&
			header_buf[header_pos - 2] == '\r' && header_buf[header_pos - 1] == '\n') {
			headers_done = true;
			break;
		}
	}
	header_buf[header_pos] = '\0';

	if (!headers_done) {
		LOG_error("[RadioNet] Failed to receive complete HTTP headers (got %d bytes)\n", header_pos);
		goto cleanup;
	}

	// Find end of first line (status line) for redirect detection
	char* first_line_end = strstr(header_buf, "\r\n");

	// Check for redirect - only check the status line (first line), not entire headers
	bool is_redirect = false;
	if (first_line_end) {
		char* status_start = strstr(header_buf, "HTTP/");
		if (status_start && status_start < first_line_end) {
			is_redirect = (strstr(status_start, " 301 ") && strstr(status_start, " 301 ") < first_line_end) ||
						  (strstr(status_start, " 302 ") && strstr(status_start, " 302 ") < first_line_end) ||
						  (strstr(status_start, " 303 ") && strstr(status_start, " 303 ") < first_line_end) ||
						  (strstr(status_start, " 307 ") && strstr(status_start, " 307 ") < first_line_end) ||
						  (strstr(status_start, " 308 ") && strstr(status_start, " 308 ") < first_line_end);
		}
	}
	if (is_redirect) {
		char* loc = strcasestr(header_buf, "\nLocation:");
		if (loc) {
			loc += 10;
			while (*loc == ' ')
				loc++;
			char* end = loc;
			while (*end && *end != '\r' && *end != '\n')
				end++;

			// Copy redirect URL before cleanup (a relative one is resolved
			// against the URL just requested)
			char location[1024];
			int rlen = end - loc;
			if (rlen >= (int)sizeof(location))
				rlen = sizeof(location) - 1;
			memcpy(location, loc, rlen);
			location[rlen] = '\0';
			char redirect_url[1024];
			HttpLocation_resolve(url, location, redirect_url, sizeof(redirect_url));

			// Cleanup current connection and buffers before recursive call
			if (ssl_ctx) {
				fetch_ssl_free(ssl_ctx);
			} else {
				radio_net_close(sock_fd);
			}
			free(header_buf);
			free(host);
			free(path);

			// Follow redirect with incremented depth
			return radio_net_fetch_internal(redirect_url, buffer, buffer_size, content_type, ct_size,
											body, redirect_depth + 1);
		}
		LOG_error("[RadioNet] Redirect response has no Location header\n");
		goto cleanup;
	}

	// Check HTTP status code - reject 4xx/5xx errors
	int http_status = 0;
	{
		char* status_ptr = strstr(header_buf, "HTTP/");
		if (status_ptr) {
			char* space = strchr(status_ptr, ' ');
			if (space) {
				http_status = atoi(space + 1);
			}
		}
	}
	if (http_status >= 400) {
		LOG_error("[RadioNet] HTTP %d error for: %s\n", http_status, url);
		goto cleanup;
	}

	// Extract content type if requested
	if (content_type && ct_size > 0) {
		content_type[0] = '\0';
		char* ct = strcasestr(header_buf, "\nContent-Type:");
		if (ct) {
			ct += 14;
			while (*ct == ' ')
				ct++;
			char* end = ct;
			while (*end && *end != '\r' && *end != '\n' && *end != ';')
				end++;
			int len = end - ct;
			if (len < ct_size) {
				strncpy(content_type, ct, len);
				content_type[len] = '\0';
			}
		}
	}

	// Check for chunked transfer encoding
	// Look for "chunked" in the Transfer-Encoding header value, tolerant of whitespace
	bool is_chunked = false;
	{
		char* te = strcasestr(header_buf, "\nTransfer-Encoding:");
		if (te) {
			char* line_end = strstr(te + 1, "\r\n");
			if (line_end) {
				char* ck = strcasestr(te, "chunked");
				if (ck && ck < line_end) {
					is_chunked = true;
				}
			}
		}
	}

	long content_length = -1;
	{
		char* cl = strcasestr(header_buf, "\nContent-Length:");
		if (cl)
			content_length = strtol(cl + 16, NULL, 10);
	}

	// Read body with timeout protection
	int total_read = 0;
	int read_retries = 0;
	const int max_read_retries = 50; // Limit retries on WANT_READ/WANT_WRITE

	if (is_chunked) {
		// Handle chunked transfer encoding - read and decode incrementally
		char chunk_size_buf[20];
		int chunk_size_pos = 0;
		bool chunks_ended = false;

		for (;;) {
			// Read chunk size line (hex number followed by \r\n)
			chunk_size_pos = 0;
			while (chunk_size_pos < (int)sizeof(chunk_size_buf) - 1) {
				char c;
				int r;
				if (is_https) {
					r = mbedtls_ssl_read(&ssl_ctx->ssl, (unsigned char*)&c, 1);
					if (SSL_READ_IS_RETRYABLE(r)) {
						if (++read_retries > max_read_retries)
							break;
						usleep(10000);
						continue;
					}
					read_retries = 0;
				} else {
					r = recv(sock_fd, &c, 1, 0);
				}
				if (r != 1)
					goto chunked_done;
				if (c == '\r')
					continue; // Skip CR
				if (c == '\n')
					break; // End of chunk size line
				chunk_size_buf[chunk_size_pos++] = c;
			}
			chunk_size_buf[chunk_size_pos] = '\0';

			// Parse chunk size (rejects garbage and sizes past INT_MAX)
			long chunk_size = HttpChunk_parseSize(chunk_size_buf);
			if (chunk_size <= 0) {
				chunks_ended = true;
				break; // End of chunks or error
			}

			// Read chunk data
			long chunk_read = 0;
			while (chunk_read < chunk_size && total_read < buffer_size - 1) {
				int to_read = HttpChunk_span(chunk_size, chunk_read, (long)buffer_size - 1 - total_read);
				int r;
				if (is_https) {
					r = mbedtls_ssl_read(&ssl_ctx->ssl, buffer + total_read, to_read);
					if (SSL_READ_IS_RETRYABLE(r)) {
						if (++read_retries > max_read_retries)
							goto chunked_done;
						usleep(10000);
						continue;
					}
					read_retries = 0;
				} else {
					r = recv(sock_fd, buffer + total_read, to_read, 0);
				}
				if (r <= 0)
					goto chunked_done;
				total_read += r;
				chunk_read += r;
			}

			// Buffer full mid-chunk: the body is truncated and nothing more fits,
			// so stop instead of draining the rest of the chunk.
			if (chunk_read < chunk_size) {
				if (body)
					body->truncated = true;
				goto chunked_done;
			}

			// Skip trailing \r\n after chunk data
			char crlf[2];
			int crlf_read = 0;
			while (crlf_read < 2) {
				int r;
				if (is_https) {
					r = mbedtls_ssl_read(&ssl_ctx->ssl, (unsigned char*)&crlf[crlf_read], 1);
					if (SSL_READ_IS_RETRYABLE(r)) {
						if (++read_retries > max_read_retries)
							goto chunked_done;
						usleep(10000);
						continue;
					}
					read_retries = 0;
				} else {
					r = recv(sock_fd, &crlf[crlf_read], 1, 0);
				}
				if (r != 1)
					goto chunked_done;
				crlf_read++;
			}
		}
	chunked_done:
		if (body && !chunks_ended && !body->truncated)
			body->cut_short = true;
	} else {
		// Non-chunked: read directly
		while (total_read < buffer_size - 1) {
			int r;
			if (is_https) {
				r = mbedtls_ssl_read(&ssl_ctx->ssl, buffer + total_read, buffer_size - total_read - 1);
				if (SSL_READ_IS_RETRYABLE(r)) {
					if (++read_retries > max_read_retries) {
						LOG_error("[RadioNet] SSL read timeout (too many retries)\n");
						break;
					}
					usleep(10000); // 10ms between retries
					continue;
				}
				read_retries = 0; // Reset on successful read
			} else {
				r = recv(sock_fd, buffer + total_read, buffer_size - total_read - 1, 0);
			}
			if (r <= 0)
				break;
			total_read += r;
		}
		if (body && total_read == buffer_size - 1)
			body->truncated = body_continues(ssl_ctx, sock_fd);
		else if (body && content_length >= 0 && total_read < content_length)
			body->cut_short = true;
	}

	// Decompress gzip if Content-Encoding indicates it or gzip magic bytes detected
	bool is_gzip = false;
	if (header_buf) {
		char* ce = strcasestr(header_buf, "\nContent-Encoding:");
		if (ce) {
			ce += 18;
			while (*ce == ' ')
				ce++;
			if (strncasecmp(ce, "gzip", 4) == 0) {
				is_gzip = true;
			}
		}
	}
	// Also detect gzip by magic bytes (0x1f 0x8b) as fallback
	if (!is_gzip && total_read >= 2 && buffer[0] == 0x1f && buffer[1] == 0x8b) {
		is_gzip = true;
	}

	if (is_gzip && total_read > 0) {
		uint8_t* decompressed = (uint8_t*)malloc(buffer_size);
		if (decompressed) {
			z_stream strm;
			memset(&strm, 0, sizeof(strm));
			strm.next_in = buffer;
			strm.avail_in = total_read;
			strm.next_out = decompressed;
			strm.avail_out = buffer_size - 1;

			// MAX_WBITS + 16 tells zlib to detect gzip header
			if (inflateInit2(&strm, MAX_WBITS + 16) == Z_OK) {
				int zret = inflate(&strm, Z_FINISH);
				if (zret == Z_STREAM_END || zret == Z_OK) {
					int decompressed_size = strm.total_out;
					memcpy(buffer, decompressed, decompressed_size);
					total_read = decompressed_size;
					if (body && zret == Z_OK && strm.avail_out == 0)
						body->truncated = true;
				} else {
					LOG_error("[RadioNet] gzip decompression failed: %d\n", zret);
				}
				inflateEnd(&strm);
			}
			free(decompressed);
		}
	}

	// Cleanup
	if (ssl_ctx) {
		fetch_ssl_free(ssl_ctx);
	} else {
		radio_net_close(sock_fd);
	}

	free(header_buf);
	free(host);
	free(path);
	return total_read;

cleanup:
	if (ssl_ctx) {
		fetch_ssl_free(ssl_ctx);
	} else if (sock_fd >= 0) {
		radio_net_close(sock_fd);
	}
	free(header_buf);
	free(host);
	free(path);
	return -1;
}


// Resolve URL redirects - follows redirect chain and returns final URL
// Uses radio_net's TLS infrastructure (supports TLS 1.3)
// Returns 0 on success, -1 on error
int radio_net_resolve_url(const char* url, char* resolved_url, int resolved_url_size) {
	if (!url || !resolved_url || resolved_url_size <= 0)
		return -1;

	char current_url[1024];
	strncpy(current_url, url, sizeof(current_url) - 1);
	current_url[sizeof(current_url) - 1] = '\0';

	for (int depth = 0; depth < RADIO_NET_MAX_REDIRECTS; depth++) {
		char* host = (char*)malloc(256);
		char* path = (char*)malloc(512);
		if (!host || !path) {
			free(host);
			free(path);
			return -1;
		}

		int port;
		bool is_https;
		if (radio_net_parse_url(current_url, host, 256, &port, path, 512, &is_https) != 0) {
			free(host);
			free(path);
			return -1;
		}

		FetchSSLContext* ssl_ctx = NULL;
		int sock_fd = -1;

		if (is_https) {
			ssl_ctx = (FetchSSLContext*)calloc(1, sizeof(FetchSSLContext));
			if (!ssl_ctx) {
				free(host);
				free(path);
				return -1;
			}

			if (fetch_ssl_setup(ssl_ctx, "radio_net_resolve", host) != 0)
				goto resolve_cleanup;

			ssl_ctx->net.fd = radio_net_connect(host, port, RADIO_NET_TIMEOUT_SECONDS);
			if (ssl_ctx->net.fd < 0)
				goto resolve_cleanup;

			mbedtls_ssl_set_bio(&ssl_ctx->ssl, &ssl_ctx->net, mbedtls_net_send, mbedtls_net_recv, NULL);
			if (tls_handshake(&ssl_ctx->ssl, host) != 0)
				goto resolve_cleanup;
			ssl_ctx->initialized = true;
			sock_fd = ssl_ctx->net.fd;
		} else {
			sock_fd = radio_net_connect(host, port, RADIO_NET_TIMEOUT_SECONDS);
			if (sock_fd < 0)
				goto resolve_cleanup;
		}

		// Send minimal GET request
		char request[1024];
		snprintf(request, sizeof(request),
				 "GET %s HTTP/1.0\r\n"
				 "Host: %s\r\n"
				 "User-Agent: MusicPlayer/1.0\r\n"
				 "Connection: close\r\n"
				 "\r\n",
				 path, host);

		int sent;
		if (ssl_ctx) {
			sent = mbedtls_ssl_write(&ssl_ctx->ssl, (unsigned char*)request, strlen(request));
		} else {
			sent = send(sock_fd, request, strlen(request), 0);
		}
		if (sent < 0)
			goto resolve_cleanup;

		// Read response headers
		char header_buf[4096];
		int header_pos = 0;
		// A receive timeout ends the loop as a failed read; the deadline caps
		// the WANT_READ retries (signals, TLS messages carrying no data)
		time_t header_deadline = time(NULL) + RADIO_NET_TIMEOUT_SECONDS;
		while (header_pos < (int)sizeof(header_buf) - 1) {
			char c;
			int r;
			if (ssl_ctx) {
				r = mbedtls_ssl_read(&ssl_ctx->ssl, (unsigned char*)&c, 1);
				if (SSL_READ_IS_RETRYABLE(r)) {
					if (time(NULL) >= header_deadline)
						break;
					usleep(10000);
					continue;
				}
			} else {
				r = recv(sock_fd, &c, 1, 0);
			}
			if (r != 1)
				break;
			header_buf[header_pos++] = c;
			if (header_pos >= 4 &&
				header_buf[header_pos - 4] == '\r' && header_buf[header_pos - 3] == '\n' &&
				header_buf[header_pos - 2] == '\r' && header_buf[header_pos - 1] == '\n')
				break;
		}
		header_buf[header_pos] = '\0';

		// Cleanup connection
		if (ssl_ctx) {
			fetch_ssl_free(ssl_ctx);
			ssl_ctx = NULL;
		} else {
			radio_net_close(sock_fd);
			sock_fd = -1;
		}

		// Check for redirect
		bool is_redirect = false;
		char* first_line_end = strstr(header_buf, "\r\n");
		if (first_line_end) {
			is_redirect = (strstr(header_buf, " 301 ") && strstr(header_buf, " 301 ") < first_line_end) ||
						  (strstr(header_buf, " 302 ") && strstr(header_buf, " 302 ") < first_line_end) ||
						  (strstr(header_buf, " 303 ") && strstr(header_buf, " 303 ") < first_line_end) ||
						  (strstr(header_buf, " 307 ") && strstr(header_buf, " 307 ") < first_line_end) ||
						  (strstr(header_buf, " 308 ") && strstr(header_buf, " 308 ") < first_line_end);
		}

		if (is_redirect) {
			char* loc = strcasestr(header_buf, "\nLocation:");
			if (loc) {
				loc += 10;
				while (*loc == ' ' || *loc == '\t')
					loc++;
				char* end = loc;
				while (*end && *end != '\r' && *end != '\n')
					end++;
				int rlen = end - loc;
				if (rlen > 0 && rlen < (int)sizeof(current_url)) {
					char location[sizeof(current_url)];
					memcpy(location, loc, rlen);
					location[rlen] = '\0';
					// a relative Location is resolved against the URL just requested
					char next_url[sizeof(current_url)];
					HttpLocation_resolve(current_url, location, next_url, sizeof(next_url));
					snprintf(current_url, sizeof(current_url), "%s", next_url);
					free(host);
					free(path);
					continue; // Follow redirect
				}
			}
			free(host);
			free(path);
			return -1;
		}

		// Not a redirect - this is the final URL
		strncpy(resolved_url, current_url, resolved_url_size - 1);
		resolved_url[resolved_url_size - 1] = '\0';
		free(host);
		free(path);
		return 0;

	resolve_cleanup:
		if (ssl_ctx) {
			fetch_ssl_free(ssl_ctx);
		} else if (sock_fd >= 0) {
			radio_net_close(sock_fd);
		}
		free(host);
		free(path);
		return -1;
	}

	return -1; // Too many redirects
}
