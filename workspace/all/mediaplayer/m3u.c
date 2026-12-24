#define _GNU_SOURCE
#include "m3u.h"
#include "../common/m3u_ext.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	CuratedTVChannel* channels;
	int count;
	int cap;
	const char* country_code;
	bool oom;
} M3UCollectCtx;

static bool collect_channel(const char* uri, const char* extinf_line, bool has_extinf, void* ctx) {
	M3UCollectCtx* c = (M3UCollectCtx*)ctx;
	if (!has_extinf)
		return true; // URL with no preceding #EXTINF

	size_t url_len = strlen(uri);
	if (url_len >= sizeof(c->channels[0].url))
		return true; // a URL cut short would not play: drop the channel

	if (c->count >= c->cap) {
		int next_cap = c->cap ? c->cap * 2 : 64;
		CuratedTVChannel* grown = realloc(c->channels, sizeof(CuratedTVChannel) * (size_t)next_cap);
		if (!grown) {
			c->oom = true;
			return false;
		}
		c->channels = grown;
		c->cap = next_cap;
	}

	CuratedTVChannel cur;
	memset(&cur, 0, sizeof(cur));
	// A logo URL cut short would point elsewhere: one that does not fit is left out.
	if (M3UExt_getAttr(extinf_line, "tvg-logo", cur.logo, sizeof(cur.logo)) != 1)
		cur.logo[0] = '\0';
	// Display text: cut to fit.
	(void)M3UExt_getAttr(extinf_line, "group-title", cur.category, sizeof(cur.category));
	// no comma, so no title: the whole #EXTINF line stands in for the name rather than a blank row
	if (!M3UExt_getTitle(extinf_line, cur.name, sizeof(cur.name)) && !strchr(extinf_line, ','))
		snprintf(cur.name, sizeof(cur.name), "%s", extinf_line);
	snprintf(cur.country_code, sizeof(cur.country_code), "%s", c->country_code ? c->country_code : "");
	memcpy(cur.url, uri, url_len + 1);

	c->channels[c->count++] = cur;
	return true;
}

int M3U_parseFile(const char* path, CuratedTVChannel** out, const char* country_code) {
	*out = NULL;

	M3UCollectCtx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.country_code = country_code;

	if (!M3UExt_parseFile(path, collect_channel, &ctx))
		return -1;
	if (ctx.oom) {
		free(ctx.channels);
		return -1;
	}
	if (ctx.count == 0) {
		free(ctx.channels);
		return 0;
	}
	*out = ctx.channels;
	return ctx.count;
}
