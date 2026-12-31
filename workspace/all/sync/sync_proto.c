#include "sync_proto.h"
#include "folder_tag.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// Folders that match the state patterns below but hold settings, caches or
// per-device data: app settings (music/media player), PortMaster's HOME,
// per-device emulator configs, the art cache, the DC netplay save backup, and
// what the retired standalone N64 and Dreamcast emulators left behind.
const char* const sync_shared_rules[] = {
	"- ._*",
	"- .DS_Store",
	"- /music-player/",
	"- /media-player/",
	"- /PORTS-portmaster/",
	"- /*-*/config/",
	"- /DC-flycast/*/", // the core's states sit at the top; folders are the standalone's and netplay's
	"- /DC-flycast/nx-seeded.txt",
	"- /N64-mupen64plus/",
	"- /.minui/placeholders/",
	"+ /.minui/",
	"+ /.minui/*/",
	"+ /.minui/*/**",
	// rsync's * matches a leading dot: no other dot-folder passes as a state one.
	"- /.*",
	"+ /*-*/",
	"+ /*-*/**",
	"- *",
	NULL,
};

bool sync_parse_payload(const char* buf, size_t len, SyncPeer* out) {
	memset(out, 0, sizeof(*out));
	size_t slen = strnlen(buf, len);

	char text[64];
	if (slen >= sizeof(text))
		return false;
	memcpy(text, buf, slen);
	text[slen] = '\0';

	char flag = '\0';
	char* colon = strrchr(text, ':');
	if (colon && strlen(colon + 1) <= 1) {
		flag = colon[1];
		*colon = '\0';
	}
	out->roms = (flag == 'R' || flag == 'C');
	out->client_only = (flag == 'c' || flag == 'C');

	size_t tlen = strlen(SYNC_PAYLOAD_TRAILER);
	if (slen < len && len - slen - 1 == tlen && !memcmp(buf + slen + 1, SYNC_PAYLOAD_TRAILER, tlen))
		out->filters = true;
	if (out->client_only)
		out->filters = true;

	struct in_addr addr;
	if (strlen(text) >= sizeof(out->ip) || inet_pton(AF_INET, text, &addr) != 1) {
		memset(out, 0, sizeof(*out));
		return false;
	}
	strcpy(out->ip, text);
	return true;
}

int sync_format_payload(char* out, size_t size, const char* prefix, const char* ip, bool roms) {
	int n = snprintf(out, size, "%s%s:%s", prefix, ip, roms ? "R" : "0");
	if (n < 0)
		return -1;
	size_t tlen = strlen(SYNC_PAYLOAD_TRAILER);
	if ((size_t)n + 1 + tlen > size)
		return -1;
	memcpy(out + n + 1, SYNC_PAYLOAD_TRAILER, tlen);
	return n + 1 + (int)tlen;
}

static uint32_t ip_host_order(const char* ip) {
	struct in_addr a;
	if (inet_pton(AF_INET, ip, &a) != 1)
		return 0;
	return ntohl(a.s_addr);
}

bool sync_is_server(bool own_client_only, bool peer_client_only, const char* own_ip, const char* peer_ip) {
	if (peer_client_only != own_client_only)
		return peer_client_only;
	return ip_host_order(own_ip) < ip_host_order(peer_ip);
}

SyncMsg sync_msg_kind(const char* buf) {
	if (!strncmp(buf, HELLO_MSG, strlen(HELLO_MSG)))
		return SYNC_MSG_HELLO;
	if (!strncmp(buf, ACK_MSG, strlen(ACK_MSG)))
		return SYNC_MSG_ACK;
	if (!strcmp(buf, READY_MSG))
		return SYNC_MSG_READY;
	if (!strcmp(buf, DONE_MSG))
		return SYNC_MSG_DONE;
	if (!strcmp(buf, FAIL_MSG))
		return SYNC_MSG_FAIL;
	return SYNC_MSG_OTHER;
}

