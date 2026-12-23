// Host test for common/minarch_cfg.c: MinarchCfg_getValue, tier lock/unlock,
// parseLine, peekLine, and userPath.
#include <stdio.h>
#include <string.h>
#include "minarch_cfg.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

int main(void) {
	char v[256];
	int lock;

	CHECK(MinarchCfg_getValue("a = 1\nkey = hello\nb = 2\n", "key", v, sizeof(v), NULL) && !strcmp(v, "hello"), "plain key");
	CHECK(MinarchCfg_getValue("key = first", "key", v, sizeof(v), NULL) && !strcmp(v, "first"), "key on the first line, no newline");
	CHECK(!MinarchCfg_getValue("a = 1\n", "key", v, sizeof(v), NULL), "missing key");
	CHECK(!MinarchCfg_getValue("", "key", v, sizeof(v), NULL), "empty cfg");

	// anchoring: substrings inside other keys or values never match
	CHECK(!MinarchCfg_getValue("key_suffix = x\n", "key", v, sizeof(v), NULL), "longer key (suffix) does not match");
	CHECK(!MinarchCfg_getValue("prefix_key = x\n", "key", v, sizeof(v), NULL), "longer key (prefix) does not match");
	CHECK(!MinarchCfg_getValue("other = key = x\n", "key", v, sizeof(v), NULL), "key inside a value does not match");
	CHECK(MinarchCfg_getValue("my_key = 1\nkey = 2\n", "key", v, sizeof(v), NULL) && !strcmp(v, "2"), "skips a false hit, finds the line");
	CHECK(!MinarchCfg_getValue("key=1\n", "key", v, sizeof(v), NULL), "needs \" = \"");
	CHECK(!MinarchCfg_getValue(" key = 1\n", "key", v, sizeof(v), NULL), "indented key does not match");

	// the '-' lock prefix
	lock = 0;
	CHECK(MinarchCfg_getValue("a = 1\n-key = 5\n", "key", v, sizeof(v), &lock) && !strcmp(v, "5") && lock == 1, "-key sets lock");
	lock = 0;
	CHECK(MinarchCfg_getValue("key = 5\n", "key", v, sizeof(v), &lock) && lock == 0, "no prefix leaves lock");
	lock = 7;
	CHECK(MinarchCfg_getValue("key = 5\n", "key", v, sizeof(v), &lock) && lock == 7, "lock is only ever set, not cleared");
	CHECK(MinarchCfg_getValue("-key = 5\n", "key", v, sizeof(v), NULL) && !strcmp(v, "5"), "-key with a NULL lock");
	lock = 0;
	CHECK(!MinarchCfg_getValue("x-key = 5\n", "key", v, sizeof(v), &lock) && lock == 0, "'-' mid-line is not a lock marker");

	// line endings
	CHECK(MinarchCfg_getValue("key = crlf\r\nb = 2\r\n", "key", v, sizeof(v), NULL) && !strcmp(v, "crlf"), "CRLF: no trailing \\r");
	CHECK(MinarchCfg_getValue("a = 1\r\nkey = x\r\n", "key", v, sizeof(v), NULL) && !strcmp(v, "x"), "CRLF: anchored after \\r\\n");
	CHECK(MinarchCfg_getValue("key = \nb = 2\n", "key", v, sizeof(v), NULL) && !strcmp(v, ""), "empty value");
	CHECK(MinarchCfg_getValue("key = a b = c\n", "key", v, sizeof(v), NULL) && !strcmp(v, "a b = c"), "value keeps spaces and '='");

	// tier intra-layer unlock (dev clears base '-' lock)
	{
		MinarchCfgTier tier = {.base = "-vb_opt = on\n-sticky = 1\n", .dev = "vb_opt = off\n"};
		bool locked = true;
		CHECK(MinarchCfg_getTierValue(&tier, "vb_opt", v, sizeof(v), &locked) && !strcmp(v, "off") && !locked,
			  "dev without '-' unlocks base '-' lock");
		locked = false;
		CHECK(MinarchCfg_getTierValue(&tier, "sticky", v, sizeof(v), &locked) && !strcmp(v, "1") && locked,
			  "base '-' lock inherited when absent in dev");
	}

	// userPath formatting
	{
		char p[128];
		CHECK(MinarchCfg_userPath("/cfg", NULL, NULL, p, sizeof(p)) && !strcmp(p, "/cfg/minarch.cfg"), "console path no dev");
		CHECK(MinarchCfg_userPath("/cfg", NULL, "brick", p, sizeof(p)) && !strcmp(p, "/cfg/minarch-brick.cfg"), "console path with dev");
		CHECK(MinarchCfg_userPath("/cfg", "Mario", "brick", p, sizeof(p)) && !strcmp(p, "/cfg/Mario-brick.cfg"), "game path with dev");
	}

	// truncation
	{
		char cfg[600];
		memcpy(cfg, "key = ", 6);
		memset(cfg + 6, 'x', 400);
		strcpy(cfg + 406, "\nnext = 1\n");
		memset(v, 'Z', sizeof(v));
		CHECK(MinarchCfg_getValue(cfg, "key", v, sizeof(v), NULL) && strlen(v) == 255 && v[0] == 'x' && v[254] == 'x',
			  "long value truncated to 255 chars, terminated");
	}

	printf(fails ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", fails);
	return fails ? 1 : 0;
}
