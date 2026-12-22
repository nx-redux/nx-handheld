#ifndef UCI_CONFIG_H
#define UCI_CONFIG_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// The next word of a UCI config line at *s, its quotes removed in place; NULL at the end of the line.
static inline char* UCI_word(char** s) {
	char* p = *s + strspn(*s, " \t\r\n");
	if (!*p || *p == '#')
		return NULL;
	char quote = (*p == '\'' || *p == '"') ? *p++ : '\0';
	char* end = p + (quote ? strcspn(p, (char[]){quote, '\0'}) : strcspn(p, " \t\r\n"));
	*s = *end ? end + 1 : end;
	*end = '\0';
	return p;
}

// `uci get <package>.@<type>[0].<option>` from the package's file: the option in the file's first section of that
// type. False when it isn't there (or is empty), and for a value too long for out.
static inline bool UCI_firstOption(FILE* f, const char* type, const char* option, char* out, size_t size) {
	char line[512];
	bool in_section = false, found = false;
	while (fgets(line, sizeof(line), f)) {
		char* s = line;
		char* word = UCI_word(&s);
		if (!word)
			continue;
		if (strcmp(word, "config") == 0) {
			if (in_section)
				break;
			char* t = UCI_word(&s);
			in_section = t && strcmp(t, type) == 0;
		} else if (in_section && strcmp(word, "option") == 0) {
			char* name = UCI_word(&s);
			if (!name || strcmp(name, option) != 0)
				continue;
			char* value = UCI_word(&s); // a repeated option: the last one counts
			size_t len = value ? strlen(value) : 0;
			found = len > 0 && len < size;
			if (found)
				memcpy(out, value, len + 1);
		}
	}
	return found;
}

#endif
