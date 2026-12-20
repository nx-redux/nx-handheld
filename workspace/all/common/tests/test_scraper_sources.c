// Host test for scraper_creds.c, scraper_title.c, scraper_libretro.c,
// scraper_sgdb.c, and scraper_info.c. No SDL, no network.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../scraper/scraper_creds.h"
#include "../../scraper/scraper_info.h"
#include "../../scraper/scraper_libretro.h"
#include "../../scraper/scraper_sgdb.h"
#include "../../scraper/scraper_title.h"
#include "../cjson/cJSON.h"

static void test_creds(const char* tmpdir) {
	char path[512];
	snprintf(path, sizeof(path), "%s/scraper.env", tmpdir);

	// 1. Ensure creates empty template with key definitions
	assert(ScraperCreds_ensureFile(path));
	assert(access(path, F_OK) == 0);
	ScraperCreds c;
	ScraperCreds_loadFrom(path, &c);
	assert(c.ss_user[0] == '\0' && c.ss_pass[0] == '\0' && c.sgdb_key[0] == '\0');

	// 2. Manual user edit with comments, quotes, whitespace, CRLF
	FILE* f = fopen(path, "w");
	assert(f);
	fputs("# My credentials\r\n"
		  "  SCREENSCRAPER_USER = \"alice\"  \r\n"
		  "SCREENSCRAPER_PASSWORD='s3cr3t=pass'\r\n"
		  "STEAMGRIDDB_API_KEY=abcdef123456\n",
		  f);
	fclose(f);

	// ensureFile must never overwrite an existing file
	assert(ScraperCreds_ensureFile(path));
	ScraperCreds_loadFrom(path, &c);
	assert(strcmp(c.ss_user, "alice") == 0);
	assert(strcmp(c.ss_pass, "s3cr3t=pass") == 0);
	assert(strcmp(c.sgdb_key, "abcdef123456") == 0);

	// 3. In-app update writes back atomically and round-trips
	snprintf(c.sgdb_key, sizeof(c.sgdb_key), "newkey999");
	assert(ScraperCreds_saveTo(path, &c));
	ScraperCreds r;
	ScraperCreds_loadFrom(path, &r);
	assert(strcmp(r.ss_user, "alice") == 0);
	assert(strcmp(r.ss_pass, "s3cr3t=pass") == 0);
	assert(strcmp(r.sgdb_key, "newkey999") == 0);
}

static void test_title(void) {
	char buf[256];

	// Path encode (%20 for spaces) & decode ('+' stays literal)
	ScraperTitle_pathEncode("Super Mario Bros. (USA)", buf, sizeof(buf));
	assert(strcmp(buf, "Super%20Mario%20Bros.%20%28USA%29") == 0);
	ScraperTitle_percentDecode("A+B%20C%26D", buf, sizeof(buf));
	assert(strcmp(buf, "A+B C&D") == 0);

	// HTML cleanup
	ScraperTitle_cleanHtml("  Link&apos;s &amp; Mario&#39;s\r\nQuest&#x21;  ", buf, sizeof(buf));
	assert(strcmp(buf, "Link's & Mario's\nQuest!") == 0);

	// queryName and searchTerm
	ScraperTitle_queryName("Advance Wars (USA) [!] (Rev 1)", buf, sizeof(buf));
	assert(strcmp(buf, "Advance Wars") == 0);
	ScraperTitle_searchTerm("Pokemon Emerald v1.02", buf, sizeof(buf));
	assert(strcmp(buf, "Pokemon Emerald") == 0);
	ScraperTitle_searchTerm("Super Metroid Rev A", buf, sizeof(buf));
	assert(strcmp(buf, "Super Metroid") == 0);

	// normalise & loose
	ScraperTitle_normalise("Pok\xc3\xa9mon: Emerald - Version\xe2\x84\xa2", buf, sizeof(buf));
	assert(strcmp(buf, "pokemon emerald version") == 0);

	ScraperTitle_loose("Legend of Zelda, The - A Link to the Past (USA)", true, buf, sizeof(buf));
	assert(strcmp(buf, "legend of zelda a link to the past") == 0);

	ScraperTitle_loose("Mortal Kombat II (USA)", true, buf, sizeof(buf));
	assert(strcmp(buf, "mortal kombat 2") == 0);
	ScraperTitle_loose("Mega Man X (USA)", true, buf, sizeof(buf));
	assert(strcmp(buf, "mega man x") == 0);

	// head
	assert(ScraperTitle_head("Final Fantasy VII: Remake", false, buf, sizeof(buf)));
	assert(strcmp(buf, "final fantasy 7") == 0);
	assert(!ScraperTitle_head("Tetris: Worlds", false, buf, sizeof(buf))); // one-word head rejected
}

