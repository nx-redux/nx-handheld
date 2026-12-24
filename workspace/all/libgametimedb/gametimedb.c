// heavily modified from the Onion original: https://github.com/OnionUI/Onion/blob/main/src/playActivity/playActivityDB.h
#include <stdlib.h>
#include <stdbool.h>
#include <ctype.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <defines.h>
#include <utils.h>
#include <sqlite3.h>

#include "gametimedb.h"
#include "next_cmd.h"

#define CMD_TO_RUN "/tmp/next"
#define ROM_NOT_FOUND -1

#define GAMETIME_LOG_PATH SHARED_USERDATA_PATH

// The play-activity database path, built with snprintf.
static char* gametime_log_file(void) {
	static char buf[MAX_PATH];
	snprintf(buf, sizeof(buf), "%s/game_logs.sqlite", GAMETIME_LOG_PATH);
	return buf;
}

// A tracked stint is one contiguous awake session — sleep and returning to the UI
// both end it via stop_all, and resume opens a fresh row — so a legitimate one never
// spans a full day. Anything longer is a corrupt duration from a wall-clock jump: the
// device has no battery-backed RTC, so a game launched before NTP sync stamps
// created_at near the 1970 epoch, and when the clock corrects mid-session the
// now-minus-created_at delta explodes (observed 1.78e9 s ≈ 495k h). Such rows are
// discarded rather than clamped — the real duration is unknowable. This also catches
// the backward-jump case the code already deleted (play_time < 0).
#define MAX_PLAUSIBLE_PLAY_TIME (24 * 60 * 60) // 86400 s = 24 h

sqlite3* play_activity_db_open(void) {
	mkdir(GAMETIME_LOG_PATH, 0777);
	char* log_file = gametime_log_file();
	sqlite3* game_log_db = NULL;

	if (sqlite3_open(log_file, &game_log_db) != SQLITE_OK) {
		printf("%s\n", sqlite3_errmsg(game_log_db));
		play_activity_db_close(game_log_db);
		return NULL;
	}
	// gametimectl runs overlap (stop_all in the background while the next
	// launch starts its row): wait for the other writer instead of failing
	// with SQLITE_BUSY and silently dropping the write
	sqlite3_busy_timeout(game_log_db, 2000);

	// On every open: a file left empty by a power cut would never record again
	sqlite3_exec(game_log_db,
				 "CREATE TABLE IF NOT EXISTS rom(id INTEGER PRIMARY KEY, type TEXT, name TEXT, file_path TEXT, image_path TEXT, created_at INTEGER DEFAULT (strftime('%s', 'now')), updated_at INTEGER);"
				 "CREATE UNIQUE INDEX IF NOT EXISTS rom_id_index ON rom(id);",
				 NULL, NULL, NULL);
	sqlite3_exec(game_log_db,
				 "CREATE TABLE IF NOT EXISTS play_activity(rom_id INTEGER, play_time INTEGER, created_at INTEGER DEFAULT (strftime('%s', 'now')), updated_at INTEGER);"
				 "CREATE INDEX IF NOT EXISTS play_activity_rom_id_index ON play_activity(rom_id);",
				 NULL, NULL, NULL);

	return game_log_db;
}

void play_activity_db_close(sqlite3* game_log_db) {
	sqlite3_close(game_log_db);
	game_log_db = NULL;
}

void free_play_activities(PlayActivities* pa_ptr) {
	if (!pa_ptr)
		return;
	for (int i = 0; i < pa_ptr->count; i++) {
		if (!pa_ptr->play_activity || !pa_ptr->play_activity[i])
			continue;
		free(pa_ptr->play_activity[i]->first_played_at);
		free(pa_ptr->play_activity[i]->last_played_at);
		if (pa_ptr->play_activity[i]->rom) {
			free(pa_ptr->play_activity[i]->rom->type);
			free(pa_ptr->play_activity[i]->rom->name);
			free(pa_ptr->play_activity[i]->rom->file_path);
			free(pa_ptr->play_activity[i]->rom->image_path);
			free(pa_ptr->play_activity[i]->rom);
		}
		free(pa_ptr->play_activity[i]);
	}
	free(pa_ptr->play_activity);
	free(pa_ptr);
}

