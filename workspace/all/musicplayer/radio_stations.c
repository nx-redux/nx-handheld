// The saved station list (stations.txt) and the curated catalog behind the station
// browser.
#include "radio_internal.h"
#include "radio_catalog.h"
#include <stdio.h>
#include <string.h>
#include <strings.h> // strcasecmp
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RADIO_STATIONS_FILE SHARED_USERDATA_PATH "/music-player/radio/stations.txt"

static time_t stations_mtime;
static off_t stations_size;
static bool stations_file_seen;

static void note_stations_file(void) {
	struct stat st;
	if (stat(RADIO_STATIONS_FILE, &st) == 0) {
		stations_mtime = st.st_mtime;
		stations_size = st.st_size;
		stations_file_seen = true;
	}
}

static void reload_stations_if_changed(void) {
	struct stat st;
	if (stat(RADIO_STATIONS_FILE, &st) == 0 &&
		(!stations_file_seen || st.st_mtime != stations_mtime || st.st_size != stations_size))
		Radio_loadStations();
}

int Radio_getStations(RadioStation** stations) {
	reload_stations_if_changed();
	*stations = radio.stations;
	return radio.station_count;
}

int Radio_addStation(const char* name, const char* url, const char* genre, const char* slogan) {
	if (radio.station_count >= RADIO_MAX_STATIONS)
		return -1;

	RadioStation* s = &radio.stations[radio.station_count];
	strncpy(s->name, name, RADIO_MAX_NAME - 1);
	strncpy(s->url, url, RADIO_MAX_URL - 1);
	strncpy(s->genre, genre ? genre : "", 63);
	strncpy(s->slogan, slogan ? slogan : "", 127);
	s->name[RADIO_MAX_NAME - 1] = '\0';
	s->url[RADIO_MAX_URL - 1] = '\0';
	s->genre[63] = '\0';
	s->slogan[127] = '\0';
	// An "unknown" genre (radio-browser's placeholder tag) is treated as no
	// genre, so it isn't shown in the list or the player.
	if (strcasecmp(s->genre, "unknown") == 0)
		s->genre[0] = '\0';
	radio.station_count++;

	return radio.station_count - 1;
}

void Radio_removeStation(int index) {
	if (index < 0 || index >= radio.station_count)
		return;

	memmove(&radio.stations[index], &radio.stations[index + 1],
			(radio.station_count - index - 1) * sizeof(RadioStation));
	radio.station_count--;
}

void Radio_saveStations(void) {
	mkdir(SHARED_USERDATA_PATH "/music-player", 493);
	mkdir(SHARED_USERDATA_PATH "/music-player/radio", 493);
	// written beside and renamed over: the daemon reloads the file when it changes
	const char* tmp = RADIO_STATIONS_FILE ".tmp";
	FILE* f = fopen(tmp, "w");
	if (!f)
		return;

	for (int i = 0; i < radio.station_count; i++) {
		fprintf(f, "%s|%s|%s|%s\n",
				radio.stations[i].name,
				radio.stations[i].url,
				radio.stations[i].genre,
				radio.stations[i].slogan);
	}

	bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (ok && rename(tmp, RADIO_STATIONS_FILE) == 0)
		note_stations_file();
	else
		unlink(tmp);

	if (radio.station_count > 0) {
		radio.has_user_stations = true;
	}
}

void Radio_loadStations(void) {
	FILE* f = fopen(RADIO_STATIONS_FILE, "r");
	if (!f)
		return;

	radio.station_count = 0;

	char line[1024];
	while (fgets(line, sizeof(line), f) && radio.station_count < RADIO_MAX_STATIONS) {
		// Remove newline
		char* nl = strchr(line, '\n');
		if (nl)
			*nl = '\0';

		// Parse: name|url|genre|slogan (slogan is optional). strsep keeps an
		// empty genre in its place, so a slogan is not read as the genre.
		char* rest = line;
		char* name = strsep(&rest, "|");
		char* url = strsep(&rest, "|");
		char* genre = strsep(&rest, "|");
		char* slogan = strsep(&rest, "|");

		if (name && url && name[0] && url[0]) {
			Radio_addStation(name, url, genre, slogan);
		}
	}

	fclose(f);
	note_stations_file();

	// Mark that user has custom stations if any were loaded
	if (radio.station_count > 0) {
		radio.has_user_stations = true;
	}
}

// Curated stations API - delegates to radio_catalog module
int Radio_getCuratedCountryCount(void) {
	return RadioCatalog_getCountryCount();
}

const CuratedCountry* Radio_getCuratedCountries(void) {
	return RadioCatalog_getCountries();
}

const CuratedStation* Radio_getCuratedStations(const char* country_code, int* count) {
	return RadioCatalog_getStations(country_code, count);
}

int Radio_catalogLoadCountries(bool force, NetCacheWait wait, void* ctx) {
	return RadioCatalog_loadCountries(force, wait, ctx);
}

int Radio_catalogLoadCountryStations(const char* code, bool force, NetCacheWait wait, void* ctx) {
	return RadioCatalog_loadCountryStations(code, force, wait, ctx);
}

bool Radio_stationExists(const char* url) {
	for (int i = 0; i < radio.station_count; i++) {
		if (strcmp(radio.stations[i].url, url) == 0) {
			return true;
		}
	}
	return false;
}

bool Radio_removeStationByUrl(const char* url) {
	for (int i = 0; i < radio.station_count; i++) {
		if (strcmp(radio.stations[i].url, url) == 0) {
			Radio_removeStation(i);
			return true;
		}
	}
	return false;
}

bool Radio_hasUserStations(void) {
	return radio.has_user_stations;
}
