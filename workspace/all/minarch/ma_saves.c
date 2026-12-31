#include "ma_internal.h"
#include "utils.h"
#include "config.h"
#include "ma_saves.h"
#include "ma_save_paths.h"
#include "ma_save_write.h"
#include "ma_save_settle.h"
#include "ma_state_read.h"
#include "notification.h"
#include "nx_libretro.h"
#include "ra_integration.h"
#include <SDL2/SDL_image.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include "ma_core.h"
#include "ma_rewind.h"
#include "ma_emutime.h"
#include "streams/rzip_stream.h"

// Where a save that could not be read is copied before the game writes over it.
// Outside Saves/, which Device Sync carries to the other device.
#define SAVE_BACKUP_PATH USERDATA_PATH "/save-backup"

// filename must be a MAX_PATH-sized buffer
static void formatSavePath(char* work_name, char* filename, const char* suffix) {
	SavePaths_stripExtension(work_name);
	snprintf(filename, MAX_PATH, "%s/%s%s", core.saves_dir, work_name, suffix);
}

static void SRAM_getPath(char* filename) {
	char work_name[MAX_PATH];

	if (CFG_getSaveFormat() == SAVE_FORMAT_SRM || CFG_getSaveFormat() == SAVE_FORMAT_SRM_UNCOMPRESSED) {
		strcpy(work_name, game.alt_name);
		formatSavePath(work_name, filename, ".srm");
	} else if (CFG_getSaveFormat() == SAVE_FORMAT_GEN) {
		strcpy(work_name, game.alt_name);
		formatSavePath(work_name, filename, ".sav");
	} else {
		snprintf(filename, MAX_PATH, "%s/%s.sav", core.saves_dir, game.alt_name);
	}
}

