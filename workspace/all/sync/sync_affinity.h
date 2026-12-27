// Starting rsync off the small cores (sync_engine.c's daemon, sync_client.c's
// client). Include after defining _GNU_SOURCE (cpu_set_t).
#ifndef SYNC_AFFINITY_H
#define SYNC_AFFINITY_H

#include <pthread.h>
#include <sched.h>
#include <stdbool.h>

// A child inherits the affinity of the thread that starts it, and main pins the
// app to the small cores: lift that around starting rsync, which may run on any.
#ifdef __linux__
static inline bool unpin_thread(cpu_set_t* pinned) {
	if (pthread_getaffinity_np(pthread_self(), sizeof(*pinned), pinned) != 0)
		return false;
	cpu_set_t all;
	CPU_ZERO(&all);
	for (int i = 0; i < CPU_SETSIZE; i++)
		CPU_SET(i, &all);
	return pthread_setaffinity_np(pthread_self(), sizeof(all), &all) == 0;
}

static inline void repin_thread(const cpu_set_t* pinned) {
	pthread_setaffinity_np(pthread_self(), sizeof(*pinned), pinned);
}
#else
typedef int cpu_set_t;
static inline bool unpin_thread(cpu_set_t* pinned) {
	(void)pinned;
	return false;
}
static inline void repin_thread(const cpu_set_t* pinned) {
	(void)pinned;
}
#endif

#endif