void get_rom_image_path(char* rom_file, char* out_image_path) {
	char rom_abs[MAX_PATH];
	snprintf(rom_abs, sizeof(rom_abs), "%s/%s", ROMS_PATH, rom_file);
	ROM_findThumbArt(rom_abs, out_image_path, STR_MAX - 1);
}

int play_activity_db_execute(char* sql) {
	sqlite3* game_log_db = play_activity_db_open();
	if (!game_log_db)
		return SQLITE_ERROR;
	int rc = sqlite3_exec(game_log_db, sql, NULL, NULL, NULL);
	play_activity_db_close(game_log_db);
	return rc;
}

sqlite3_stmt* play_activity_db_prepare(sqlite3* game_log_db, char* sql) {
	if (game_log_db == NULL) {
		printf("DB is not open");
		return NULL;
	}
	sqlite3_stmt* stmt = NULL;
	if (sqlite3_prepare_v2(game_log_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
		printf("%s: %s\n", sqlite3_errmsg(game_log_db), sql ? sql : "(null)");
		if (stmt) {
			sqlite3_finalize(stmt);
			stmt = NULL;
		}
	}
	return stmt;
}

int play_activity_get_total_play_time(void) {
	int total_play_time = 0;
	char* sql =
		"SELECT SUM(play_time_total) FROM (SELECT SUM(play_time) AS play_time_total FROM play_activity "
		"JOIN rom ON rom.id = play_activity.rom_id WHERE " GAMETIME_NOT_EXCLUDED_SQL " GROUP BY rom_id) "
		"WHERE play_time_total > 60;";
	sqlite3_stmt* stmt;

	sqlite3* game_log_db = play_activity_db_open();
	if (!game_log_db)
		return 0;
	stmt = play_activity_db_prepare(game_log_db, sql);
	if (!stmt) {
		play_activity_db_close(game_log_db);
		return 0;
	}

	if (sqlite3_step(stmt) == SQLITE_ROW) {
		total_play_time = sqlite3_column_int(stmt, 0);
	}

	sqlite3_finalize(stmt);
	play_activity_db_close(game_log_db);

	return total_play_time;
}

PlayActivities* play_activity_find_all(void) {
	PlayActivities* play_activities = (PlayActivities*)calloc(1, sizeof(PlayActivities));
	if (!play_activities)
		return NULL;
	char* sql =
		"SELECT * FROM ("
		"    SELECT rom.id, rom.type, rom.name, rom.file_path, "
		"           COUNT(play_activity.ROWID) AS play_count_total, "
		"           SUM(play_activity.play_time) AS play_time_total, "
		"           SUM(play_activity.play_time)/COUNT(play_activity.ROWID) AS play_time_average, "
		"           datetime(MIN(play_activity.created_at), 'unixepoch') AS first_played_at, "
		"           datetime(MAX(play_activity.created_at), 'unixepoch') AS last_played_at "
		"    FROM rom LEFT JOIN play_activity ON rom.id = play_activity.rom_id "
		"    WHERE " GAMETIME_NOT_EXCLUDED_SQL
		"    GROUP BY rom.id) "
		"WHERE play_time_total > 0 "
		"ORDER BY play_time_total DESC;";
	sqlite3_stmt* stmt;

	sqlite3* game_log_db = play_activity_db_open();
	if (!game_log_db)
		return play_activities;

	stmt = play_activity_db_prepare(game_log_db, sql);
	if (!stmt) {
		play_activity_db_close(game_log_db);
		return play_activities;
	}

	int play_activity_count = 0;
	while (sqlite3_step(stmt) == SQLITE_ROW) {
		play_activity_count++;
	}
	sqlite3_reset(stmt);

	play_activities->count = play_activity_count;
	play_activities->play_time_total = 0;
	if (play_activity_count > 0) {
		play_activities->play_activity = (PlayActivity**)calloc(play_activity_count, sizeof(PlayActivity*));
		if (!play_activities->play_activity) {
			play_activities->count = 0;
			sqlite3_finalize(stmt);
			play_activity_db_close(game_log_db);
			return play_activities;
		}
	}

	for (int i = 0; i < play_activities->count; i++) {
		if (sqlite3_step(stmt) != SQLITE_ROW) {
			// fewer rows on the second pass than the first: shrink count so
			// free_play_activities never walks unpopulated entries
			play_activities->count = i;
			break;
		}

		PlayActivity* entry = (PlayActivity*)calloc(1, sizeof(PlayActivity));
		ROM* rom = (ROM*)calloc(1, sizeof(ROM));
		if (!entry || !rom) {
			free(entry);
			free(rom);
			play_activities->count = i;
			break;
		}
		play_activities->play_activity[i] = entry;
		entry->rom = rom;

		rom->id = sqlite3_column_int(stmt, 0);
		// rows imported from other trackers or edited by hand can hold NULLs
		const char* type = (const char*)sqlite3_column_text(stmt, 1);
		const char* name = (const char*)sqlite3_column_text(stmt, 2);
		rom->type = strdup(type ? type : "");
		rom->name = strdup(name ? name : "");
		if (sqlite3_column_text(stmt, 3) != NULL) {
			rom->file_path = strdup((const char*)sqlite3_column_text(stmt, 3));
			rom->image_path = calloc(STR_MAX, sizeof(char));
			if (rom->file_path && rom->image_path)
				get_rom_image_path(rom->file_path, rom->image_path);
		}

		entry->play_count = sqlite3_column_int(stmt, 4);
		entry->play_time_total = sqlite3_column_int(stmt, 5);
		entry->play_time_average = sqlite3_column_int(stmt, 6);
		if (sqlite3_column_text(stmt, 7) != NULL) {
			entry->first_played_at = strdup((const char*)sqlite3_column_text(stmt, 7));
		}
		if (sqlite3_column_text(stmt, 8) != NULL) {
			entry->last_played_at = strdup((const char*)sqlite3_column_text(stmt, 8));
		}

		play_activities->play_time_total += entry->play_time_total;
	}

	sqlite3_finalize(stmt);
	play_activity_db_close(game_log_db);

	return play_activities;
}

// rel_path must be MAX_PATH bytes; a longer result is cut to fit (rom_path
// comes from gametimectl's command line and is not length-checked)
void __ensure_rel_path(char* rel_path, const char* rom_path) {
	if (!pathRelativeTo(rel_path, ROMS_PATH, rom_path)) {
		if (strstr(rom_path, "../../Roms/") != NULL) {
			char* dup = strdup((const char*)rom_path);
			snprintf(rel_path, MAX_PATH, "%s", splitString(dup, "../../Roms/"));
			free(dup);
		} else {
			char* dup = strdup((const char*)rom_path);
			char roms_path_slash[MAX_PATH];
			snprintf(roms_path_slash, sizeof(roms_path_slash), "%s/", ROMS_PATH);
			char* replaced = replaceString2(dup, roms_path_slash, "");
			snprintf(rel_path, MAX_PATH, "%s", replaced ? replaced : rom_path);
			free(replaced);
			free(dup);
		}
	}
}

int __db_insert_rom(sqlite3* game_log_db, const char* rom_type, const char* rom_name, const char* file_path, const char* image_path) {
	int rom_id = ROM_NOT_FOUND;

	char rel_path[MAX_PATH];
	__ensure_rel_path(rel_path, file_path);

	char* sql = sqlite3_mprintf("INSERT INTO rom(type, name, file_path, image_path) VALUES(%Q, %Q, %Q, %Q);",
								rom_type, rom_name, rel_path, image_path);
	sqlite3_exec(game_log_db, sql, NULL, NULL, NULL);
	sqlite3_free(sql);

	sqlite3_stmt* stmt = play_activity_db_prepare(game_log_db, "SELECT id FROM rom WHERE ROWID = last_insert_rowid()");
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		rom_id = sqlite3_column_int(stmt, 0);
	}
	sqlite3_finalize(stmt);

	return rom_id;
}

