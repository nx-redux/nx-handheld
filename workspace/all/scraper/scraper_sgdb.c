#include "scraper_sgdb.h"
#include "scraper_title.h"
#include "cjson/cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SGDB_FILTERS "types=static&mimes=image/png,image/jpeg&nsfw=false&humor=false&epilepsy=false"

void Sgdb_searchUrl(const char* name, char* out, size_t out_size) {
	char term[256], enc[768];
	ScraperTitle_searchTerm(name, term, sizeof(term));
	ScraperTitle_pathEncode(term, enc, sizeof(enc));
	snprintf(out, out_size, "%s/search/autocomplete/%s", SGDB_API_BASE, enc);
}

void Sgdb_slotUrl(int game_id, SgdbSlot slot, char* out, size_t out_size) {
	switch (slot) {
	case SGDB_SLOT_SQUARE:
		snprintf(out, out_size, "%s/grids/game/%d?dimensions=512x512,1024x1024&" SGDB_FILTERS,
				 SGDB_API_BASE, game_id);
		break;
	case SGDB_SLOT_LANDSCAPE:
		snprintf(out, out_size, "%s/grids/game/%d?dimensions=920x430,460x215&" SGDB_FILTERS,
				 SGDB_API_BASE, game_id);
		break;
	case SGDB_SLOT_PORTRAIT:
		snprintf(out, out_size, "%s/grids/game/%d?dimensions=600x900&" SGDB_FILTERS,
				 SGDB_API_BASE, game_id);
		break;
	case SGDB_SLOT_HERO:
		snprintf(out, out_size, "%s/heroes/game/%d?dimensions=1920x620,3840x1240,1600x650&" SGDB_FILTERS,
				 SGDB_API_BASE, game_id);
		break;
	case SGDB_SLOT_LOGO:
		snprintf(out, out_size,
				 "%s/logos/game/%d?types=static&mimes=image/png&nsfw=false&humor=false&epilepsy=false",
				 SGDB_API_BASE, game_id);
		break;
	default:
		out[0] = '\0';
		break;
	}
}

const char* Sgdb_slotVariant(SgdbSlot slot) {
	switch (slot) {
	case SGDB_SLOT_SQUARE:
		return "square";
	case SGDB_SLOT_LANDSCAPE:
		return "landscape";
	case SGDB_SLOT_PORTRAIT:
		return "portrait";
	case SGDB_SLOT_HERO:
		return "hero";
	case SGDB_SLOT_LOGO:
		return "wheel";
	default:
		return "";
	}
}

static cJSON* parseDataArray(const char* json, cJSON** out_root) {
	*out_root = NULL;
	if (!json || !json[0])
		return NULL;
	cJSON* root = cJSON_Parse(json);
	if (!root)
		return NULL;
	cJSON* success = cJSON_GetObjectItem(root, "success");
	if (success && cJSON_IsFalse(success)) {
		cJSON_Delete(root);
		return NULL;
	}
	cJSON* data = cJSON_GetObjectItem(root, "data");
	if (!data || !cJSON_IsArray(data)) {
		cJSON_Delete(root);
		return NULL;
	}
	*out_root = root;
	return data;
}

static int jsonInt(const cJSON* obj, const char* key, int dflt) {
	cJSON* it = cJSON_GetObjectItem(obj, key);
	if (!it)
		return dflt;
	if (cJSON_IsNumber(it))
		return it->valueint;
	if (cJSON_IsString(it) && it->valuestring)
		return atoi(it->valuestring);
	return dflt;
}

static bool jsonBool(const cJSON* obj, const char* key) {
	cJSON* it = cJSON_GetObjectItem(obj, key);
	return it && cJSON_IsTrue(it);
}

int Sgdb_parseGames(const char* json, SgdbGame* out, int max_games) {
	if (!out || max_games <= 0)
		return 0;
	cJSON* root = NULL;
	cJSON* data = parseDataArray(json, &root);
	if (!data)
		return 0;

	int count = 0;
	cJSON* elem;
	cJSON_ArrayForEach(elem, data) {
		if (count >= max_games)
			break;
		if (!cJSON_IsObject(elem))
			continue;
		int id = jsonInt(elem, "id", -1);
		cJSON* name = cJSON_GetObjectItem(elem, "name");
		if (id < 0 || !name || !cJSON_IsString(name) || !name->valuestring[0])
			continue;
		out[count].id = id;
		snprintf(out[count].name, sizeof(out[count].name), "%s", name->valuestring);
		out[count].verified = jsonBool(elem, "verified");
		count++;
	}
	cJSON_Delete(root);
	return count;
}

static int pickBestVerified(const SgdbGame* games, const int* indices, int n) {
	if (n <= 0)
		return -1;
	for (int i = 0; i < n; i++)
		if (games[indices[i]].verified)
			return games[indices[i]].id;
	return games[indices[0]].id;
}

