// Shared between musicplayerd.c and the daemon_*.c files it is made of.
#ifndef __DAEMON_INTERNAL_H__
#define __DAEMON_INTERNAL_H__

#include "music_service_protocol.h"
#include "player.h"
#include "playlist.h"
#include "resume.h"
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

#define WAKE_ROUTE_DEADLINE_MS 5000

typedef enum {
	IDLE_PLAYING,
	IDLE_PAUSED,
	IDLE_STOPPED
} IdleClass;

// musicplayerd.c
extern volatile sig_atomic_t quit;
extern bool eof_advanced;
extern MusicSource active_source;
extern int podcast_feed_index;
extern int podcast_episode_index;
extern bool podcast_waiting_for_seek;
extern int64_t local_last_resume_ms;
extern bool radio_paused;
extern ResumeTransportState podcast_resume_transport;
extern char service_error[MUSIC_SERVICE_MAX_ERROR];
int64_t now_ms(void);
int save_podcast_progress(void);
void stop_active_source(void);
int load_podcast(const MusicPodcastLoadRequest* request, bool autoplay);

// daemon_artwork.c
extern char artwork_path[MUSIC_SERVICE_MAX_PATH];
void cleanup_owned_artwork(void);
void update_artwork(const PlayerSnapshot* snapshot);

// daemon_queue_resume.c
extern PlaylistContext queue;
extern bool shuffle_enabled;
extern int shuffle_history_count;
extern int queue_kind;
extern char queue_path[MUSIC_SERVICE_MAX_PATH];
void clear_queue_identity(void);
void save_resume_state(void);
void attempt_restore(void);
int load_path(const MusicLoadRequest* request);
int load_playlist(const MusicPlaylistLoadRequest* request);
int select_index(int index);
int advance(int direction);

// daemon_power.c
extern bool sleeping;
extern bool wake_pending;
extern int64_t wake_deadline_ms;
extern bool wake_failed;
extern int64_t idle_since_ms;
void clear_sleep_resume_intent(void);
int enter_sleep(void);
int wake_from_sleep(void);
IdleClass idle_class(void);
void check_idle_exit(void);

#endif // __DAEMON_INTERNAL_H__
