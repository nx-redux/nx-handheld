#include "pos_store.h"
#include "file_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pos_find(const PosStore* s, const char* path) {
	for (int i = 0; i < s->count; i++) {
		if (strcmp(s->entries[i].path, path) == 0)
			return i;
	}
	return -1;
}

static void pos_save(const PosStore* s) {
	if (!s->file_path[0])
		return;
	mkdir_parent_mode(s->file_path, 0755);

	char tmp[PATH_MAX + 8];
	FILE* f = file_atomic_open(s->file_path, tmp, sizeof(tmp));
	if (!f)
		return;

	bool ok = true;
	for (int i = 0; i < s->count; i++) {
		if (fprintf(f, "%d|%s\n", s->entries[i].sec, s->entries[i].path) < 0) {
			ok = false;
			break;
		}
	}
	(void)file_atomic_finish(f, tmp, s->file_path, ok);
}

void PosStore_init(PosStore* s, const char* file_path) {
	if (!s)
		return;
	memset(s, 0, sizeof(*s));
	if (!file_path || !file_path[0])
		return;
	snprintf(s->file_path, sizeof(s->file_path), "%s", file_path);

	FILE* f = fopen(s->file_path, "r");
	if (!f)
		return;

	char line[1024];
	while (fgets(line, sizeof(line), f) && s->count < POS_STORE_MAX) {
		line[strcspn(line, "\r\n")] = '\0';

		char* sep = strchr(line, '|');
		if (!sep)
			continue;
		*sep = '\0';

		int sec = atoi(line);
		const char* path = sep + 1;
		if (sec <= 0 || path[0] != '/')
			continue;

		s->entries[s->count].sec = sec;
		snprintf(s->entries[s->count].path, sizeof(s->entries[0].path), "%s", path);
		s->count++;
	}
	fclose(f);
}

int PosStore_get(const PosStore* s, const char* path) {
	if (!s || !path || !path[0])
		return 0;
	int i = pos_find(s, path);
	return (i >= 0) ? s->entries[i].sec : 0;
}

void PosStore_set(PosStore* s, const char* path, int sec) {
	if (!s || !path || !path[0] || sec <= 0)
		return;

	int i = pos_find(s, path);
	if (i >= 0) {
		memmove(&s->entries[i], &s->entries[i + 1], (size_t)(s->count - i - 1) * sizeof(PosStoreEntry));
		s->count--;
	} else if (s->count == POS_STORE_MAX) {
		s->count--;
	}

	memmove(&s->entries[1], &s->entries[0], (size_t)s->count * sizeof(PosStoreEntry));
	s->entries[0].sec = sec;
	snprintf(s->entries[0].path, sizeof(s->entries[0].path), "%s", path);
	s->count++;

	pos_save(s);
}

void PosStore_remove(PosStore* s, const char* path) {
	if (!s || !path || !path[0])
		return;

	int i = pos_find(s, path);
	if (i < 0)
		return;

	memmove(&s->entries[i], &s->entries[i + 1], (size_t)(s->count - i - 1) * sizeof(PosStoreEntry));
	s->count--;

	pos_save(s);
}