// The peer's address gets a line of its own: with it, the question is too
// wide for the Brick's screen at the large font.
int sync_confirm_text(char* out, size_t size, const char* peer_ip, const char* own_ip) {
	int n = snprintf(out, size, "Sync with the device at\n%s?\n\nThis device: %s", peer_ip, own_ip);
	return n < 0 || (size_t)n >= size ? -1 : n;
}

bool sync_clock_is_set(time_t now) {
	return now >= SYNC_CLOCK_FLOOR;
}

int sync_clock_text(char* out, size_t size, const struct tm* local, bool set) {
	static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
										 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
	int n = snprintf(out, size, "Time here: %d %s %d, %02d:%02d\n%s", local->tm_mday, months[local->tm_mon % 12],
					 local->tm_year + 1900, local->tm_hour, local->tm_min,
					 set ? "The save with the later time wins."
						 : "This clock is not set: an older save can\nreplace a newer one. Set the date first.");
	return n < 0 || (size_t)n >= size ? -1 : n;
}

bool sync_ip_is_cable(const char* ip) {
	struct in_addr a;
	if (inet_pton(AF_INET, ip, &a) != 1)
		return false;
	return (ntohl(a.s_addr) & 0xfffffffc) == ip_host_order(SYNC_CABLE_NET);
}

// first: put before the rules, "" for nothing.
static int join_rules(char* out, size_t size, const char* first, const char* before, const char* after) {
	size_t used = strlen(first);
	if (used >= size)
		return -1;
	memcpy(out, first, used + 1);
	for (int i = 0; sync_shared_rules[i]; i++) {
		int n = snprintf(out + used, size - used, "%s%s%s%s", used ? " " : "", before,
						 sync_shared_rules[i], after);
		if (n < 0 || (size_t)n >= size - used)
			return -1;
		used += n;
	}
	return (int)used;
}

int sync_shared_client_args(char* out, size_t size) {
	// Folders this side must not send or fetch: the video player's, and the
	// native PICO-8's, whose own data goes with each device's PICO-8 files. Not
	// in the daemon's filter, which would fail a peer that still sends them.
	return join_rules(out, size, "--filter='- /video-player/' --filter='- /P8-native/'", "--filter='", "'");
}

int sync_shared_daemon_filter(char* out, size_t size) {
	return join_rules(out, size, "", "", "");
}

bool sync_names_add(SyncNames* l, const char* name) {
	if (l->count == l->cap) {
		int cap = l->cap ? l->cap * 2 : 16;
		char** items = realloc(l->items, cap * sizeof(*items));
		if (!items)
			return false;
		l->items = items;
		l->cap = cap;
	}
	char* copy = strdup(name);
	if (!copy)
		return false;
	l->items[l->count++] = copy;
	return true;
}

int sync_names_find(const SyncNames* l, const char* name) {
	for (int i = 0; i < l->count; i++)
		if (!strcmp(l->items[i], name))
			return i;
	return -1;
}

int sync_names_find_ci(const SyncNames* l, const char* name) {
	for (int i = 0; i < l->count; i++)
		if (!strcasecmp(l->items[i], name))
			return i;
	return -1;
}

bool sync_names_has_ci(const SyncNames* l, const char* name) {
	return sync_names_find_ci(l, name) >= 0;
}

void sync_names_free(SyncNames* l) {
	for (int i = 0; i < l->count; i++)
		free(l->items[i]);
	free(l->items);
	memset(l, 0, sizeof(*l));
}

bool sync_console_display(const char* folder, char* out, size_t size) {
	return folderConsoleDisplay(folder, true, out, size);
}

bool sync_is_sibling(const char* a, const char* b) {
	char da[256], db[256];
	return strcmp(a, b) != 0 && sync_console_display(a, da, sizeof(da)) && sync_console_display(b, db, sizeof(db)) &&
		   !strcmp(da, db);
}

