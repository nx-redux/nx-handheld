// Host unit test for wifi_escape.h (the values wifi_wpa.c hands to wpa_cli). Built with AddressSanitizer by run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../wifi_escape.h"

typedef bool (*WrapFn)(char* dest, size_t dest_len, const char* src);

// The argument as text, then what a real shell makes of it (what wpa_cli gets)
static void check(WrapFn wrap, const char* src, const char* want_arg, const char* want_value) {
	size_t len = strlen(want_arg) + 1;
	char* arg = malloc(len); // exact size: an over-write fails loudly
	assert(arg);
	assert(wrap(arg, len, src));
	assert(strcmp(arg, want_arg) == 0);

	char cmd[1024];
	char got[512];
	snprintf(cmd, sizeof(cmd), "printf %%s %s", arg);
	FILE* p = popen(cmd, "r");
	assert(p);
	got[fread(got, 1, sizeof(got) - 1, p)] = '\0';
	assert(pclose(p) == 0);
	assert(strcmp(got, want_value) == 0);

	// One byte short: nothing rather than a cut value
	assert(!wrap(arg, len - 1, src));
	assert(arg[0] == '\0');
	free(arg);
}

static void test_ssid(void) {
	// Names as wpa_cli prints them: the backslashes belong to that form and go through unchanged
	check(WifiEscape_ssid, "Home WiFi", "'P\"Home WiFi\"'", "P\"Home WiFi\"");
	check(WifiEscape_ssid, "Caf\\xc3\\xa9", "'P\"Caf\\xc3\\xa9\"'", "P\"Caf\\xc3\\xa9\"");
	check(WifiEscape_ssid, "a\\\"b", "'P\"a\\\"b\"'", "P\"a\\\"b\"");
	check(WifiEscape_ssid, "Bob's $(x) `y`", "'P\"Bob'\\''s $(x) `y`\"'", "P\"Bob's $(x) `y`\"");
}

static void test_pass(void) {
	check(WifiEscape_pass, "password", "'\"password\"'", "\"password\"");
	check(WifiEscape_pass, "ab\"cd\\efgh", "'\"ab\"cd\\efgh\"'", "\"ab\"cd\\efgh\"");
	check(WifiEscape_pass, "ends in \"", "'\"ends in \"\"'", "\"ends in \"\"");
	check(WifiEscape_pass, "Bob's key", "'\"Bob'\\''s key\"'", "\"Bob's key\"");
	check(WifiEscape_pass, "", "'\"\"'", "\"\"");
}

static void test_no_room(void) {
	char dest[1] = {'x'};
	assert(!WifiEscape_ssid(dest, 0, "abc"));
	assert(dest[0] == 'x');
	assert(!WifiEscape_ssid(dest, 1, "abc"));
	assert(dest[0] == '\0');
}

static void test_pass_length(void) {
	char pass[65];
	memset(pass, 'a', 64);
	pass[64] = '\0';
	assert(!WifiEscape_passLengthOk(pass));
	assert(WifiEscape_passLengthOk(pass + 1));
	assert(WifiEscape_passLengthOk("12345678"));
	assert(!WifiEscape_passLengthOk("1234567"));
}

int main(void) {
	test_ssid();
	test_pass();
	test_no_room();
	test_pass_length();
	printf("test_wifi_escape: OK\n");
	return 0;
}
