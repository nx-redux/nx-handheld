#include "http.h"
#include "http_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

// SDL is used here only for threading (SDL_CreateThread/SDL_DetachThread)
// to run HTTP requests asynchronously without blocking the main loop.
// HTTP communication itself uses curl via popen().
#include "sdl.h"

// CA-bundle resolver shared with wget_fetch.c: picks the bundle to verify TLS
// against, or NULL on a card without one.
#include "ca_bundle.h"
#include "utils.h" // shellQuoteAlloc, urlEncode
#include "defines.h"
#include "api.h" // PWR_pinBackgroundThread

// The release tag (defined in the makefiles from workspace/version.txt)
#ifndef BUILD_VERSION
#define BUILD_VERSION "v0.0.0"
#endif

// The running core, named in every request's User-Agent (HTTP_setUserAgentCore)
static char ua_core_name[64];
static char ua_core_version[64];

/*****************************************************************************
 * Internal helpers
 *****************************************************************************/

// Buffer for reading curl output
typedef struct {
	char* data;
	size_t size;
	size_t capacity;
} HTTPBuffer;

static int HTTPBuffer_init(HTTPBuffer* buf) {
	buf->capacity = 4096;
	buf->data = malloc(buf->capacity);
	if (!buf->data)
		return -1;
	buf->data[0] = '\0';
	buf->size = 0;
	return 0;
}

static int HTTPBuffer_append(HTTPBuffer* buf, const char* data, size_t len) {
	if (buf->size + len + 1 > buf->capacity) {
		size_t new_cap = buf->capacity * 2;
		while (new_cap < buf->size + len + 1) {
			new_cap *= 2;
		}
		if (new_cap > HTTP_MAX_RESPONSE_SIZE) {
			return -1; // Too large
		}
		char* new_data = realloc(buf->data, new_cap);
		if (!new_data)
			return -1;
		buf->data = new_data;
		buf->capacity = new_cap;
	}
	memcpy(buf->data + buf->size, data, len);
	buf->size += len;
	buf->data[buf->size] = '\0';
	return 0;
}

static void HTTPBuffer_free(HTTPBuffer* buf) {
	if (buf->data) {
		free(buf->data);
		buf->data = NULL;
	}
	buf->size = 0;
	buf->capacity = 0;
}

// Escape a string for shell use: a malloc'd, single-quoted argument.
static char* shell_escape(const char* str) {
	return shellQuoteAlloc(str);
}