bool sync_is_game_name(const char* name) {
	return !folderEntryHidden(name, false);
}

// Advances *p past one run of non-space characters; its length.
static size_t list_token(const char** p) {
	const char* s = *p;
	while (**p && **p != ' ')
		(*p)++;
	return *p - s;
}

bool sync_list_line_name(const char* line, char* out, size_t size, bool* is_dir) {
	const char* p = line;
	const char* perms = p;
	if (list_token(&p) != 10 || !strchr("-dlcbps", perms[0]))
		return false;
	while (*p == ' ')
		p++;
	if (!list_token(&p)) // size
		return false;
	while (*p == ' ')
		p++;
	const char* date = p;
	if (list_token(&p) != 10 || date[4] != '/' || date[7] != '/' || *p != ' ')
		return false;
	const char* time = ++p;
	if (list_token(&p) != 8 || time[2] != ':' || time[5] != ':' || *p != ' ')
		return false;
	const char* name = ++p;
	size_t len = strcspn(name, "\r\n");
	if (perms[0] == 'l') {
		const char* arrow = strstr(name, " -> ");
		if (arrow && (size_t)(arrow - name) < len)
			len = arrow - name;
	}
	if (!len || (len == 1 && name[0] == '.') || len >= size)
		return false;
	memcpy(out, name, len);
	out[len] = '\0';
	*is_dir = perms[0] == 'd';
	return true;
}

// wild: a backslash before each of \ * ? [; false copies pattern as it is.
static int escape_pattern(const char* pattern, bool wild, char* out, size_t size) {
	size_t used = 0;
	for (const char* p = pattern; *p; p++) {
		bool esc = wild && strchr("\\*?[", *p);
		if (used + esc + 1 >= size)
			return -1;
		if (esc)
			out[used++] = '\\';
		out[used++] = *p;
	}
	out[used] = '\0';
	return (int)used;
}

int sync_escape_pattern(const char* pattern, char* out, size_t size) {
	return escape_pattern(pattern, strpbrk(pattern, "*?[") != NULL, out, size);
}

int sync_sibling_excludes(const char* folder, const SyncNames* sender_x, const SyncNames* receiver_x,
						  const SyncNames* receiver_siblings, SyncNames* out) {
	int added = 0;
	for (int i = 0; i < sender_x->count; i++) {
		const char* name = sender_x->items[i];
		if (!sync_is_game_name(name) || strpbrk(name, "\r\n"))
			continue;
		if (!sync_names_has_ci(receiver_siblings, name) || sync_names_has_ci(receiver_x, name))
			continue;
		char path[1024], pattern[2048];
		int n = snprintf(path, sizeof(path), "/%s/%s", folder, name);
		if (n < 0 || (size_t)n >= sizeof(path) || sync_escape_pattern(path, pattern, sizeof(pattern)) < 0)
			return -1;
		if (!sync_names_add(out, pattern))
			return -1;
		added++;
	}
	return added;
}

int sync_phase_count(bool roms) {
	return roms ? SYNC_PHASE_ROMS_PULL : SYNC_PHASE_COLLECTIONS;
}

bool sync_is_bios_phase(int phase) {
	return phase == SYNC_PHASE_BIOS_PUSH || phase == SYNC_PHASE_BIOS_PULL;
}

bool sync_is_roms_phase(int phase) {
	return phase == SYNC_PHASE_ROMS_PUSH || phase == SYNC_PHASE_ROMS_PULL;
}

bool sync_line_is_unknown_module(const char* line) {
	return strstr(line, SYNC_RSYNC_UNKNOWN_MODULE) != NULL;
}

bool sync_phase_skippable(int phase, int exit_code, bool unknown_module) {
	return (sync_is_bios_phase(phase) || phase == SYNC_PHASE_COLLECTIONS) && exit_code == SYNC_RSYNC_EXIT_START &&
		   unknown_module;
}