void __db_update_rom(sqlite3* game_log_db, int rom_id, const char* rom_type, const char* rom_name, const char* file_path, const char* image_path) {
	char rel_path[MAX_PATH];
	__ensure_rel_path(rel_path, file_path);

	char* sql = sqlite3_mprintf("UPDATE rom SET type = %Q, name = %Q, file_path = %Q, image_path = %Q WHERE id = %d;",
								rom_type, rom_name, rel_path, image_path, rom_id);
	sqlite3_exec(game_log_db, sql, NULL, NULL, NULL);
	sqlite3_free(sql);
}

int __db_get_orphan_rom_id(sqlite3* game_log_db, const char* rom_path) {
	int rom_id = ROM_NOT_FOUND;
	char* _file_name = strdup(rom_path);
	const char* file_name = baseName(_file_name);
	char* rom_name = removeExtension(file_name);

	char* sql = sqlite3_mprintf("SELECT id FROM rom WHERE (name=%Q OR name=%Q) AND type='ORPHAN' LIMIT 1;", rom_name, file_name);
	sqlite3_stmt* stmt = play_activity_db_prepare(game_log_db, sql);
	sqlite3_free(sql);
	free(rom_name);
	free(_file_name);

	if (sqlite3_step(stmt) == SQLITE_ROW) {
		rom_id = sqlite3_column_int(stmt, 0);
	}

	sqlite3_finalize(stmt);

	return rom_id;
}

