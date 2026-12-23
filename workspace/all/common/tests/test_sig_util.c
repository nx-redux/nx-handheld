// Host test for sig_util.h (sig_install_term + sig_term_set).
#include <assert.h>
#include <signal.h>
#include <stdio.h>

#include "../sig_util.h"

static volatile sig_atomic_t got_sig = 0;

static void on_sig(int sig) {
	got_sig = sig;
}

int main(void) {
	sigset_t set;
	sig_term_set(&set);
	assert(sigismember(&set, SIGTERM) == 1);
	assert(sigismember(&set, SIGINT) == 1);
	assert(sigismember(&set, SIGHUP) == 1);

	sig_install_term(on_sig, SIG_TERM_IGNORE_HUP | SIG_TERM_IGNORE_PIPE);
	got_sig = 0;
	assert(raise(SIGTERM) == 0);
	assert(got_sig == SIGTERM);

	got_sig = 0;
	assert(raise(SIGINT) == 0);
	assert(got_sig == SIGINT);

	// SIGHUP ignored when SIG_TERM_IGNORE_HUP is set
	got_sig = 0;
	assert(raise(SIGHUP) == 0);
	assert(got_sig == 0);

	// SIG_TERM_RESPECT_NOHUP preserves SIG_IGN on SIGHUP
	sig_install_term(on_sig, SIG_TERM_RESPECT_NOHUP);
	got_sig = 0;
	assert(raise(SIGHUP) == 0);
	assert(got_sig == 0);

	// When SIGHUP is default, SIG_TERM_RESPECT_NOHUP installs handler
	signal(SIGHUP, SIG_DFL);
	sig_install_term(on_sig, SIG_TERM_RESPECT_NOHUP);
	got_sig = 0;
	assert(raise(SIGHUP) == 0);
	assert(got_sig == SIGHUP);

	printf("test_sig_util: OK\n");
	return 0;
}