bool sync_is_collection_name(const char* name) {
	size_t len = strlen(name);
	size_t ext = strlen(".txt");
	return len > ext && !strcasecmp(name + len - ext, ".txt") && sync_is_game_name(name) && !strchr(name, '/');
}

bool sync_text_lines(const char* text, size_t len, SyncNames* out) {
	size_t start = 0;
	while (start < len) {
		const char* nl = memchr(text + start, '\n', len - start);
		size_t end = nl ? (size_t)(nl - text) : len;
		size_t n = end - start;
		if (n && text[end - 1] == '\r')
			n--;
		char* line = malloc(n + 1);
		if (!line)
			return false;
		memcpy(line, text + start, n);
		line[n] = '\0';
		bool ok = sync_names_add(out, line);
		free(line);
		if (!ok)
			return false;
		start = end + 1;
	}
	return true;
}

int sync_read_capped(FILE* fp, size_t max, char** buf, size_t* len) {
	char* data = NULL;
	size_t used = 0, cap = 0;
	char chunk[4096];
	size_t n;
	int ret = 0;
	*buf = NULL;
	*len = 0;
	while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
		if (used + n > max) {
			ret = 1;
			break;
		}
		if (used + n + 1 > cap) {
			size_t want = cap ? cap * 2 : sizeof(chunk) * 2;
			while (want < used + n + 1)
				want *= 2;
			char* grown = realloc(data, want);
			if (!grown) {
				ret = -1;
				break;
			}
			data = grown;
			cap = want;
		}
		memcpy(data + used, chunk, n);
		used += n;
	}
	if (ret == 0 && ferror(fp))
		ret = -1;
	if (ret == 0 && !data && !(data = malloc(1)))
		ret = -1;
	if (ret != 0) {
		free(data);
		return ret;
	}
	data[used] = '\0';
	*buf = data;
	*len = used;
	return 0;
}

bool sync_text_is_lines(const char* text, size_t len) {
	return !memchr(text, '\0', len);
}

static bool line_is_blank(const char* line) {
	for (; *line; line++)
		if (!isspace((unsigned char)*line))
			return false;
	return true;
}

int sync_merge_lines(const SyncNames* mine, const SyncNames* theirs, SyncNames* out) {
	for (int i = 0; i < mine->count; i++)
		if (!sync_names_add(out, mine->items[i]))
			return -1;
	int added = 0;
	for (int i = 0; i < theirs->count; i++) {
		const char* line = theirs->items[i];
		// out holds mine and what was added so far: a line goes in once.
		if (line_is_blank(line) || sync_names_find(out, line) >= 0)
			continue;
		if (!sync_names_add(out, line))
			return -1;
		added++;
	}
	return added;
}

bool sync_is_map_name(const char* name) {
	return !strcasecmp(name, "map.txt");
}

bool sync_is_ports_folder(const char* folder) {
	char tag[16];
	return folderTag(folder, tag, sizeof(tag), 0) && !strcasecmp(tag, "PORTS");
}

bool sync_ports_folders(const SyncNames* folders, SyncNames* out) {
	for (int i = 0; i < folders->count; i++)
		if (sync_is_ports_folder(folders->items[i]) && sync_names_find(out, folders->items[i]) < 0 &&
			!sync_names_add(out, folders->items[i]))
			return false;
	return true;
}

// The length of a map line's key, 0 when the line names nothing. The rule is
// MapAlias_parseLine's (common/map_alias.c), so a line the launcher ignores
// has no key: a tab that isn't the first character, then a name (up to a second
// tab) that isn't blank.
static size_t map_key_len(const char* line) {
	const char* tab = strchr(line, '\t');
	if (!tab)
		return 0;
	for (const char* p = tab + 1; *p && *p != '\t'; p++)
		if (!isspace((unsigned char)*p))
			return (size_t)(tab - line);
	return 0;
}