// Execute curl and capture output
static HTTP_Response* execute_curl(const char* url, const char* post_data, const char* content_type,
								   const char* const* headers, int header_count) {
	HTTP_Response* response = calloc(1, sizeof(HTTP_Response));
	if (!response)
		return NULL;

	response->http_status = -1;

	// Build curl command
	// -s: silent (no progress)
	// stderr goes to /dev/null: mixed into stdout, an error line would end up
	//   in the body (curl still prints the status after a partial transfer);
	//   the exit code says what failed
	// TLS: NX Redux ships a CA bundle (the firmware itself carries none), so
	//   verify against it with --cacert when nx_ca_bundle_path() finds one.
	//   Only when no bundle exists on the card do we fall back to -k (skip SSL
	//   verification) - unchanged behaviour there, but the common case is now
	//   a verified connection instead of a blindly-trusted one.
	// -w '%{http_code}': write HTTP status at end
	// -o -: output to stdout
	// --connect-timeout: connection timeout
	// -m: max time
	// -L: follow redirects
	char cmd[4096];
	int cmd_len = -1;
	char user_agent[256];
	HTTP_getUserAgent(user_agent, sizeof(user_agent));

	char* escaped_url = shell_escape(url);
	char* escaped_ua = shell_escape(user_agent);

	if (!escaped_url || !escaped_ua) {
		free(escaped_url);
		free(escaped_ua);
		response->error = strdup("Memory allocation failed");
		return response;
	}

	// TLS verification flag: "--cacert '<bundle>'" when we have one, else "-k".
	const char* ca_bundle = nx_ca_bundle_path();
	char tls_opt[MAX_PATH + 16];
	if (ca_bundle) {
		char* escaped_ca = shell_escape(ca_bundle);
		if (escaped_ca) {
			snprintf(tls_opt, sizeof(tls_opt), "--cacert %s", escaped_ca);
			free(escaped_ca);
		} else {
			snprintf(tls_opt, sizeof(tls_opt), "-k");
		}
	} else {
		snprintf(tls_opt, sizeof(tls_opt), "-k");
	}

	char extra_headers[2048];
	size_t extra_len = 0;
	extra_headers[0] = '\0';
	for (int i = 0; i < header_count && headers; i++) {
		if (!headers[i] || !headers[i][0])
			continue;
		char* escaped_h = shell_escape(headers[i]);
		if (!escaped_h) {
			free(escaped_url);
			free(escaped_ua);
			response->error = strdup("Memory allocation failed");
			return response;
		}
		int n = snprintf(extra_headers + extra_len, sizeof(extra_headers) - extra_len,
						 "-H %s ", escaped_h);
		free(escaped_h);
		if (n < 0 || extra_len + (size_t)n >= sizeof(extra_headers)) {
			free(escaped_url);
			free(escaped_ua);
			response->error = strdup("Request too large");
			return response;
		}
		extra_len += (size_t)n;
	}

	if (post_data) {
		char* escaped_data = shell_escape(post_data);
		const char* ct = content_type ? content_type : "application/x-www-form-urlencoded";

		// Escape the whole header — shell_escape wraps it in single quotes — so a
		// caller-supplied content type can't break out of the command string.
		char header[512];
		snprintf(header, sizeof(header), "Content-Type: %s", ct);
		char* escaped_ct = shell_escape(header);

		if (!escaped_data || !escaped_ct) {
			free(escaped_url);
			free(escaped_ua);
			free(escaped_data);
			free(escaped_ct);
			response->error = strdup("Memory allocation failed");
			return response;
		}

		cmd_len = snprintf(cmd, sizeof(cmd),
						   "curl -s %s -L --connect-timeout %d -m %d "
						   "-A %s "
						   "%s"
						   "-H %s "
						   "-d %s "
						   "-w '\\n%%{http_code}' "
						   "%s 2>/dev/null",
						   tls_opt,
						   HTTP_TIMEOUT_SECS, HTTP_TIMEOUT_SECS * 2,
						   escaped_ua,
						   extra_headers,
						   escaped_ct,
						   escaped_data,
						   escaped_url);

		free(escaped_data);
		free(escaped_ct);
	} else {
		cmd_len = snprintf(cmd, sizeof(cmd),
						   "curl -s %s -L --connect-timeout %d -m %d "
						   "-A %s "
						   "%s"
						   "-w '\\n%%{http_code}' "
						   "%s 2>/dev/null",
						   tls_opt,
						   HTTP_TIMEOUT_SECS, HTTP_TIMEOUT_SECS * 2,
						   escaped_ua,
						   extra_headers,
						   escaped_url);
	}

	free(escaped_url);
	free(escaped_ua);

	// a cut-off command would send a truncated body or URL
	if (cmd_len < 0 || (size_t)cmd_len >= sizeof(cmd)) {
		response->error = strdup("Request too large");
		return response;
	}

	// Execute curl
	FILE* pipe = popen(cmd, "r");
	if (!pipe) {
		response->error = strdup("Failed to execute curl");
		return response;
	}

	// Read output
	HTTPBuffer buf;
	if (HTTPBuffer_init(&buf) != 0) {
		pclose(pipe);
		response->error = strdup("Memory allocation failed");
		return response;
	}

	char read_buf[4096];
	size_t bytes_read;
	while ((bytes_read = fread(read_buf, 1, sizeof(read_buf), pipe)) > 0) {
		if (HTTPBuffer_append(&buf, read_buf, bytes_read) != 0) {
			HTTPBuffer_free(&buf);
			pclose(pipe);
			response->error = strdup("Response too large");
			return response;
		}
	}

	int status = pclose(pipe);
	int exit_code = (status != -1 && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;

	// Output format: <body>\n<status_code>
	response->http_status = HTTP_splitStatus(buf.data, &buf.size);

	// A transport failure (timeout, reset, TLS) fails the request even when
	// a status arrived: the body is cut short
	if (exit_code != 0) {
		char msg[96];
		snprintf(msg, sizeof(msg), "%s (curl %d)", HTTP_curlErrorText(exit_code), exit_code);
		response->error = strdup(msg);
		HTTPBuffer_free(&buf);
		return response;
	}

	// Success - transfer ownership of buffer
	response->data = buf.data;
	response->size = buf.size;
	buf.data = NULL; // Prevent free

	return response;
}

/*****************************************************************************
 * Async request handling
 *****************************************************************************/

typedef struct {
	char* url;
	char* post_data;
	char* content_type;
	HTTP_Callback callback;
	void* userdata;
} AsyncRequestData;

static int async_request_thread(void* data) {
	// curl inherits this: its TLS work shared the emulator's core on the Smart
	// Pro S (late frames until the requests at game start were done)
	PWR_pinBackgroundThread();
	AsyncRequestData* req = (AsyncRequestData*)data;

	HTTP_Response* response;
	if (req->post_data) {
		response = execute_curl(req->url, req->post_data, req->content_type, NULL, 0);
	} else {
		response = execute_curl(req->url, NULL, NULL, NULL, 0);
	}

	// Call callback on completion
	if (req->callback) {
		req->callback(response, req->userdata);
	} else {
		HTTP_freeResponse(response);
	}

	// Cleanup request data
	free(req->url);
	free(req->post_data);
	free(req->content_type);
	free(req);

	return 0;
}

// A request that can't start is answered with an error response, right away
// on the calling thread. That callback often starts the next queued request
// (RA badges), which can fail the same way: delivered recursively, a long
// queue would nest one stack frame per item. So failures raised while one is
// being delivered are queued, and the outermost call drains them in a loop.
typedef struct FailedRequest {
	HTTP_Callback callback;
	void* userdata;
	const char* error;
	struct FailedRequest* next;
} FailedRequest;
static __thread FailedRequest* failed_head = NULL;
static __thread FailedRequest* failed_tail = NULL;
static __thread int delivering_failures = 0;

static void call_failed(HTTP_Callback callback, void* userdata, const char* error) {
	HTTP_Response* response = calloc(1, sizeof(HTTP_Response));
	if (response) {
		response->http_status = -1;
		response->error = strdup(error);
	}
	callback(response, userdata);
}

static void deliver_failure(HTTP_Callback callback, void* userdata, const char* error) {
	if (!callback)
		return;
	FailedRequest* f = malloc(sizeof(*f));
	if (!f) {
		call_failed(callback, userdata, error);
		return;
	}
	f->callback = callback;
	f->userdata = userdata;
	f->error = error;
	f->next = NULL;
	if (failed_tail)
		failed_tail->next = f;
	else
		failed_head = f;
	failed_tail = f;
	if (delivering_failures)
		return; // the loop below, further up this stack, delivers it

	delivering_failures = 1;
	while (failed_head) {
		FailedRequest* next = failed_head;
		failed_head = next->next;
		if (!failed_head)
			failed_tail = NULL;
		call_failed(next->callback, next->userdata, next->error);
		free(next);
	}
	delivering_failures = 0;
}

static void start_async_request(const char* url, const char* post_data,
								const char* content_type, HTTP_Callback callback,
								void* userdata) {
	AsyncRequestData* req = calloc(1, sizeof(AsyncRequestData));
	if (!req) {
		deliver_failure(callback, userdata, "Memory allocation failed");
		return;
	}

	req->url = strdup(url);
	req->post_data = post_data ? strdup(post_data) : NULL;
	req->content_type = content_type ? strdup(content_type) : NULL;
	req->callback = callback;
	req->userdata = userdata;

	if (!req->url) {
		free(req->post_data);
		free(req->content_type);
		free(req);
		deliver_failure(callback, userdata, "Memory allocation failed");
		return;
	}

	// Create thread
	SDL_Thread* thread = SDL_CreateThread(async_request_thread, "HTTPRequest", req);
	if (!thread) {
		free(req->url);
		free(req->post_data);
		free(req->content_type);
		free(req);
		deliver_failure(callback, userdata, "Failed to create thread");
		return;
	}

	// Detach thread - it will clean itself up
	SDL_DetachThread(thread);
}

/*****************************************************************************
 * Public API
 *****************************************************************************/

HTTP_Response* HTTP_get(const char* url) {
	return execute_curl(url, NULL, NULL, NULL, 0);
}

HTTP_Response* HTTP_getWithHeaders(const char* url, const char* const* headers, int header_count) {
	return execute_curl(url, NULL, NULL, headers, header_count);
}

HTTP_Response* HTTP_post(const char* url, const char* post_data, const char* content_type) {
	return execute_curl(url, post_data, content_type, NULL, 0);
}

void HTTP_getAsync(const char* url, HTTP_Callback callback, void* userdata) {
	start_async_request(url, NULL, NULL, callback, userdata);
}

void HTTP_postAsync(const char* url, const char* post_data, const char* content_type,
					HTTP_Callback callback, void* userdata) {
	start_async_request(url, post_data, content_type, callback, userdata);
}

void HTTP_freeResponse(HTTP_Response* response) {
	if (!response)
		return;
	free(response->data);
	free(response->error);
	free(response);
}

char* HTTP_urlEncode(const char* str) {
	if (!str)
		return NULL;
	// worst case every byte becomes %XX; urlEncode stops 4 bytes short of the end
	size_t size = strlen(str) * 3 + 4;
	char* encoded = malloc(size);
	if (encoded)
		urlEncode(str, encoded, size);
	return encoded;
}

void HTTP_getUserAgent(char* buffer, size_t buffer_size) {
	HTTP_formatUserAgent(buffer, buffer_size, BUILD_VERSION, PLATFORM, ua_core_name, ua_core_version);
}

void HTTP_setUserAgentCore(const char* name, const char* version) {
	snprintf(ua_core_name, sizeof(ua_core_name), "%s", name ? name : "");
	snprintf(ua_core_version, sizeof(ua_core_version), "%s", version ? version : "");
}