int Sgdb_matchGame(const SgdbGame* games, int count, const char* name) {
	if (!games || count <= 0 || !name || !name[0])
		return -1;

	char qname[256], exact[256];
	ScraperTitle_queryName(name, qname, sizeof(qname));
	ScraperTitle_normalise(qname, exact, sizeof(exact));

	int matches[64];
	int nm = 0;

	// Tier 1: exact normalized title
	if (exact[0]) {
		char gnorm[256];
		for (int i = 0; i < count && nm < 64; i++) {
			ScraperTitle_normalise(games[i].name, gnorm, sizeof(gnorm));
			if (strcmp(gnorm, exact) == 0)
				matches[nm++] = i;
		}
		if (nm > 0)
			return pickBestVerified(games, matches, nm);
	}

	// Tier 2: loose key (API titles keep their parentheticals: strip_tags=false)
	char want_loose[256];
	ScraperTitle_loose(name, true, want_loose, sizeof(want_loose));
	if (!want_loose[0])
		return -1;

	char gloose[256];
	for (int i = 0; i < count && nm < 64; i++) {
		ScraperTitle_loose(games[i].name, false, gloose, sizeof(gloose));
		if (strcmp(gloose, want_loose) == 0)
			matches[nm++] = i;
	}
	if (nm > 0)
		return pickBestVerified(games, matches, nm);

	// Tier 3: head subtitle match, only when the FIRST result is a head hit
	// and all head hits agree on a single title (keeps fan games/hacks out).
	char first_head[256];
	if (!ScraperTitle_head(games[0].name, false, first_head, sizeof(first_head)) ||
		strcmp(first_head, want_loose) != 0)
		return -1;

	char common_loose[256] = "";
	for (int i = 0; i < count && nm < 64; i++) {
		char h[256];
		if (!ScraperTitle_head(games[i].name, false, h, sizeof(h)) || strcmp(h, want_loose) != 0)
			continue;
		ScraperTitle_loose(games[i].name, false, gloose, sizeof(gloose));
		if (!common_loose[0])
			snprintf(common_loose, sizeof(common_loose), "%s", gloose);
		else if (strcmp(common_loose, gloose) != 0)
			return -1;
		matches[nm++] = i;
	}
	return pickBestVerified(games, matches, nm);
}

int Sgdb_parseAssets(const char* json, SgdbAsset* out, int max_assets) {
	if (!out || max_assets <= 0)
		return 0;
	cJSON* root = NULL;
	cJSON* data = parseDataArray(json, &root);
	if (!data)
		return 0;

	int count = 0;
	cJSON* elem;
	cJSON_ArrayForEach(elem, data) {
		if (count >= max_assets)
			break;
		if (!cJSON_IsObject(elem))
			continue;
		int id = jsonInt(elem, "id", -1);
		cJSON* url = cJSON_GetObjectItem(elem, "url");
		if (id < 0 || !url || !cJSON_IsString(url) || !url->valuestring[0])
			continue;
		SgdbAsset* a = &out[count++];
		memset(a, 0, sizeof(*a));
		a->id = id;
		snprintf(a->url, sizeof(a->url), "%s", url->valuestring);
		a->width = jsonInt(elem, "width", 0);
		a->height = jsonInt(elem, "height", 0);
		a->score = jsonInt(elem, "score", 0);
		cJSON* mime = cJSON_GetObjectItem(elem, "mime");
		if (mime && cJSON_IsString(mime))
			snprintf(a->mime, sizeof(a->mime), "%s", mime->valuestring);
		a->nsfw = jsonBool(elem, "nsfw");
		a->humor = jsonBool(elem, "humor");
		a->epilepsy = jsonBool(elem, "epilepsy");
	}
	cJSON_Delete(root);
	return count;
}

static bool endsWithCI(const char* s, size_t len, const char* suffix) {
	size_t slen = strlen(suffix);
	return len >= slen && strncasecmp(s + len - slen, suffix, slen) == 0;
}

static bool assetEligible(const SgdbAsset* a, SgdbSlot slot) {
	if (a->nsfw || a->humor || a->epilepsy)
		return false;

	const char* q = strchr(a->url, '?');
	size_t plen = q ? (size_t)(q - a->url) : strlen(a->url);
	if (endsWithCI(a->url, plen, ".webm") || endsWithCI(a->url, plen, ".gif"))
		return false;

	if (slot == SGDB_SLOT_LOGO) {
		if (a->mime[0]) {
			if (strcasecmp(a->mime, "image/png") != 0)
				return false;
		} else if (!endsWithCI(a->url, plen, ".png")) {
			return false;
		}
		return true;
	}

	if (a->mime[0]) {
		if (strcasecmp(a->mime, "image/png") != 0 && strcasecmp(a->mime, "image/jpeg") != 0)
			return false;
	} else {
		if (!endsWithCI(a->url, plen, ".png") && !endsWithCI(a->url, plen, ".jpg") &&
			!endsWithCI(a->url, plen, ".jpeg"))
			return false;
	}

	long long w = a->width, h = a->height;
	switch (slot) {
	case SGDB_SLOT_SQUARE:
		return w > 0 && w == h;
	case SGDB_SLOT_LANDSCAPE:
		return h > 0 && w * 10 >= h * 19 && w * 10 <= h * 24;
	case SGDB_SLOT_PORTRAIT:
		return w > 0 && h * 10 >= w * 14 && h * 10 <= w * 16;
	case SGDB_SLOT_HERO:
		return h > 0 && w * 10 >= h * 24 && w * 10 <= h * 33;
	default:
		return false;
	}
}

int Sgdb_bestAsset(const SgdbAsset* assets, int count, SgdbSlot slot) {
	int best = -1;
	for (int i = 0; i < count; i++) {
		if (!assetEligible(&assets[i], slot))
			continue;
		if (best < 0 || assets[i].score > assets[best].score ||
			(assets[i].score == assets[best].score && assets[i].id < assets[best].id))
			best = i;
	}
	return best;
}
