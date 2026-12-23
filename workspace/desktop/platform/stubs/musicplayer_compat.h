// Desktop build of the Music Player (UI and in-process owner): glibc names macOS lacks,
// force-included (-include) after nx_desktop.h into those sources only.
#ifndef NX_DESKTOP_MUSICPLAYER_COMPAT_H
#define NX_DESKTOP_MUSICPLAYER_COMPAT_H

#include <pthread.h>
#include <sys/stat.h>
#include <time.h>

// struct stat's nanosecond mtime (podcast_store.c)
#define st_mtim st_mtimespec

// player_device.c's bounded lock in the audio callback; desktop_music.c implements it with a
// trylock poll up to the CLOCK_REALTIME deadline
int desktop_pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline);
#define pthread_mutex_timedlock(mutex, deadline) desktop_pthread_mutex_timedlock(mutex, deadline)

#endif
