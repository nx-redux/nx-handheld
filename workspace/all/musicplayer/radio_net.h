#ifndef __RADIO_NET_H__
#define __RADIO_NET_H__

#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>

// URL parsing: radio_net_parse_url
#include "radio_url.h"

// Lets another thread stop the network calls of the thread bound to it: a
// connect gives up within a fraction of a second, and a blocked read wakes
// because the socket in use is shut down (the owning thread still closes it).
typedef struct {
	pthread_mutex_t lock;
	bool stop;
	int fd; // socket the bound thread is using, -1 when none
} RadioNetCancel;

void radio_net_cancel_init(RadioNetCancel* c);
// Applies c to every radio_net call the calling thread makes from now on
void radio_net_cancel_bind(RadioNetCancel* c);
// Stops the bound thread's network calls; callable from any thread
void radio_net_cancel(RadioNetCancel* c);
// Re-arms c once its thread has been joined and its socket closed
void radio_net_cancel_reset(RadioNetCancel* c);

// TCP connect bounded by timeout_sec (and by the calling thread's cancel).
// Returns a blocking fd whose reads and writes time out after timeout_sec,
// or -1. Release it with radio_net_close.
int radio_net_connect(const char* host, int port, int timeout_sec);
void radio_net_close(int fd);

// Fetch content from URL into buffer
// Returns bytes read on success, -1 on error
// content_type and ct_size are optional (can be NULL/0)
int radio_net_fetch(const char* url, uint8_t* buffer, int buffer_size,
					char* content_type, int ct_size);

// How much of a fetched body arrived
typedef struct {
	bool truncated; // more than buffer_size - 1 bytes: only those are returned
	bool cut_short; // the connection ended before the body's declared end
} RadioNetBody;

// radio_net_fetch that also reports whether the whole body arrived
int radio_net_fetch_body(const char* url, uint8_t* buffer, int buffer_size, RadioNetBody* body);

// Resolve URL redirects and return the final URL
// Uses radio_net's TLS infrastructure (supports TLS 1.3)
// Returns 0 on success (resolved_url filled), -1 on error
int radio_net_resolve_url(const char* url, char* resolved_url, int resolved_url_size);

// TLS client session for host (SNI) on the given contexts, which this
// initializes: seeded RNG, client defaults, and the server certificate
// verified against the shipped CA bundle when the card has one (as
// common/http.c does through curl), unverified otherwise. Returns 0, or the
// failing mbedtls error (logged). Either way the caller releases the contexts
// with radio_net_tls_free.
struct mbedtls_net_context;
struct mbedtls_ssl_context;
struct mbedtls_ssl_config;
struct mbedtls_entropy_context;
struct mbedtls_ctr_drbg_context;
int radio_net_tls_setup(struct mbedtls_net_context* net, struct mbedtls_ssl_context* ssl,
						struct mbedtls_ssl_config* conf, struct mbedtls_entropy_context* entropy,
						struct mbedtls_ctr_drbg_context* ctr_drbg, const char* pers,
						const char* host);
// Frees what radio_net_tls_setup initialized, closing net's socket;
// close_notify first tells the server the session is over (only after a
// completed handshake)
void radio_net_tls_free(struct mbedtls_net_context* net, struct mbedtls_ssl_context* ssl,
						struct mbedtls_ssl_config* conf, struct mbedtls_entropy_context* entropy,
						struct mbedtls_ctr_drbg_context* ctr_drbg, bool close_notify);

#endif
