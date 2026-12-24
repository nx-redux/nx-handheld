// The session file launch.sh sources: writing it, and reading it back for the teardown.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wizard.h"

static void fput_shq(FILE* fp, const char* key, const char* val) {
	fprintf(fp, "%s='", key);
	for (const char* c = val; *c; c++)
		if (*c == '\'')
			fputs("'\\''", fp);
		else
			fputc(*c, fp);
	fputs("'\n", fp);
}

int wizard_write_session(const char* path, const WizSession* s, const char* game, const char* caps) {
	FILE* fp = fopen(path, "w");
	if (!fp)
		return -1;
	fprintf(fp, "NETPLAY_ROLE=%s\nNETPLAY_PEER_IP=%s\nNETPLAY_MODE=%s\n",
			s->role, s->peer_ip, s->mode);
	fprintf(fp, "NETPLAY_PLAYER=%d\nNETPLAY_NUM_PLAYERS=%d\n",
			s->player_num, s->num_players);
	fput_shq(fp, "NETPLAY_GAME", game);
	fput_shq(fp, "NETPLAY_PREV_SSID", s->prev_ssid);
	fput_shq(fp, "NETPLAY_PEER_CAPS", s->peer_caps);
	fput_shq(fp, "NETPLAY_CAPS", caps ? caps : "");

	// A short write (tmpfs ENOSPC/EIO) must not read as success: exit 0 is the
	// hard "start with netplay" contract, and launch.sh would then source a
	// truncated file while --cleanup restored nothing. Errors surface at fclose
	// as often as at fprintf, so check both.
	int failed = (ferror(fp) != 0);
	if (fclose(fp) != 0)
		failed = 1;

	if (failed) {
		unlink(path);
		return -1;
	}

	return 0;
}

// Reverse of fput_shq: drop the wrapping single quotes and turn '\'' back into
// a literal quote. Not a shell parser — it only handles what fput_shq emits.
static void shq_unescape(const char* src, char* out, size_t out_size) {
	size_t o = 0;
	const char* c = src;

	if (*c == '\'')
		c++;

	while (*c && o + 1 < out_size) {
		if (*c == '\'') {
			if (c[1] == '\\' && c[2] == '\'' && c[3] == '\'') {
				out[o++] = '\'';
				c += 4;
				continue;
			}
			break; // closing quote
		}
		out[o++] = *c++;
	}

	out[o] = '\0';
}

// Copy KEY=value into out when line starts with key. quoted = written by
// fput_shq. Leaves out untouched on a non-match.
static void take_key(const char* line, const char* key, char* out, size_t out_size, bool quoted) {
	size_t klen = strlen(key);
	if (strncmp(line, key, klen) != 0 || line[klen] != '=')
		return;

	const char* val = line + klen + 1;
	if (quoted) {
		shq_unescape(val, out, out_size);
	} else {
		strncpy(out, val, out_size - 1);
		out[out_size - 1] = '\0';
	}
}

// NETPLAY_GAME is written for launch.sh but not read back: WizSession has no
// field for it and nothing on the cleanup path needs the title.
//
// Returns -1 for a missing file AND for one that yielded no role/mode: a
// zero-byte or truncated session is indistinguishable from none as far as
// teardown goes, and acting on half of one is worse than acting on nothing.
int wizard_read_session(const char* path, WizSession* s) {
	FILE* fp = fopen(path, "r");
	if (!fp)
		return -1;

	memset(s, 0, sizeof(*s));

	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		int len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = '\0';

		take_key(line, "NETPLAY_ROLE", s->role, sizeof(s->role), false);
		take_key(line, "NETPLAY_PEER_IP", s->peer_ip, sizeof(s->peer_ip), false);
		take_key(line, "NETPLAY_MODE", s->mode, sizeof(s->mode), false);
		take_key(line, "NETPLAY_PREV_SSID", s->prev_ssid, sizeof(s->prev_ssid), true);
		{
			char tmp[8] = {0};
			take_key(line, "NETPLAY_PLAYER", tmp, sizeof(tmp), false);
			if (tmp[0])
				s->player_num = atoi(tmp);
		}
		{
			char tmp[8] = {0};
			take_key(line, "NETPLAY_NUM_PLAYERS", tmp, sizeof(tmp), false);
			if (tmp[0])
				s->num_players = atoi(tmp);
		}
	}

	fclose(fp);

	// Role and mode are what teardown dispatches on; without them there is no
	// session, whatever the file contained.
	if (!s->role[0] || !s->mode[0])
		return -1;

	return 0;
}
