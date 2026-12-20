#include "scraper_parse.h"
#include "scraper_title.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// Region priority: us > wor > eu > any
static const char* region_priority[] = {"us", "wor", "eu", NULL};

void ScraperParse_mediaURL(const cJSON* medias, const char** types, int type_count,
						   char* out_url, int url_size) {
	out_url[0] = '\0';

	for (int t = 0; t < type_count; t++) {
		// First pass: try each preferred region in priority order
		for (int r = 0; region_priority[r] != NULL; r++) {
			cJSON* media;
			cJSON_ArrayForEach(media, medias) {
				cJSON* type = cJSON_GetObjectItem(media, "type");
				if (!type || !cJSON_IsString(type))
					continue;
				if (strcmp(type->valuestring, types[t]) != 0)
					continue;
				cJSON* region = cJSON_GetObjectItem(media, "region");
				cJSON* url = cJSON_GetObjectItem(media, "url");
				if (!url || !cJSON_IsString(url))
					continue;
				if (region && cJSON_IsString(region) &&
					strcmp(region->valuestring, region_priority[r]) == 0) {
					snprintf(out_url, url_size, "%s", url->valuestring);
					return;
				}
			}
		}

		// Second pass: take any available for this type
		cJSON* media;
		cJSON_ArrayForEach(media, medias) {
			cJSON* type = cJSON_GetObjectItem(media, "type");
			if (!type || !cJSON_IsString(type))
				continue;
			if (strcmp(type->valuestring, types[t]) != 0)
				continue;
			cJSON* url = cJSON_GetObjectItem(media, "url");
			if (!url || !cJSON_IsString(url))
				continue;
			snprintf(out_url, url_size, "%s", url->valuestring);
			return;
		}
	}
}

// Pick localized {langue, text} entry in en > fr > ja > first order, HTML-cleaned.
static bool pickLocalized(const cJSON* arr, char* text_out, size_t text_size,
						  char* lang_out, size_t lang_size) {
	text_out[0] = '\0';
	if (lang_out && lang_size > 0)
		lang_out[0] = '\0';
	if (!arr || !cJSON_IsArray(arr))
		return false;

	static const char* lang_order[] = {"en", "fr", "ja", NULL};
	for (int l = 0; lang_order[l]; l++) {
		cJSON* item;
		cJSON_ArrayForEach(item, arr) {
			cJSON* lang = cJSON_GetObjectItem(item, "langue");
			cJSON* text = cJSON_GetObjectItem(item, "text");
			if (!lang || !cJSON_IsString(lang) || !text || !cJSON_IsString(text))
				continue;
			if (strcmp(lang->valuestring, lang_order[l]) != 0)
				continue;
			ScraperTitle_cleanHtml(text->valuestring, text_out, text_size);
			if (text_out[0]) {
				if (lang_out && lang_size > 0)
					snprintf(lang_out, lang_size, "%s", lang->valuestring);
				return true;
			}
		}
	}

	cJSON* item;
	cJSON_ArrayForEach(item, arr) {
		cJSON* lang = cJSON_GetObjectItem(item, "langue");
		cJSON* text = cJSON_GetObjectItem(item, "text");
		if (!text || !cJSON_IsString(text))
			continue;
		ScraperTitle_cleanHtml(text->valuestring, text_out, text_size);
		if (text_out[0]) {
			if (lang_out && lang_size > 0)
				snprintf(lang_out, lang_size, "%s", (lang && cJSON_IsString(lang)) ? lang->valuestring : "");
			return true;
		}
	}
	return false;
}

// Earliest 4-digit year across jeu.dates[].text.
static void pickEarliestYear(const cJSON* dates, char* out, size_t out_size) {
	out[0] = '\0';
	if (!dates || !cJSON_IsArray(dates) || out_size < 5)
		return;
	cJSON* item;
	cJSON_ArrayForEach(item, dates) {
		cJSON* text = cJSON_GetObjectItem(item, "text");
		if (!text || !cJSON_IsString(text))
			continue;
		const char* s = text->valuestring;
		while (*s && isspace((unsigned char)*s))
			s++;
		if (isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
			isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
			char y[5] = {s[0], s[1], s[2], s[3], '\0'};
			if (!out[0] || strcmp(y, out) < 0)
				memcpy(out, y, 5);
		}
	}
}