static bool map_has_key(const SyncNames* lines, const char* key, size_t len) {
	for (int i = 0; i < lines->count; i++)
		if (!strncmp(lines->items[i], key, len) && map_key_len(lines->items[i]) == len)
			return true;
	return false;
}

int sync_map_merge(const SyncNames* newer, const SyncNames* older, SyncNames* out) {
	for (int i = 0; i < newer->count; i++)
		if (!sync_names_add(out, newer->items[i]))
			return -1;
	int added = 0;
	for (int i = 0; i < older->count; i++) {
		const char* line = older->items[i];
		size_t len = map_key_len(line);
		// out holds newer and what was added so far: a key goes in once.
		if (!len || map_has_key(out, line, len))
			continue;
		if (!sync_names_add(out, line))
			return -1;
		added++;
	}
	return added;
}

bool sync_lines_equal(const SyncNames* a, const SyncNames* b) {
	if (a->count != b->count)
		return false;
	for (int i = 0; i < a->count; i++)
		if (strcmp(a->items[i], b->items[i]))
			return false;
	return true;
}

// Appends "<before>/<folder><after>" for each Ports folder. The folder is always
// escaped: rsync reads a backslash as an escape in any pattern with a wildcard,
// and after holds one.
static int add_ports_rules(const SyncNames* ports, const char* before, const char* after, SyncNames* out) {
	for (int i = 0; i < ports->count; i++) {
		char folder[1024], rule[1200];
		if (strpbrk(ports->items[i], "\r\n"))
			continue;
		if (escape_pattern(ports->items[i], true, folder, sizeof(folder)) < 0)
			return -1;
		int n = snprintf(rule, sizeof(rule), "%s/%s%s", before, folder, after);
		if (n < 0 || (size_t)n >= sizeof(rule) || !sync_names_add(out, rule))
			return -1;
	}
	return 0;
}

int sync_roms_map_rules(const SyncNames* ports, SyncNames* out) {
	if (add_ports_rules(ports, "+ ", "/*/" SYNC_MAP_NAME_PATTERN, out) < 0 ||
		add_ports_rules(ports, "+ ", "/*/**/" SYNC_MAP_NAME_PATTERN, out) < 0)
		return -1;
	return sync_names_add(out, "- " SYNC_MAP_NAME_PATTERN) ? 0 : -1;
}

int sync_maps_pull_rules(const SyncNames* ports, SyncNames* out) {
	if (!sync_names_add(out, "- /*/.media/") || add_ports_rules(ports, "- ", "/*/", out) < 0)
		return -1;
	return sync_names_add(out, "+ */") && sync_names_add(out, "+ " SYNC_MAP_NAME_PATTERN) &&
				   sync_names_add(out, "- *")
			   ? 0
			   : -1;
}

// One of rsync's \#ooo escapes (a byte as three octal digits) at p: its value,
// or -1.
static int octal_escape(const char* p) {
	if (p[0] != '\\' || p[1] != '#')
		return -1;
	int v = 0;
	for (int i = 2; i < 5; i++) {
		if (p[i] < '0' || p[i] > '7')
			return -1;
		v = v * 8 + (p[i] - '0');
	}
	return v > 0 && v < 256 ? v : -1;
}

bool sync_itemize_replaced(const char* line, char* name, size_t size) {
	// "%i" is 11 characters: "<" sent, "f" a file, then what differs ("+" in
	// all nine places for a file the other side lacks).
	if (strncmp(line, "<f", 2) || line[2] == '+' || strcspn(line, " ") != 11 || line[11] != ' ' || !line[12])
		return false;
	size_t used = 0;
	for (const char* p = line + 12; *p;) {
		int c = octal_escape(p);
		if (used + 1 >= size)
			return false;
		name[used++] = (char)(c >= 0 ? c : (unsigned char)*p);
		p += c >= 0 ? 5 : 1;
	}
	name[used] = '\0';
	return true;
}