int __db_get_rom_id_by_path(sqlite3* game_log_db, const char* rom_path) {
	int rom_id = ROM_NOT_FOUND;

	char rel_path[MAX_PATH];
	__ensure_rel_path(rel_path, rom_path);

	char* sql = sqlite3_mprintf("SELECT id FROM rom WHERE file_path=%Q LIMIT 1;", rel_path);
	sqlite3_stmt* stmt = play_activity_db_prepare(game_log_db, sql);
	sqlite3_free(sql);

	if (sqlite3_step(stmt) == SQLITE_ROW) {
		rom_id = sqlite3_column_int(stmt, 0);
	}

	sqlite3_finalize(stmt);

	return rom_id;
}

int __db_rom_find_by_file_path(sqlite3* game_log_db, const char* rom_path, bool create_or_update) {
	bool update_orphan = false;
	int rom_id = __db_get_rom_id_by_path(game_log_db, rom_path);

	if (rom_id == ROM_NOT_FOUND) {
		rom_id = __db_get_orphan_rom_id(game_log_db, rom_path);
		if (rom_id != ROM_NOT_FOUND) {
			update_orphan = true;
		}
	}

	if (update_orphan) {
		char* rom_name = removeExtension(baseName(rom_path));
		__db_update_rom(game_log_db, rom_id, "", rom_name, rom_path, "");
		free(rom_name);
	} else if (rom_id == ROM_NOT_FOUND && create_or_update) {
		char* rom_name = removeExtension(baseName(rom_path));
		rom_id = __db_insert_rom(game_log_db, "", rom_name, rom_path, "");
		free(rom_name);
	}

	return rom_id;
}

int play_activity_transaction_rom_find_by_file_path(const char* rom_path, bool create_or_update) {
	int retval;
	sqlite3* game_log_db = play_activity_db_open();
	retval = __db_rom_find_by_file_path(game_log_db, rom_path, create_or_update);
	play_activity_db_close(game_log_db);
	return retval;
}

// rom_path_out must be MAX_PATH bytes
bool _get_active_rom_path(char* rom_path_out) {
	// The ROM is the last single-quoted word of the launch command; parse it
	// like the shell does so an escaped apostrophe ('\'') in the title comes
	// back as a plain ' instead of truncating the path (see next_cmd.h). The
	// command is read whole: it can be far longer than STR_MAX.
	return NextCmd_readRomPath(CMD_TO_RUN, rom_path_out, MAX_PATH) == 1;
}

int __db_get_active_closed_activity(sqlite3* game_log_db) {
	int rom_id = ROM_NOT_FOUND;

	char rom_path[MAX_PATH];
	if (!_get_active_rom_path(rom_path)) {
		return ROM_NOT_FOUND;
	}

	if ((rom_id = __db_rom_find_by_file_path(game_log_db, rom_path, false)) == ROM_NOT_FOUND) {
		return ROM_NOT_FOUND;
	}

	char* sql = sqlite3_mprintf("SELECT * FROM play_activity WHERE rom_id = %d AND play_time IS NULL;", rom_id);
	sqlite3_stmt* stmt = play_activity_db_prepare(game_log_db, sql);

	if (sqlite3_step(stmt) == SQLITE_ROW) {
		// Activity is not closed
		rom_id = ROM_NOT_FOUND;
	}

	sqlite3_free(sql);
	sqlite3_finalize(stmt);

	return rom_id;
}