bool ScraperParse_gameInfo(const char* json, ScraperGameInfo* info) {
	if (!json)
		return false;
	cJSON* root = cJSON_Parse(json);
	if (!root)
		return false;

	cJSON* response = cJSON_GetObjectItem(root, "response");
	if (!response) {
		cJSON_Delete(root);
		return false;
	}

	cJSON* jeu = cJSON_GetObjectItem(response, "jeu");
	if (!jeu) {
		cJSON_Delete(root);
		return false;
	}

	info->found = true;

	// ScreenScraper game ID
	cJSON* jid = cJSON_GetObjectItem(jeu, "id");
	if (jid && cJSON_IsString(jid))
		snprintf(info->ss_id, sizeof(info->ss_id), "%s", jid->valuestring);
	else if (jid && cJSON_IsNumber(jid))
		snprintf(info->ss_id, sizeof(info->ss_id), "%d", jid->valueint);

	// Game facts (synopsis, genre, year, publisher, lang) matching mobile's StoredGameInfo
	char syn_lang[16] = "", genre_lang[16] = "";
	pickLocalized(cJSON_GetObjectItem(jeu, "synopsis"), info->synopsis, sizeof(info->synopsis),
				  syn_lang, sizeof(syn_lang));
	cJSON* genres = cJSON_GetObjectItem(jeu, "genres");
	if (genres && cJSON_IsArray(genres)) {
		cJSON* first_genre = cJSON_GetArrayItem(genres, 0);
		if (first_genre && cJSON_IsObject(first_genre))
			pickLocalized(cJSON_GetObjectItem(first_genre, "noms"), info->genre, sizeof(info->genre),
						  genre_lang, sizeof(genre_lang));
	}
	pickEarliestYear(cJSON_GetObjectItem(jeu, "dates"), info->year, sizeof(info->year));
	cJSON* editeur = cJSON_GetObjectItem(jeu, "editeur");
	if (editeur && cJSON_IsObject(editeur)) {
		cJSON* etext = cJSON_GetObjectItem(editeur, "text");
		if (etext && cJSON_IsString(etext))
			ScraperTitle_cleanHtml(etext->valuestring, info->publisher, sizeof(info->publisher));
	}
	const char* chosen_lang = syn_lang[0] ? syn_lang : genre_lang;
	if (chosen_lang[0])
		snprintf(info->lang, sizeof(info->lang), "%s", chosen_lang);
	info->has_info = info->synopsis[0] || info->genre[0] || info->year[0] || info->publisher[0];

	// Extract game name (prefer English, fallback to any)
	cJSON* noms = cJSON_GetObjectItem(jeu, "noms");
	if (noms && cJSON_IsArray(noms)) {
		cJSON* nom;
		bool got_name = false;
		cJSON_ArrayForEach(nom, noms) {
			cJSON* region = cJSON_GetObjectItem(nom, "region");
			cJSON* text = cJSON_GetObjectItem(nom, "text");
			if (!text || !cJSON_IsString(text))
				continue;
			if (!got_name) {
				snprintf(info->game_name, sizeof(info->game_name), "%s", text->valuestring);
				got_name = true;
			}
			if (region && cJSON_IsString(region) &&
				(strcmp(region->valuestring, "us") == 0 ||
				 strcmp(region->valuestring, "wor") == 0 ||
				 strcmp(region->valuestring, "eu") == 0)) {
				snprintf(info->game_name, sizeof(info->game_name), "%s", text->valuestring);
				break;
			}
		}
	}

	// Extract media URLs
	cJSON* medias = cJSON_GetObjectItem(jeu, "medias");
	if (medias && cJSON_IsArray(medias)) {
		const char* screenshot_types[] = {"ss", "sstitle"};
		ScraperParse_mediaURL(medias, screenshot_types, 2,
							  info->screenshot_url, sizeof(info->screenshot_url));

		const char* boxart_types[] = {"box-3D", "box-2D"};
		ScraperParse_mediaURL(medias, boxart_types, 2,
							  info->boxart_url, sizeof(info->boxart_url));

		const char* boxart2d_types[] = {"box-2D"};
		ScraperParse_mediaURL(medias, boxart2d_types, 1,
							  info->boxart2d_url, sizeof(info->boxart2d_url));

		const char* wheel_types[] = {"wheel-hd", "wheel"};
		ScraperParse_mediaURL(medias, wheel_types, 2,
							  info->wheel_url, sizeof(info->wheel_url));
	}

	cJSON_Delete(root);
	return true;
}
