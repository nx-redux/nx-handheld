#ifndef __PLAYER_H__
#define __PLAYER_H__

#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include "music_format.h"
typedef struct SDL_Surface SDL_Surface;

// Player states
typedef enum {
	PLAYER_STATE_STOPPED = 0,
	PLAYER_STATE_PLAYING,
	PLAYER_STATE_PAUSED
} PlayerState;

// Track metadata
typedef struct {
	char title[256];
	char artist[256];
	char album[256];
	int duration_ms; // Total duration in milliseconds
	int sample_rate;
	int channels;
	int bitrate;
} TrackInfo;

// Waveform overview data
#define WAVEFORM_BARS 128 // Number of bars in waveform display
typedef struct {
	float bars[WAVEFORM_BARS]; // Amplitude values 0.0-1.0 for each bar
	int bar_count;
	bool valid;
} WaveformData;

// Coherent copied state for clients that may outlive the Music Player UI.
// The snapshot contains no pointers into the decoder or SDL state.
typedef struct {
	PlayerState state;
	AudioFormat format;
	char current_file[512];
	TrackInfo track_info;
	int position_ms;
	float volume;
	bool repeat;
	float playback_speed;
	int source_sample_rate;
	int output_sample_rate;
	bool audio_open;
	bool stream_eof;
} PlayerSnapshot;

// Streaming decoder state (holds any decoder type)
typedef struct {
	AudioFormat format;
	void* decoder; // drmp3*, drwav*, drflac*, stb_vorbis*, OggOpusFile*, M4ADecoder* or AACFileDecoder*
	int source_sample_rate;
	int source_channels;
	int64_t total_frames;
	int64_t current_frame;
	void* mp3_seek_points;
} StreamDecoder;

// Circular buffer for streaming playback
#define STREAM_BUFFER_FRAMES (44100 * 3) // ~3 seconds at 44.1kHz stereo (~500KB)
typedef struct {
	int16_t* buffer;  // Stereo interleaved samples
	size_t capacity;  // Total frames capacity
	size_t write_pos; // Write position (frames)
	size_t read_pos;  // Read position (frames)
	size_t available; // Frames available to read
	pthread_mutex_t mutex;
} CircularBuffer;

// Input frames the resampler can hold back on top of a chunk: its sinc filter
// lag plus the end-of-input flush (about 143 frames at best quality when
// upsampling; downsampling holds back more, but max_in caps the chunk there).
#define PLAYER_RESAMPLE_LAG_FRAMES 256

// Source frames to decode next so that the chunk, the carried-over leftover and
// the filter lag, resampled at ratio, still fit in out_cap output frames. Then
// the resampler takes the whole chunk every time and the leftover cannot grow.
// Never 0: the decode thread treats an empty read as end of file.
static inline size_t Player_resampleInputBudget(size_t max_in, size_t out_cap, double ratio, size_t leftover) {
	double fit = (double)out_cap / ratio - PLAYER_RESAMPLE_LAG_FRAMES - (double)leftover;
	if (fit < 1.0)
		return 1;
	return fit < (double)max_in ? (size_t)fit : max_in;
}

// Player context
typedef struct {
	// State
	PlayerState state;
	AudioFormat format;

	// Current track
	char current_file[512];
	TrackInfo track_info;

	// Album art
	SDL_Surface* album_art; // Cached album art surface (NULL if none)

	// Playback
	int position_ms;	  // Current position in milliseconds
	float volume;		  // 0.0 to 1.0
	bool repeat;		  // Loop current track
	float playback_speed; // Playback speed multiplier (0.5 - 2.0)

	// Audio buffer for visualization
	int16_t vis_buffer[2048]; // Stereo samples for FFT
	int vis_buffer_pos;
	pthread_mutex_t vis_mutex;

	// SDL Audio
	int audio_device;
	bool audio_initialized;

	// Streaming playback
	StreamDecoder stream_decoder;
	CircularBuffer stream_buffer;
	void* resampler; // SRC_STATE* for libsamplerate
	pthread_t stream_thread;
	bool stream_running;
	bool stream_seeking;	   // Flag when seek is requested
	int64_t seek_target_frame; // Target frame for seeking
	bool use_streaming;		   // True if using streaming mode
	bool stream_eof;		   // True when decoder has reached end of file

	// Resampler leftover buffer (for unconsumed input frames)
	int16_t* resample_leftover;
	size_t resample_leftover_count;
	size_t resample_leftover_capacity;

	// Threading
	pthread_mutex_t mutex;
} PlayerContext;

// Initialize decoder/state ownership without opening an SDL audio device.
int Player_coreInit(void);

// Open, close, or reopen only Music's SDL audio device. These device and
// transport operations have single-owner/control-thread semantics; concurrent
// clients use Player_getSnapshot for read-only state. Closing preserves the
// loaded core and transport intent for a later reopen.
int Player_openAudioDevice(void);
void Player_closeAudioDevice(void);
int Player_reopenAudioDevice(void);

// Cleanup the player
void Player_quit(void);

// Load a file (does not start playing)
int Player_load(const char* filepath);
// Open a file's decoder without touching the loaded track. Returns 0 and fills
// *out, which goes to Player_loadOpened, or -1 when the file cannot be played.
int Player_open(const char* filepath, StreamDecoder* out);
// Player_load with the decoder Player_open returned for the same file. Takes
// ownership of *opened, on failure too.
int Player_loadOpened(const char* filepath, StreamDecoder* opened);

// Start/resume playback
int Player_play(void);

// Pause playback
void Player_pause(void);

// Stop playback and unload
void Player_stop(void);

// Toggle play/pause
void Player_togglePause(void);

// Seek to position (in milliseconds)
void Player_seek(int position_ms);

// Check if a seek operation is still in progress (for resume flow)
bool Player_resume(void);

// Set volume (0.0 to 1.0)
void Player_setVolume(float volume);

// Copy all client-visible playback state while holding the engine lock.
int Player_getSnapshot(PlayerSnapshot* snapshot);

// Get current state
PlayerState Player_getState(void);

// Get current position in milliseconds
int Player_getPosition(void);

// Get track duration in milliseconds
int Player_getDuration(void);

// Rate the audio device is actually opened at
int Player_getOutputSampleRate(void);

// Get visualization buffer (for spectrum analyzer)
// Returns number of samples copied
int Player_getVisBuffer(int16_t* buffer, int max_samples);

// Get album art surface (NULL if no album art available)
SDL_Surface* Player_getAlbumArt(void);

// Set playback speed (0.5 to 2.0, default 1.0)
void Player_setPlaybackSpeed(float speed);

// Set whether the current track repeats at EOF
void Player_setRepeat(bool repeat);

// Check if a file format is supported
AudioFormat Player_detectFormat(const char* filepath);

// Update player (call this in main loop)
void Player_update(void);

// Resume/pause audio device (used by radio module)
void Player_resumeAudio(void);
void Player_pauseAudio(void);

// Reset audio device to default 48000 Hz sample rate (for radio use)
void Player_resetSampleRate(void);

// Set audio device to specific sample rate
void Player_setSampleRate(int sample_rate);

// USB HID input events (for USB earphone buttons)
typedef enum {
	USB_HID_EVENT_NONE = 0,
	USB_HID_EVENT_VOLUME_UP,
	USB_HID_EVENT_VOLUME_DOWN,
	USB_HID_EVENT_NEXT_TRACK,
	USB_HID_EVENT_PLAY_PAUSE,
	USB_HID_EVENT_PREV_TRACK
} USBHIDEvent;

// Poll for USB HID events (call in main loop)
USBHIDEvent Player_pollUSBHID(void);

#endif
