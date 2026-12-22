// Host test for tg5040's uci_config.h: reading one option of a UCI file's first section of a type.
#include "../../../tg5040/platform/uci_config.h"

static int fails = 0;

// want NULL: not found
static void check(const char* what, const char* text, const char* want) {
	FILE* f = tmpfile();
	fputs(text, f);
	rewind(f);
	char out[32] = "";
	bool ok = UCI_firstOption(f, "system", "zonename", out, sizeof(out));
	fclose(f);
	if (ok != (want != NULL) || (want && strcmp(out, want) != 0)) {
		printf("FAIL: %s (got %s)\n", what, ok ? out : "nothing");
		fails++;
	}
}

int main(void) {
	check("quoted", "\nconfig system\n\toption hostname 'Tina Linux'\n\toption zonename 'Asia/Shanghai'\n\nconfig timeserver 'ntp'\n",
		  "Asia/Shanghai");
	check("double quotes, spaces and CRLF", "config \"system\"\r\n  option  zonename  \"Europe/Paris\"\r\n", "Europe/Paris");
	check("bare words, a named section, no final newline", "config system main\noption zonename UTC", "UTC");
	check("only the first section of the type",
		  "config timeserver 'ntp'\n\toption zonename 'A/A'\nconfig system\n\toption hostname 'x'\nconfig system\n\toption zonename 'B/B'\n", NULL);
	check("the last of a repeated option", "config system\n\toption zonename 'A/A'\n\toption zonename 'B/B'\n", "B/B");
	check("a list, a comment and a longer name don't match",
		  "config system\n\t#option zonename 'A/A'\n\tlist zonename 'A/A'\n\toption zonename2 'A/A'\n", NULL);
	check("empty", "config system\n\toption zonename ''\n", NULL);
	check("too long", "config system\n\toption zonename 'America/Argentina/ComodRivadavia_and_more'\n", NULL);
	check("no file content", "", NULL);
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
