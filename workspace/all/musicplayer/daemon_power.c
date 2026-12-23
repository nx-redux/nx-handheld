// Sleep and wake of the playback owner, and its exit when idle.
#include "daemon_internal.h"
#include "music_service_server.h"
#include "podcast.h"
#include "radio.h"
#include "api.h"
#include <string.h>
#include <unistd.h>

/* Idle self-exit: the owner is the only thing keeping music state alive,
 * so it releases the core when nothing plays and no client is attached. A
 * stopped or empty owner exits sooner than a paused session a user resumes. */
#define MUSIC_IDLE_EXIT_STOPPED_MS 180000
#define MUSIC_IDLE_EXIT_PAUSED_MS 300000

bool sleeping = false;
bool wake_pending = false;
static bool sleep_resume_intent;
static bool sleep_audio_open;
static MusicSource sleep_source;
static char sleep_radio_url[MUSIC_SERVICE_MAX_PATH];
int64_t wake_deadline_ms = 0;
bool wake_failed = false;
int64_t idle_since_ms = 0;
static int last_idle_class = -1;

void clear_sleep_resume_intent(void) {
	wake_pending = false;
	sleep_resume_intent = false;
	sleep_audio_open = false;
	sleep_source = MUSIC_SOURCE_NONE;
	sleep_radio_url[0] = '\0';
	wake_deadline_ms = 0;
	wake_failed = false;
}

int enter_sleep(void) {
	if (sleeping)
		return MUSIC_STATUS_OK;
	PlayerSnapshot snapshot;
	sleep_source = active_source;
	sleep_resume_intent = false;
	sleep_audio_open = false;
	sleep_radio_url[0] = '\0';
	if (Player_getSnapshot(&snapshot) == 0) {
		sleep_resume_intent = snapshot.state == PLAYER_STATE_PLAYING;
		sleep_audio_open = snapshot.audio_open;
	}
	if (active_source == MUSIC_SOURCE_RADIO) {
		RadioState radio_state = Radio_getState();
		sleep_resume_intent = radio_state == RADIO_STATE_CONNECTING ||
							  radio_state == RADIO_STATE_BUFFERING || radio_state == RADIO_STATE_PLAYING;
	}
	save_resume_state();
	/* On the card before the audio close below, which can outlast the caller's
	 * wait and leave the device suspended with the save still held. */
	Resume_flush();
	if (active_source == MUSIC_SOURCE_PODCAST) {
		save_podcast_progress();
		if (podcast_waiting_for_seek)
			podcast_resume_transport = RESUME_TRANSPORT_STOPPED;
	} else if (active_source == MUSIC_SOURCE_RADIO)
		strncpy(sleep_radio_url, Radio_getCurrentUrl(), sizeof(sleep_radio_url) - 1);
	if (active_source == MUSIC_SOURCE_RADIO)
		Radio_stop();
	Player_closeAudioDevice();
	sleeping = true;
	wake_pending = false;
	wake_deadline_ms = 0;
	wake_failed = false;
	return MUSIC_STATUS_OK;
}

int wake_from_sleep(void) {
	if (!sleeping)
		return MUSIC_STATUS_OK;
	bool needs_audio = sleep_audio_open || sleep_resume_intent;
	if (!needs_audio) {
		sleeping = false;
		wake_pending = false;
		wake_deadline_ms = 0;
		wake_failed = false;
		return MUSIC_STATUS_OK;
	}
	if (wake_deadline_ms == 0)
		wake_deadline_ms = now_ms() + WAKE_ROUTE_DEADLINE_MS;
	if (now_ms() >= wake_deadline_ms)
		return MUSIC_STATUS_UNAVAILABLE;
	if (access("/tmp/nx_audio_sink", R_OK) != 0)
		return MUSIC_STATUS_UNAVAILABLE;
	if (Player_openAudioDevice() != 0)
		return MUSIC_STATUS_UNAVAILABLE;
	if (sleep_source == MUSIC_SOURCE_RADIO && sleep_resume_intent && sleep_radio_url[0]) {
		if (Radio_play(sleep_radio_url) != 0)
			return MUSIC_STATUS_UNAVAILABLE;
	}
	sleeping = false;
	wake_pending = false;
	wake_deadline_ms = 0;
	wake_failed = false;
	return MUSIC_STATUS_OK;
}

IdleClass idle_class(void) {
	if (active_source == MUSIC_SOURCE_NONE)
		return IDLE_STOPPED;
	if (active_source == MUSIC_SOURCE_RADIO) {
		if (radio_paused)
			return IDLE_PAUSED;
		RadioState radio_state = Radio_getState();
		if (radio_state == RADIO_STATE_CONNECTING || radio_state == RADIO_STATE_BUFFERING ||
			radio_state == RADIO_STATE_PLAYING)
			return IDLE_PLAYING;
		return IDLE_STOPPED;
	}
	if (active_source == MUSIC_SOURCE_PODCAST && podcast_waiting_for_seek) {
		/* The seek has not landed yet; classify by the intent it will resume to. */
		if (podcast_resume_transport == RESUME_TRANSPORT_PLAYING)
			return IDLE_PLAYING;
		if (podcast_resume_transport == RESUME_TRANSPORT_PAUSED)
			return IDLE_PAUSED;
		return IDLE_STOPPED;
	}
	PlayerState state = Player_getState();
	if (state == PLAYER_STATE_PLAYING)
		return IDLE_PLAYING;
	if (state == PLAYER_STATE_PAUSED)
		return IDLE_PAUSED;
	return IDLE_STOPPED;
}

void check_idle_exit(void) {
#ifdef NX_DESKTOP
	/* The in-process owner lives exactly as long as the UI process. */
	return;
#endif
	int64_t now = now_ms();
	IdleClass klass = idle_class();
	if ((int)klass != last_idle_class) {
		last_idle_class = (int)klass;
		idle_since_ms = now;
	}
	/* A sleep/wake pair must find the owner alive, and an attached client
	 * (the open app) is an owner still in use. */
	if (sleeping || wake_pending)
		return;
	if (MusicServiceServer_clientCount() > 0)
		return;
	if (klass == IDLE_PLAYING)
		return;
	int64_t limit = klass == IDLE_PAUSED ? MUSIC_IDLE_EXIT_PAUSED_MS : MUSIC_IDLE_EXIT_STOPPED_MS;
	if (now - idle_since_ms >= limit) {
		LOG_info("idle for %llds while %s, exiting\n", (long long)((now - idle_since_ms) / 1000),
				 klass == IDLE_PAUSED ? "paused" : "stopped");
		quit = 1;
	}
}