static void test_libretro(void) {
	const char* sys[LIBRETRO_MAX_SYSTEMS];
	assert(Libretro_systems("GBA", "/Roms/GBA/Game.gba", sys) == 1);
	assert(strcmp(sys[0], "Nintendo - Game Boy Advance") == 0);

	// MD refinement by extension
	assert(Libretro_systems("MD", "/Roms/MD/Sonic.gg", sys) == 1);
	assert(strcmp(sys[0], "Sega - Game Gear") == 0);
	assert(Libretro_systems("MD", "/Roms/MD/SonicCD.chd", sys) == 1);
	assert(strcmp(sys[0], "Sega - Mega-CD - Sega CD") == 0);

	// DC zip -> NAOMI/Atomiswave
	assert(Libretro_systems("DC", "/Roms/DC/mvc2.zip", sys) == 3);
	assert(strcmp(sys[0], "Sega - Naomi") == 0);

	// Excluded / unmapped
	assert(Libretro_systems("PORTS", "/Roms/PORTS/Celeste.sh", sys) == 0);
	assert(Libretro_systems("P8", "/Roms/P8/Celeste.p8.png", sys) == 0);

	// Clean name & URL
	char buf[512];
	Libretro_cleanName("A: B/C & D?", buf, sizeof(buf));
	assert(strcmp(buf, "A_ B_C _ D_") == 0);
	Libretro_imageUrl("Nintendo - Game Boy", LIBRETRO_FOLDER_BOX, "Tetris (World)", buf, sizeof(buf));
	assert(strcmp(buf, "https://thumbnails.libretro.com/Nintendo%20-%20Game%20Boy/Named_Boxarts/Tetris%20%28World%29.png") == 0);

	// Candidates
	char cands[LIBRETRO_MAX_CANDIDATES][256];
	int nc = Libretro_candidates("Final Fantasy VII.m3u", "/Roms/PS/Final Fantasy VII.m3u", false, cands);
	assert(nc == 2);
	assert(strcmp(cands[0], "Final Fantasy VII") == 0);
	assert(strcmp(cands[1], "Final Fantasy VII (Disc 1)") == 0);

	// Listing parse + ranking (USA > Europe > Japan, Beta/Proto/[b] penalized)
	const char* html =
		"<a href=\"../\">Parent</a>"
		"<a href=\"Advance%20Wars%20%28Japan%29.png\">jp</a>"
		"<a href=\"Advance%20Wars%20%28USA%29%20%28Beta%29.png\">beta</a>"
		"<a href=\"Advance%20Wars%20%28Europe%29.png\">eu</a>"
		"<a href=\"Advance%20Wars%20%28USA%29.png\">us</a>"
		"<a href=\"Legend%20of%20Zelda%2C%20The%20-%20A%20Link%20to%20the%20Past%20%28USA%29.png\">zelda</a>";
	LibretroListing list;
	assert(Libretro_parseListing(html, &list));
	assert(list.count == 5);
	const char* hit = Libretro_bestListed("Advance Wars", &list);
	assert(hit && strcmp(hit, "Advance Wars (USA)") == 0);
	hit = Libretro_bestListed("The Legend of Zelda: A Link to the Past", &list);
	assert(hit && strcmp(hit, "Legend of Zelda, The - A Link to the Past (USA)") == 0);
	Libretro_freeListing(&list);
}