int sync_backup_prune_count(const long long* sizes, int count, long long max) {
	long long total = 0;
	for (int i = 0; i < count; i++)
		total += sizes[i];
	int n = 0;
	while (n < count - 1 && total > max)
		total -= sizes[n++];
	return n;
}

int sync_backup_session_number(const char* name) {
	// Digits (at least four), then "_YYYY-MM-DD_HHMM".
	size_t digits = strspn(name, "0123456789");
	if (digits < 4 || digits > 9)
		return -1;
	const char* shape = "_dddd-dd-dd_dddd";
	const char* p = name + digits;
	for (; *shape; shape++, p++)
		if (*shape == 'd' ? !isdigit((unsigned char)*p) : *p != *shape)
			return -1;
	return *p ? -1 : atoi(name);
}

int sync_backup_session_name(char* out, size_t size, int number, const struct tm* local) {
	int n = snprintf(out, size, "%04d_%04d-%02d-%02d_%02d%02d", number, local->tm_year + 1900, local->tm_mon + 1,
					 local->tm_mday, local->tm_hour, local->tm_min);
	return n < 0 || (size_t)n >= size ? -1 : n;
}

int sync_parse_progress2(const char* line, int* transferred, int* done, int* total) {
	int got = 0;
	// xfr#N: files actually transferred
	const char* x = strstr(line, "xfr#");
	if (x) {
		int n = 0;
		if (sscanf(x + 4, "%d", &n) == 1) {
			*transferred = n;
			got |= SYNC_PROGRESS_XFR;
		}
	}

	// to-chk=X/Y (older rsync: to-check=): remaining/total scanned
	const char* p = strstr(line, "to-chk=");
	if (!p)
		p = strstr(line, "to-check=");
	if (!p)
		return got;

	p = strchr(p, '=');
	if (!p)
		return got;
	p++;

	int remaining = 0, all = 0;
	if (sscanf(p, "%d/%d", &remaining, &all) == 2 && all > 0) {
		*total = all;
		*done = all - remaining;
		got |= SYNC_PROGRESS_CHK;
	}
	return got;
}

const char* sync_daemon_log_shown(char* msg) {
	if (strncmp(msg, "send ", 5) == 0 || strncmp(msg, "recv ", 5) == 0) {
		char* path = msg + 5;
		char* tail = strrchr(path, '(');
		if (tail && tail > path && tail[-1] == ' ') {
			const char* p = tail + 1;
			while (*p >= '0' && *p <= '9')
				p++;
			if (p > tail + 1 && strcmp(p, " bytes)") == 0)
				tail[-1] = '\0';
		}
		return *path ? path : NULL;
	}
	// The reason sits at the end of a long line, past what a row shows.
	if (strstr(msg, "No space left on device"))
		return "ERROR: SD card is full";
	// A client lists a folder to learn whether it is there: a missing one is no error.
	if (strncmp(msg, "rsync: ", 7) == 0)
		return strstr(msg, "No such file or directory") ? NULL : msg;
	if (strncmp(msg, "rsync error: ", 13) == 0)
		return strstr(msg, "(code 23)") ? NULL : msg; // its cause has its own "rsync: " line
	if (strncmp(msg, "ERROR: ", 7) == 0 || strncmp(msg, "@ERROR", 6) == 0 || strncmp(msg, "rsync denied ", 13) == 0)
		return msg;
	return NULL;
}

char* sync_read_line_cr(char* buf, int size, FILE* fp) {
	int i = 0;
	int c;
	while (i < size - 1) {
		c = fgetc(fp);
		if (c == EOF) {
			if (i == 0)
				return NULL;
			break;
		}
		if (c == '\r' || c == '\n') {
			if (i > 0)
				break;
			continue; // skip leading \r\n
		}
		buf[i++] = (char)c;
	}
	buf[i] = '\0';
	return buf;
}

char* sync_tail_line(char* buf, int size, FILE* fp) {
	clearerr(fp);
	return fgets(buf, size, fp);
}
