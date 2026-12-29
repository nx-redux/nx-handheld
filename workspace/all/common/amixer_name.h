#ifndef AMIXER_NAME_H
#define AMIXER_NAME_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

// The simple-control argument for `name`. amixer reads "name,index" and takes a leading quote as the start of a
// quoted name, so a name with a comma or a leading quote is wrapped in quotes, into buf. amixer has no form for such
// a name when it holds both ' and ", and refuses it.
static inline const char* AmixerName_id(const char* name, char* buf, size_t size) {
	if (!strchr(name, ',') && name[0] != '"' && name[0] != '\'')
		return name;
	char q = strchr(name, '"') ? '\'' : '"';
	snprintf(buf, size, "%c%s%c,0", q, name, q);
	return buf;
}

#endif // AMIXER_NAME_H
