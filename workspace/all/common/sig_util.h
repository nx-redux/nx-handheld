#ifndef SIG_UTIL_H
#define SIG_UTIL_H

// Consistent daemon signal setup (sigaction without SA_RESTART so blocking
// poll/select/read calls wake with EINTR on shutdown). Header-only, no SDL.

#include <signal.h>
#include <stddef.h>
#include <string.h>

enum {
	SIG_TERM_RESPECT_NOHUP = 1 << 0, // install handler on SIGHUP unless inherited SIG_IGN
	SIG_TERM_IGNORE_HUP = 1 << 1,	 // explicitly ignore SIGHUP
	SIG_TERM_IGNORE_PIPE = 1 << 2,	 // explicitly ignore SIGPIPE
	SIG_TERM_MASK_ALL = 1 << 3,		 // mask all signals during handler execution
};

static inline void sig_term_set(sigset_t* out) {
	if (!out)
		return;
	sigemptyset(out);
	sigaddset(out, SIGTERM);
	sigaddset(out, SIGINT);
	sigaddset(out, SIGHUP);
}

static inline void sig_install_term(void (*handler)(int), int flags) {
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	if (flags & SIG_TERM_MASK_ALL)
		sigfillset(&sa.sa_mask);
	else
		sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;

	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	if (flags & SIG_TERM_IGNORE_HUP) {
		struct sigaction ign;
		memset(&ign, 0, sizeof(ign));
		ign.sa_handler = SIG_IGN;
		sigemptyset(&ign.sa_mask);
		sigaction(SIGHUP, &ign, NULL);
	} else if (flags & SIG_TERM_RESPECT_NOHUP) {
		struct sigaction cur;
		if (sigaction(SIGHUP, NULL, &cur) == 0 && cur.sa_handler != SIG_IGN)
			sigaction(SIGHUP, &sa, NULL);
	}

	if (flags & SIG_TERM_IGNORE_PIPE)
		signal(SIGPIPE, SIG_IGN);
}

#endif // SIG_UTIL_H