bool play_activity_is_excluded(const char* rom_file_path) {
	if (!rom_file_path)
		return false;
	// the suffix is checked on the whole path: one longer than MAX_PATH still
	// ends in portmaster.sh (the lowercased copy below is cut)
	size_t len = strlen(rom_file_path);
	if (len >= 13 && strcasecmp(rom_file_path + len - 13, "portmaster.sh") == 0)
		return true;
	char lower[MAX_PATH];
	size_t n = 0;
	for (; rom_file_path[n] && n < sizeof(lower) - 1; n++)
		lower[n] = (char)tolower((unsigned char)rom_file_path[n]);
	lower[n] = '\0';
	return strstr(lower, "portmaster.pak") != NULL;
}

void play_activity_start(char* rom_file_path) {
	if (play_activity_is_excluded(rom_file_path))
		return; // not a game
	int rom_id = play_activity_transaction_rom_find_by_file_path(rom_file_path, true);
	if (rom_id == ROM_NOT_FOUND) {
		return;
	}
	char* sql = sqlite3_mprintf("INSERT INTO play_activity(rom_id) VALUES(%d);", rom_id);
	play_activity_db_execute(sql);
	sqlite3_free(sql);
}

void play_activity_resume(void) {
	sqlite3* game_log_db = play_activity_db_open();
	if (!game_log_db)
		return;
	int rom_id = __db_get_active_closed_activity(game_log_db);
	play_activity_db_close(game_log_db);
	if (rom_id == ROM_NOT_FOUND) {
		printf("Error: no active rom\n");
		return;
	}
	char* sql = sqlite3_mprintf("INSERT INTO play_activity(rom_id) VALUES(%d);", rom_id);
	play_activity_db_execute(sql);
	sqlite3_free(sql);
}

void play_activity_stop(char* rom_file_path) {
	int rom_id = play_activity_transaction_rom_find_by_file_path(rom_file_path, false);
	if (rom_id == ROM_NOT_FOUND) {
		return;
	}
	char* sql = sqlite3_mprintf(
		"UPDATE play_activity SET play_time = (strftime('%%s', 'now')) - created_at, updated_at = (strftime('%%s', 'now')) WHERE rom_id = %d AND play_time IS NULL;"
		"DELETE FROM play_activity WHERE play_time < 0 OR play_time > %d;",
		rom_id, MAX_PLAUSIBLE_PLAY_TIME);
	play_activity_db_execute(sql);
	sqlite3_free(sql);
}

void play_activity_stop_all(void) {
	// The DELETE purges any implausible row (see MAX_PLAUSIBLE_PLAY_TIME) — not just
	// ones just closed above — so a corrupt duration left by an earlier build self-heals
	// on the next stop_all (which nextui runs at startup, before the Game Tracker pak
	// is reachable).
	char* sql = sqlite3_mprintf(
		"UPDATE play_activity SET play_time = (strftime('%%s', 'now')) - created_at, updated_at = (strftime('%%s', 'now')) WHERE play_time IS NULL;"
		"DELETE FROM play_activity WHERE play_time < 0 OR play_time > %d;",
		MAX_PLAUSIBLE_PLAY_TIME);
	play_activity_db_execute(sql);
	sqlite3_free(sql);
}

void play_activity_delete(int rom_id) {
	char* sql = sqlite3_mprintf(
		"DELETE FROM play_activity WHERE rom_id = %d;"
		"DELETE FROM rom WHERE id = %d;",
		rom_id, rom_id);
	play_activity_db_execute(sql);
	sqlite3_free(sql);
}

void play_activity_list_all(void) {
	int total_play_time = play_activity_get_total_play_time();
	PlayActivities* pas = play_activity_find_all();

	printf("\n");

	for (int i = 0; i < pas->count; i++) {
		PlayActivity* entry = pas->play_activity[i];
		ROM* rom = entry->rom;
		char rom_name[STR_MAX];
		cleanName(rom_name, rom->name);
		char play_time[STR_MAX];
		serializeTime(play_time, entry->play_time_total);
		printf("%03d: %s (%s) [%s]\n", i + 1, rom_name, play_time, rom->type);
	}

	char total_str[25];
	serializeTime(total_str, total_play_time);
	printf("\nTotal: %s\n", total_str);

	free_play_activities(pas);
}