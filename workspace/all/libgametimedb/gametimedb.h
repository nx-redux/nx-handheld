#ifndef __gametime_db_h__
#define __gametime_db_h__

#include <sqlite3.h>
#include <stdbool.h>

typedef struct ROM ROM;
typedef struct PlayActivity PlayActivity;
typedef struct PlayActivities PlayActivities;

struct ROM {
	int id;
	char* type;
	char* name;
	char* file_path;
	char* image_path;
};
struct PlayActivity {
	ROM* rom;
	int play_count;
	int play_time_total;
	int play_time_average;
	char* first_played_at;
	char* last_played_at;
};
struct PlayActivities {
	PlayActivity** play_activity;
	int count;
	int play_time_total;
};

sqlite3* play_activity_db_open(void);
void play_activity_db_close(sqlite3* ctx);
void free_play_activities(PlayActivities* pa_ptr);

// Main interface functions for read access
PlayActivities* play_activity_find_all(void);

// Main interface functions for write access
// PortMaster's launcher (Roms/Ports/…Portmaster.sh, Tools/PortMaster.pak) isn't a game: never timed, and its older
// rows are left out of every list and total (an SQL condition on the `rom` table's file_path).
#define GAMETIME_NOT_EXCLUDED_SQL \
	"(lower(rom.file_path) NOT LIKE '%portmaster.sh' AND lower(rom.file_path) NOT LIKE '%portmaster.pak%')"
bool play_activity_is_excluded(const char* rom_file_path);
void play_activity_start(char* rom_file_path);
void play_activity_resume(void);
void play_activity_stop(char* rom_file_path);
void play_activity_stop_all(void);
void play_activity_delete(int rom_id);
void play_activity_list_all(void);

// Per game (one row per rom.file_path): the total play time and the last play, (file_path, seconds, last), only games
// with a total above 0. Open sessions (play_time NULL: the game that was running when nextui restarted) are counted
// the way play_activity_stop_all() will close them -- now - created_at, updated "now", and dropped when outside
// 0..24 h (its MAX_PLAUSIBLE_PLAY_TIME DELETE) -- since nextui's backgrounded `gametimectl stop_all` may not have run
// yet when a reader loads. GameInfo and Home's shelves both read it, so their totals never drift apart.
#define GAMETIME_SQL_NOW "CAST(strftime('%s', 'now') AS INTEGER)"
#define GAMETIME_SQL_OPEN_OK \
	"(" GAMETIME_SQL_NOW " - pa.created_at BETWEEN 0 AND 86400)"
#define GAMETIME_TOTALS_SQL                                                                \
	"SELECT file_path, SUM(t), MAX(w) FROM ("                                              \
	" SELECT rom.file_path AS file_path,"                                                  \
	"  CASE WHEN pa.play_time IS NOT NULL THEN pa.play_time"                               \
	"   WHEN " GAMETIME_SQL_OPEN_OK " THEN " GAMETIME_SQL_NOW " - pa.created_at END AS t," \
	"  CASE WHEN pa.play_time IS NOT NULL THEN COALESCE(pa.updated_at, pa.created_at)"     \
	"   WHEN " GAMETIME_SQL_OPEN_OK " THEN " GAMETIME_SQL_NOW " END AS w"                  \
	" FROM rom JOIN play_activity pa ON pa.rom_id = rom.id"                                \
	" WHERE rom.file_path IS NOT NULL)"                                                    \
	" GROUP BY file_path HAVING SUM(t) > 0;"

#endif // __gametime_db_h__