static void test_sgdb(void) {
	char url[512];
	Sgdb_searchUrl("Super Metroid (USA) v1.1", url, sizeof(url));
	assert(strcmp(url, "https://www.steamgriddb.com/api/v2/search/autocomplete/Super%20Metroid") == 0);

	// Game matching: verified wins within tier; head match requires first result
	const char* games_json =
		"{\"success\":true,\"data\":["
		"{\"id\":10,\"name\":\"Super Metroid\",\"verified\":false},"
		"{\"id\":20,\"name\":\"Super Metroid\",\"verified\":true},"
		"{\"id\":30,\"name\":\"Super Metroid: Redux\",\"verified\":true}"
		"]}";
	SgdbGame games[16];
	int ng = Sgdb_parseGames(games_json, games, 16);
	assert(ng == 3);
	assert(Sgdb_matchGame(games, ng, "Super Metroid (USA)") == 20);

	// Asset filtering & ranking: rejects nsfw/webm/wrong aspect; picks highest score then lowest id
	const char* assets_json =
		"{\"success\":true,\"data\":["
		"{\"id\":1,\"url\":\"https://cdn/bad.png\",\"width\":512,\"height\":512,\"mime\":\"image/png\",\"score\":99,\"nsfw\":true},"
		"{\"id\":2,\"url\":\"https://cdn/anim.webm\",\"width\":512,\"height\":512,\"mime\":\"image/png\",\"score\":90},"
		"{\"id\":3,\"url\":\"https://cdn/tall.png\",\"width\":600,\"height\":900,\"mime\":\"image/png\",\"score\":50},"
		"{\"id\":5,\"url\":\"https://cdn/sq2.png\",\"width\":512,\"height\":512,\"mime\":\"image/png\",\"score\":12},"
		"{\"id\":4,\"url\":\"https://cdn/sq1.png\",\"width\":1024,\"height\":1024,\"mime\":\"image/png\",\"score\":12}"
		"]}";
	SgdbAsset assets[16];
	int na = Sgdb_parseAssets(assets_json, assets, 16);
	assert(na == 5);
	int best_sq = Sgdb_bestAsset(assets, na, SGDB_SLOT_SQUARE);
	assert(best_sq == 4 && assets[best_sq].id == 4); // tie on score 12 -> lower id 4 wins
	int best_port = Sgdb_bestAsset(assets, na, SGDB_SLOT_PORTRAIT);
	assert(best_port == 2 && assets[best_port].id == 3);
	assert(Sgdb_bestAsset(assets, na, SGDB_SLOT_HERO) == -1);
}

static void test_info(const char* tmpdir) {
	char out_png[512], info_path[512];
	snprintf(out_png, sizeof(out_png), "%s/Roms/SNES/.media/Super Metroid.png", tmpdir);
	Scraper_infoPath(out_png, info_path, sizeof(info_path));
	char want[512];
	snprintf(want, sizeof(want), "%s/Roms/SNES/.media/info/Super Metroid.json", tmpdir);
	assert(strcmp(info_path, want) == 0);

	ScraperGameInfo gi;
	memset(&gi, 0, sizeof(gi));
	snprintf(gi.ss_id, sizeof(gi.ss_id), "1234");
	snprintf(gi.synopsis, sizeof(gi.synopsis), "Samus returns to Zebes.");
	snprintf(gi.genre, sizeof(gi.genre), "Action / Adventure");
	snprintf(gi.year, sizeof(gi.year), "1994");
	snprintf(gi.publisher, sizeof(gi.publisher), "Nintendo");
	snprintf(gi.lang, sizeof(gi.lang), "en");
	gi.has_info = true;

	assert(ScraperInfo_save(out_png, &gi, 42));

	FILE* f = fopen(info_path, "rb");
	assert(f);
	char buf[2048];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';

	cJSON* root = cJSON_Parse(buf);
	assert(root);
	assert(strcmp(cJSON_GetObjectItem(root, "genre")->valuestring, "Action / Adventure") == 0);
	assert(strcmp(cJSON_GetObjectItem(root, "year")->valuestring, "1994") == 0);
	assert(strcmp(cJSON_GetObjectItem(root, "publisher")->valuestring, "Nintendo") == 0);
	assert(strcmp(cJSON_GetObjectItem(root, "ssId")->valuestring, "1234") == 0);
	assert(strcmp(cJSON_GetObjectItem(root, "sgdbId")->valuestring, "42") == 0);
	assert(cJSON_GetObjectItem(root, "fetchedAt")->valuedouble > 0);
	cJSON_Delete(root);
}

int main(void) {
	char tmpdir[256];
	snprintf(tmpdir, sizeof(tmpdir), "/tmp/nx_test_scraper_sources_%d", (int)getpid());
	char cmd[512];
	snprintf(cmd, sizeof(cmd), "mkdir -p '%s'", tmpdir);
	assert(system(cmd) == 0);

	test_creds(tmpdir);
	test_title();
	test_libretro();
	test_sgdb();
	test_info(tmpdir);

	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
	assert(system(cmd) == 0);
	printf("test_scraper_sources: all tests passed\n");
	return 0;
}