static uint64_t fnv1a_64(const void* data, size_t size) {
	const uint8_t* p = (const uint8_t*)data;
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < size; i++) {
		h ^= p[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static bool sram_saved_valid = false;
static uint64_t sram_saved_hash = 0;
static size_t sram_saved_size = 0;
static int sram_saved_format = -1;

// Whether the save file already holds this content in this format.
static bool SRAM_onCard(uint64_t hash, size_t size, int fmt) {
	return sram_saved_valid && sram_saved_size == size &&
		   sram_saved_hash == hash && sram_saved_format == fmt;
}

static void SRAM_setSaved(uint64_t hash, size_t size, int fmt) {
	sram_saved_hash = hash;
	sram_saved_size = size;
	sram_saved_format = fmt;
	sram_saved_valid = true;
}

static bool rtc_saved_valid = false;
static uint64_t rtc_saved_hash = 0;
static size_t rtc_saved_size = 0;

// Whether the save file starts with rzipstream's "#RZIPv" magic (a compressed .srm).
static bool SRAM_fileIsCompressed(const char* filename) {
	char magic[6] = {0};
	FILE* f = fopen(filename, "rb");
	if (!f)
		return false;
	size_t n = fread(magic, 1, sizeof(magic), f);
	fclose(f);
	return n == sizeof(magic) && memcmp(magic, "#RZIPv", sizeof(magic)) == 0;
}

// The next SRAM_write may replace the file, so its copy is made on load.
static void SRAM_keepDamaged(const char* filename) {
	if (!prefixMatch(SDCARD_PATH "/", core.saves_dir))
		return; // a netplay client's copy of the host's save
	const char* tag = strrchr(core.saves_dir, '/') + 1;
	if (SaveWrite_keepCopy(filename, SAVE_BACKUP_PATH, tag))
		LOG_info("Kept a copy of the unreadable save in %s/%s\n", SAVE_BACKUP_PATH, tag);
	else
		LOG_error("Could not copy the unreadable save: %s (%s)\n", filename, strerror(errno));
}

// NULL when the core has no save RAM, or none yet: PicoDrive reports a size of 0
// until the game has written something to it.
static void* SRAM_get(size_t* size) {
	*size = core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
	return *size ? core.get_memory_data(RETRO_MEMORY_SAVE_RAM) : NULL;
}

// Hashing the save RAM every frame would cost more than the delay it saves.
#define SAVE_FLUSH_CHECK_MS 2000

static SaveSettle sram_settle;

// The background write. Between pthread_create and pthread_join the worker owns
// everything but `done`; it reads nothing else, as the core keeps running.
static struct {
	char path[MAX_PATH];
	void* data; // a copy of the save RAM
	size_t size;
	uint64_t hash;
	int fmt;
	int ok;
	int error; // errno of a failed write
	SDL_atomic_t done;
} sram_job;
static pthread_t sram_job_thread;
static bool sram_job_running = false; // main thread only

static void* SRAM_jobMain(void* arg) {
	(void)arg;
	PWR_pinHelperThread(); // minarch_cpu_affinity=big -> SLOW set (no-op otherwise)
	// srm is compressed; the other formats are raw
	sram_job.ok = SaveWrite_file(sram_job.path, sram_job.data, sram_job.size, sram_job.fmt == SAVE_FORMAT_SRM);
	sram_job.error = errno;
	if (sram_job.ok) {
		// The rename itself to the card too (best effort: not every file system
		// syncs a folder). Not sync(), which would also flush everybody else's
		// writes and stall the running game.
		char* slash = strrchr(sram_job.path, '/');
		*slash = '\0';
		int fd = open(sram_job.path, O_RDONLY);
		*slash = '/';
		if (fd >= 0) {
			fsync(fd);
			close(fd);
		}
	}
	SDL_AtomicSet(&sram_job.done, 1);
	return NULL;
}

// Waits for a running background write and records its result.
static void SRAM_finishJob(void) {
	if (!sram_job_running)
		return;
	pthread_join(sram_job_thread, NULL);
	sram_job_running = false;
	free(sram_job.data);
	sram_job.data = NULL;
	if (sram_job.ok) {
		SRAM_setSaved(sram_job.hash, sram_job.size, sram_job.fmt);
		LOG_info("Game save written: %s\n", sram_job.path);
	} else {
		SaveSettle_failed(&sram_settle, sram_job.hash);
		LOG_error("Error writing SRAM data to file: %s (%s)\n", sram_job.path, strerror(sram_job.error));
	}
}

static bool SRAM_startJob(const void* sram, size_t size, uint64_t hash, int fmt) {
	sram_job.data = malloc(size);
	if (!sram_job.data)
		return false;
	memcpy(sram_job.data, sram, size);
	SRAM_getPath(sram_job.path);
	sram_job.size = size;
	sram_job.hash = hash;
	sram_job.fmt = fmt;
	SDL_AtomicSet(&sram_job.done, 0);
	if (pthread_create(&sram_job_thread, NULL, SRAM_jobMain, NULL) != 0) {
		free(sram_job.data);
		sram_job.data = NULL;
		return false;
	}
	sram_job_running = true;
	return true;
}

uint64_t SRAM_hash(void) {
	size_t size;
	void* sram = SRAM_get(&size);
	return sram ? fnv1a_64(sram, size) : 0;
}

void SRAM_afterStateLoad(uint64_t before) {
	uint64_t hash = SRAM_hash();
	// a core whose states leave the save alone keeps the game's pending save pending
	if (hash != before)
		SaveSettle_rebase(&sram_settle, hash, SDL_GetTicks());
}

void SRAM_flushTick(void) {
	static uint32_t last_check = 0;
	uint32_t now = SDL_GetTicks();
	if (now - last_check < SAVE_FLUSH_CHECK_MS)
		return;
	SaveSettle_gap(&sram_settle, now - last_check, now);
	last_check = now;

	if (sram_job_running) {
		if (!SDL_AtomicGet(&sram_job.done))
			return;
		SRAM_finishJob();
	}
	// a netplay client plays on a temporary copy of the host's save
	if (core.game_lost || !prefixMatch(SDCARD_PATH "/", core.saves_dir))
		return;
	size_t size;
	void* sram = SRAM_get(&size);
	int fmt = CFG_getSaveFormat();
	// no save RAM is a baseline too, so one that appears later is the game's change
	uint64_t hash = sram ? fnv1a_64(sram, size) : 0;
	bool on_card = !sram || SRAM_onCard(hash, size, fmt); // nothing to write without one
	if (SaveSettle_due(&sram_settle, hash, now, on_card) &&
		!SRAM_startJob(sram, size, hash, fmt)) {
		SaveSettle_failed(&sram_settle, hash);
		LOG_error("Could not start writing the game save\n");
	}
}

void SRAM_read(void) {
	SRAM_finishJob();
	sram_settle = (SaveSettle){0}; // the loaded game starts from its own save
	sram_saved_valid = false;
	size_t sram_size = core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
	if (!sram_size)
		return;

	char filename[MAX_PATH];
	SRAM_getPath(filename);
	printf("sav path (read): %s\n", filename);

	void* sram = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
	if (!sram) {
		LOG_error("No SRAM to read the save into\n");
		return;
	}

	bool damaged;
	int64_t got = SaveWrite_load(filename, sram, sram_size, &damaged);
	if (damaged) {
		LOG_error("Error reading SRAM data from file: %s\n", filename);
		SRAM_keepDamaged(filename);
	}
	if (got < 0)
		return;

	// The format the file is in, not the setting: a file whose compression differs from what the setting
	// writes is recorded as no format, so the next SRAM_write converts it even with unchanged data.
	int fmt = CFG_getSaveFormat();
	bool as_set = SRAM_fileIsCompressed(filename) == (fmt == SAVE_FORMAT_SRM);
	SRAM_setSaved(fnv1a_64(sram, sram_size), sram_size, as_set ? fmt : -1);
}

void SRAM_write(void) {
	SRAM_finishJob(); // it writes the same .tmp file
	size_t sram_size;
	void* sram = SRAM_get(&sram_size);
	if (!sram)
		return;

	int fmt = CFG_getSaveFormat();
	uint64_t hash = fnv1a_64(sram, sram_size);
	if (SRAM_onCard(hash, sram_size, fmt))
		return;

	char filename[MAX_PATH];
	SRAM_getPath(filename);
	printf("sav path (write): %s\n", filename);

	// srm is compressed; the other formats are raw
	if (!SaveWrite_file(filename, sram, sram_size, fmt == SAVE_FORMAT_SRM)) {
		LOG_error("Error writing SRAM data to file: %s (%s)\n", filename, strerror(errno));
	} else {
		SRAM_setSaved(hash, sram_size, fmt);
	}
	sync();
}

///////////////////////////////////////

static void RTC_getPath(char* filename) {
	snprintf(filename, MAX_PATH, "%s/%s.rtc", core.saves_dir, game.alt_name);
}
void RTC_read(void) {
	rtc_saved_valid = false;
	size_t rtc_size = core.get_memory_size(RETRO_MEMORY_RTC);
	if (!rtc_size)
		return;

	char filename[MAX_PATH];
	RTC_getPath(filename);
	printf("rtc path (read): %s\n", filename);

	FILE* rtc_file = fopen(filename, "r");
	if (!rtc_file)
		return;

	void* rtc = core.get_memory_data(RETRO_MEMORY_RTC);

	if (!rtc || fread(rtc, 1, rtc_size, rtc_file) != rtc_size) {
		LOG_error("Error reading RTC data\n");
	} else {
		rtc_saved_hash = fnv1a_64(rtc, rtc_size);
		rtc_saved_size = rtc_size;
		rtc_saved_valid = true;
	}

	fclose(rtc_file);
}
void RTC_write(void) {
	size_t rtc_size = core.get_memory_size(RETRO_MEMORY_RTC);
	if (!rtc_size)
		return;

	void* rtc = core.get_memory_data(RETRO_MEMORY_RTC);
	if (!rtc)
		return;

	uint64_t hash = fnv1a_64(rtc, rtc_size);
	if (rtc_saved_valid && rtc_saved_size == rtc_size && rtc_saved_hash == hash)
		return;

	char filename[MAX_PATH];
	RTC_getPath(filename);
	printf("rtc path (write) size(%zu): %s\n", rtc_size, filename);

	if (!SaveWrite_file(filename, rtc, rtc_size, 0)) {
		LOG_error("Error writing RTC data to file: %s (%s)\n", filename, strerror(errno));
	} else {
		rtc_saved_hash = hash;
		rtc_saved_size = rtc_size;
		rtc_saved_valid = true;
	}

	sync();
}

///////////////////////////////////////

int state_slot = 0;

// filename must be a MAX_PATH-sized buffer; returns -1 if the path was
// truncated (it may then name a different slot)
int State_getSlotPath(int slot, char* filename) {
	return SavePaths_state(filename, MAX_PATH, core.states_dir, game.alt_name, CFG_getStateFormat(), slot);
}
// filename must be a MAX_PATH-sized buffer
static void State_getPath(char* filename) {
	State_getSlotPath(state_slot, filename);
}

static int64_t State_readRz(void* stream, void* buf, size_t len) {
	return rzipstream_read((rzipstream_t*)stream, buf, len);
}

// What the core said about the state it refused (State_refused)
static struct {
	bool trying;	   // inside core.unserialize
	bool resuming;	   // ...for the resume, not for a state picked in the menu
	bool never;		   // this state will never load
	bool older_save;   // a resume waits for the player's answer (State_isOlderSaveFound)
	bool answered;	   // ...which was to resume anyway
	SDL_atomic_t late; // a state that seemed to load did not, after all
	char reason[NX_STATE_REASON_MAX];
} refusal;

static bool netplay_layout = false;

void State_setNetplayLayout(bool on) {
	netplay_layout = on;
}
bool State_netplayLayout(void) {
	return netplay_layout;
}

// A resume the core refuses at load keeps its decompressed state here, so the
// retries from run_frame are only the core call (see State_resumePending)
static int keep_refused_state = 0;
static void* refused_state = NULL;
static size_t refused_data_size = 0;

// Always the whole state: cut to the size the core expects, one of another layout
// passes the core's size check and is read from the wrong places.
static bool State_unserialize(void* state, size_t size) {
	refusal.trying = true;
	refusal.never = false;
	bool ok = core.unserialize(state, size);
	if (!ok && !refused_state && strcmp(core.name, "fbneo") == 0) { // once, not on every retry
		// FBNeo has two layouts, with and without what netplay leaves out (EEPROMs, CPS3's
		// character RAM). The phone app saves the netplay one.
		State_setNetplayLayout(true);
		ok = core.unserialize(state, size);
		State_setNetplayLayout(false);
		core.serialize_size();	 // asking again ends its netplay mode (fixed clock)
		config.core.changed = 1; // which turned high scores off until it reads its options
	}
	refusal.trying = false;
	return ok;
}

// Slots whose state did not load, one bit each: the next save into one moves that file away first
static unsigned refused_slots;
static void markRefused(int slot, bool refused) {
	if (slot < 0)
		return;
	if (refused)
		refused_slots |= 1u << slot;
	else
		refused_slots &= ~(1u << slot);
}
static int loaded_slot = -1; // the last state that did load came from here

// Next to the unreadable saves, for putting back by hand: another version of the
// core, or the device that made it, can still load it
static bool State_keepRefused(const char* filename, char* kept, size_t size) {
	if (!SaveWrite_moveAside(filename, SAVE_BACKUP_PATH, core.tag, kept, size))
		return false;
	LOG_info("Moved the state that did not load to %s\n", kept);
	return true;
}

int State_read(void) { // from picoarch
	// Block load states in RetroAchievements hardcore mode
	if (RA_isHardcoreModeActive()) {
		Notification_push(NOTIFICATION_ACHIEVEMENT, "Load states disabled in Hardcore mode", NULL);
		return 0;
	}

	int success = 0;
	refusal.never = false;
	size_t state_size = core.serialize_size();
	if (!state_size)
		return 0;

	int was_ff = fast_forward;
	fast_forward = 0;

	char filename[MAX_PATH];
	State_getPath(filename);

	uint8_t rastate_header[RASTATE_HEADER_SIZE] = {0};

	rzipstream_t* state_rzfile = NULL;

	void* state = NULL;
	size_t data_size = 0;

	state_rzfile = rzipstream_open(filename, RETRO_VFS_FILE_ACCESS_READ);
	if (!state_rzfile) {
		if (state_slot != RESUME_SLOT_DEFAULT) { // the default state may not exist
			LOG_error("Error opening state file: %s (%s)\n", filename, strerror(errno));
		}
		goto error;
	}
	if (rzipstream_read(state_rzfile, rastate_header, RASTATE_HEADER_SIZE) < RASTATE_HEADER_SIZE) {
		LOG_error("Error reading rastate header from file: %s (%s)\n", filename, strerror(errno));
		goto error;
	}

	if (memcmp(rastate_header, "RASTATE", 7) != 0) {
		// This file only contains raw core state data
		rzipstream_rewind(state_rzfile);
	}
	// No need to parse the header any further
	// (we only need MEM section which will always be the first one)

	// read whole and passed at its own size; a core whose size is wrong at first (mgba: Wario
	// Land 4) refuses it now and gets it again from the retry once it runs
	state = State_readData(State_readRz, state_rzfile, state_size, State_memSize(rastate_header), &data_size);
	if (!state) {
		LOG_error("Error reading state data from file: %s (%s)\n", filename, strerror(errno));
		goto error;
	}

	if (!State_unserialize(state, data_size)) {
		LOG_error("Error restoring save state: %s\n", filename);
		markRefused(state_slot, true);
		if (keep_refused_state) {
			free(refused_state);
			refused_state = state;
			refused_data_size = data_size;
			state = NULL;
		}
		goto error;
	}
	success = 1;
	loaded_slot = state_slot;
	markRefused(state_slot, false);
	EmuTime_reset(); // the loaded state starts a new emulated timeline

error:
	if (state)
		free(state);
	if (state_rzfile)
		rzipstream_close(state_rzfile);
	fast_forward = was_ff;
	return success;
}

int State_write(void) { // from picoarch
	// Block save states in RetroAchievements hardcore mode
	if (RA_isHardcoreModeActive()) {
		Notification_push(NOTIFICATION_ACHIEVEMENT, "Save states disabled in Hardcore mode", NULL);
		return 0;
	}

	int success = 0;
	int was_ff = fast_forward;
	fast_forward = 0;

	size_t state_size;
	void* state = State_snapshot(core.serialize_size, core.serialize, &state_size);
	if (!state) {
		if (state_size)
			LOG_error("Error serializing save state\n");
		fast_forward = was_ff;
		return 0;
	}

	char filename[MAX_PATH];
	State_getPath(filename);
	char kept[MAX_PATH];
	bool moved = (refused_slots & (1u << state_slot)) && State_keepRefused(filename, kept, sizeof(kept));

	if (!SaveWrite_file(filename, state, state_size,
						CFG_getStateFormat() == STATE_FORMAT_SRM || CFG_getStateFormat() == STATE_FORMAT_SRM_EXTRADOT)) {
		LOG_error("Error writing state data to file: %s (%s)\n", filename, strerror(errno));
		if (moved)
			rename(kept, filename);
	} else {
		success = 1;
		markRefused(state_slot, false);
	}

	free(state);
	sync();
	fast_forward = was_ff;
	return success;
}

///////////////////////////////////////

// Keep the state from immediately before the last successful manual load in
// memory. Undo swaps this snapshot with the current state, so invoking it a
// second time returns to the state that was originally loaded.
static uint8_t* undo_state = NULL;
static size_t undo_state_size = 0;
static int undo_state_valid = 0;
static bool variable_size = false;

void State_setVariableSize(void) {
	variable_size = true;
}

static int State_captureUndo(void) {
	State_freeUndo(); // first: some states are tens of MB
	undo_state = State_snapshot(core.serialize_size, core.serialize, &undo_state_size);
	if (!undo_state && undo_state_size)
		LOG_error("Error serializing undo state\n");
	return undo_state != NULL;
}

int State_readWithUndo(void) {
	// Let State_read emit the standard Hardcore notification without doing
	// unnecessary serialization or replacing an existing undo snapshot.
	if (RA_isHardcoreModeActive())
		return State_read();

	int captured = State_captureUndo();
	int success = State_read();
	undo_state_valid = captured && success;
	return success;
}

int State_hasUndo(void) {
	if (RA_isHardcoreModeActive() || !undo_state_valid)
		return 0;

	// Some cores can change their serialized-state size at runtime. Once that
	// happens, the snapshot is no longer safe even if the size later changes
	// back to its previous value. A core whose states vary in size by design
	// checks them itself.
	if (!variable_size && undo_state_size != core.serialize_size()) {
		undo_state_valid = 0;
		return 0;
	}

	return 1;
}

int State_undoLoad(void) {
	// Undoing is another state load, so it follows the same Hardcore rule.
	if (RA_isHardcoreModeActive()) {
		LOG_info("Undo load blocked - hardcore mode active\n");
		Notification_push(NOTIFICATION_ACHIEVEMENT, "Load states disabled in Hardcore mode", NULL);
		return 0;
	}

	if (!State_hasUndo())
		return 0;

	int was_ff = fast_forward;
	fast_forward = 0;

	// Preserve the current state so another undo swaps back to it. If this
	// allocation or serialization fails, the first undo can still succeed, but
	// there will be no redo snapshot.
	size_t current_size;
	uint8_t* current_state = State_snapshot(core.serialize_size, core.serialize, &current_size);

	refusal.trying = true;
	int success = core.unserialize(undo_state, undo_state_size);
	refusal.trying = false;
	if (success)
		loaded_slot = -1; // a late failure is about no slot
	if (success && current_state) {
		free(undo_state);
		undo_state = current_state;
		undo_state_size = current_size;
	} else {
		if (!success)
			LOG_error("Error restoring undo state\n");
		free(current_state);
		undo_state_valid = 0;
	}

	fast_forward = was_ff;
	return success;
}

void State_invalidateUndo(void) {
	undo_state_valid = 0;
}

void State_freeUndo(void) {
	free(undo_state);
	undo_state = NULL;
	undo_state_size = 0;
	undo_state_valid = 0;
}

///////////////////////////////////////

int State_autosave(void) {
	int last_state_slot = state_slot;
	state_slot = AUTO_RESUME_SLOT;
	int saved = State_write();
	state_slot = last_state_slot;
	return saved;
}
// A resume the core refused before its first frame (mupen64plus-next only
// accepts states once its emulation thread runs): retried from run_frame,
// every frame with the state kept in memory, else every RESUME_RETRY_EVERY
// frames from the file
#define RESUME_RETRY_EVERY 10 // frames between attempts that read the file
#define RESUME_RETRY_MAX 30	  // ~5 s at 60 fps, then the game just starts fresh
#define RESUME_RETRY_MAX_FRAMES (RESUME_RETRY_EVERY * RESUME_RETRY_MAX)
static int pending_resume_slot = -1;
static int pending_resume_wait = 0;
static int pending_resume_tries = 0;

static int State_readSlot(int slot) {
	int last_state_slot = state_slot;
	state_slot = slot;
	int ok = State_read();
	state_slot = last_state_slot;
	if (ok)
		Rewind_on_state_change();
	return ok;
}

SDL_Surface* State_loadResumePreview(const char* rom_path, const char* tag_name) {
	// netplay starts from a clean boot (see main), and a client's slot
	// markers live in its isolated dir
	if (getenv("NETPLAY_ROLE") || getenv("NX_CORE_NETPLAY") || getenv("NETPLAY_SAVES_DIR"))
		return NULL;
	if (!exists(RESUME_SLOT_PATH))
		return NULL;
	int slot = getInt(RESUME_SLOT_PATH);
	if (slot < 0 || slot > AUTO_RESUME_SLOT)
		return NULL;
	// named like Menu_init's slot files: the m3u's name for a multi-disc game
	char m3u_path[MAX_PATH];
	const char* name = M3U_findForRom(rom_path, m3u_path, sizeof(m3u_path)) ? baseName(m3u_path) : baseName(rom_path);
	char resume_tag[MAX_PATH]; // the marker dir Menu_init uses (native PICO-8 apart from fake08)
	ROM_resumeTag(tag_name, resume_tag, sizeof(resume_tag));
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/.minui/%s/%s.%d.bmp", SHARED_USERDATA_PATH, resume_tag, name, slot);
	if (!exists(path))
		return NULL;
	SDL_Surface* image = IMG_Load(path); // a PNG despite the name
	if (!image)
		return NULL;
	SDL_Surface* converted = SDL_ConvertSurfaceFormat(image, SDL_PIXELFORMAT_ARGB8888, 0);
	SDL_FreeSurface(image);
	if (converted)
		SDL_SetSurfaceBlendMode(converted, SDL_BLENDMODE_NONE);
	return converted;
}

void State_cancelPendingResume(void) {
	free(refused_state);
	refused_state = NULL;
	pending_resume_slot = -1;
	refusal.older_save = false;
}

// The resume is given up: the game just started, or plays on from its start. Said
// whatever the "load state" notification setting, as nobody pressed Load.
static void State_resumeFailed(void) {
	char msg[NOTIFICATION_MAX_MESSAGE];
	const char* reason = State_refusalReason();
	snprintf(msg, sizeof(msg), "Resume failed - %s", reason ? reason : "started from the beginning");
	LOG_error("%s\n", msg);
	Notification_push(NOTIFICATION_NOTICE, msg, NULL);
	State_cancelPendingResume();
}

// Whether the game's save at path was written after the state being resumed
static bool State_isSaveNewer(const char* path) {
	char filename[MAX_PATH];
	struct stat state, save;
	State_getSlotPath(pending_resume_slot, filename);
	return path && stat(path, &save) == 0 && stat(filename, &state) == 0 && save.st_mtime > state.st_mtime;
}

bool State_refused(const struct nx_state_refused* why) {
	switch (why->why) {
	case NX_STATE_NEVER:
		snprintf(refusal.reason, sizeof(refusal.reason), "%s", why->reason ? why->reason : "");
		if (refusal.trying)
			refusal.never = true;
		else // from a running core, maybe on its own thread: the main loop says it
			SDL_AtomicSet(&refusal.late, 1);
		return true;
	case NX_STATE_OLDER_SAVE:
		if (!refusal.resuming || refusal.answered || !State_isSaveNewer(why->save_path))
			return false;
		refusal.older_save = true;
		return true;
	default:
		return false;
	}
}

const char* State_refusalReason(void) {
	return refusal.never && refusal.reason[0] ? refusal.reason : NULL;
}

bool State_isOlderSaveFound(void) {
	return refusal.older_save;
}

void State_answerOlderSave(bool resume) {
	refusal.older_save = false;
	refusal.answered = true;
	if (!resume) {
		markRefused(pending_resume_slot, false); // turned down by the player, not by the core
		State_cancelPendingResume();
	}
}

int State_resume(void) {
	if (!exists(RESUME_SLOT_PATH))
		return 0;

	int slot = getInt(RESUME_SLOT_PATH);
	unlink(RESUME_SLOT_PATH);
	if (slot < 0 || slot > AUTO_RESUME_SLOT)
		return 0; // corrupt slot file

	pending_resume_slot = slot;
	keep_refused_state = 1;
	refusal.resuming = true;
	refusal.never = false;
	int resumed = State_readSlot(slot);
	refusal.resuming = false;
	keep_refused_state = 0;
	if (resumed || RA_isHardcoreModeActive()) {
		State_cancelPendingResume();
		return resumed;
	}
	char filename[MAX_PATH];
	State_getSlotPath(slot, filename);
	if (!exists(filename)) {
		State_cancelPendingResume();
		return 0;
	}
	markRefused(slot, true);
	if (refusal.never) {
		State_resumeFailed();
		return 0;
	}
	pending_resume_wait = RESUME_RETRY_EVERY;
	pending_resume_tries = 0;
	LOG_info("Resume state not accepted yet, retrying once the core runs\n");
	return 0;
}

bool State_resumeReplacesSave(void) {
	if (!prefixMatch(SDCARD_PATH "/", core.saves_dir))
		return false; // a netplay client's copy of the host's save
	size_t sram_size = core.get_memory_size(RETRO_MEMORY_SAVE_RAM);
	void* sram = sram_size ? core.get_memory_data(RETRO_MEMORY_SAVE_RAM) : NULL;
	if (!sram)
		return false;
	return SavePaths_resumeReplacesSave(sram_saved_valid, sram_saved_size, sram_saved_hash, sram_size, fnv1a_64(sram, sram_size));
}

void State_startFromSave(void) {
	Core_reset(); // first: a reset keeps the save memory, which still holds the state's save
	SRAM_read();
	RTC_read();
}

int State_isResumePending(void) {
	return pending_resume_slot >= 0;
}

void State_resumePending(void) {
	if (SDL_AtomicSet(&refusal.late, 0)) {
		char msg[NOTIFICATION_MAX_MESSAGE];
		snprintf(msg, sizeof(msg), "Load failed - %s", refusal.reason);
		LOG_error("%s\n", msg);
		Notification_push(NOTIFICATION_NOTICE, msg, NULL);
		markRefused(loaded_slot, true);
	}
	if (pending_resume_slot < 0 || refusal.older_save)
		return;

	bool loaded;
	int tries_max;
	refusal.resuming = true;
	if (refused_state) {
		tries_max = RESUME_RETRY_MAX_FRAMES;
		loaded = State_unserialize(refused_state, refused_data_size);
		if (loaded) {
			EmuTime_reset(); // the loaded state starts a new emulated timeline
			Rewind_on_state_change();
			loaded_slot = pending_resume_slot;
			markRefused(pending_resume_slot, false);
		}
	} else {
		if (--pending_resume_wait > 0) {
			refusal.resuming = false;
			return;
		}
		tries_max = RESUME_RETRY_MAX;
		pending_resume_wait = RESUME_RETRY_EVERY;
		loaded = State_readSlot(pending_resume_slot);
	}
	refusal.resuming = false;

	if (loaded)
		State_cancelPendingResume();
	else if (!refusal.older_save && (refusal.never || ++pending_resume_tries >= tries_max))
		State_resumeFailed();
}
