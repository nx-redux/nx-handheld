// Host test for amixer_name.h: the control names amixer cannot read as they are.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../amixer_name.h"

static void expect(const char* name, const char* id) {
	char buf[136];
	assert(strcmp(AmixerName_id(name, buf, sizeof(buf)), id) == 0);
}

int main(void) {
	expect("JBL Flip - A2DP", "JBL Flip - A2DP");
	expect("John's AirPods - A2DP", "John's AirPods - A2DP");
	expect("JBL Flip, Kitchen - A2DP", "\"JBL Flip, Kitchen - A2DP\",0");
	expect("John's, Kitchen - A2DP", "\"John's, Kitchen - A2DP\",0");
	expect("Box 7\", Kitchen - A2DP", "'Box 7\", Kitchen - A2DP',0");
	expect("\"Loud\" - A2DP", "'\"Loud\" - A2DP',0");
	expect("'Loud' - A2DP", "\"'Loud' - A2DP\",0");
	puts("test_amixer_name: OK");
	return 0;
}
