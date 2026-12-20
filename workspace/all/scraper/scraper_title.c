#include "scraper_title.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void appendChar(char* out, size_t size, size_t* len, char c) {
	if (*len + 1 < size) {
		out[(*len)++] = c;
		out[*len] = '\0';
	}
}

static void appendStr(char* out, size_t size, size_t* len, const char* s) {
	while (*s && *len + 1 < size)
		out[(*len)++] = *s++;
	if (size > 0)
		out[*len] = '\0';
}

static void appendUtf8(char* out, size_t size, size_t* len, unsigned int cp) {
	if (cp < 0x80) {
		appendChar(out, size, len, (char)cp);
	} else if (cp < 0x800) {
		if (*len + 2 < size) {
			out[(*len)++] = (char)(0xC0 | (cp >> 6));
			out[(*len)++] = (char)(0x80 | (cp & 0x3F));
			out[*len] = '\0';
		}
	} else if (cp < 0x10000) {
		if (*len + 3 < size) {
			out[(*len)++] = (char)(0xE0 | (cp >> 12));
			out[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			out[(*len)++] = (char)(0x80 | (cp & 0x3F));
			out[*len] = '\0';
		}
	} else if (cp <= 0x10FFFF) {
		if (*len + 4 < size) {
			out[(*len)++] = (char)(0xF0 | (cp >> 18));
			out[(*len)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
			out[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			out[(*len)++] = (char)(0x80 | (cp & 0x3F));
			out[*len] = '\0';
		}
	}
}

unsigned int ScraperTitle_utf8Next(const char** p) {
	const unsigned char* s = (const unsigned char*)*p;
	if (!s || !*s)
		return 0;
	unsigned int c = s[0];
	if (c < 0x80) {
		*p += 1;
		return c;
	}
	if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
		*p += 2;
		return ((c & 0x1F) << 6) | (s[1] & 0x3F);
	}
	if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
		*p += 3;
		return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
	}
	if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
		*p += 4;
		return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
	}
	*p += 1;
	return c;
}

static const char* foldLatin(unsigned int cp) {
	// Lowercase Latin-1 / Latin Extended-A marks and ligatures
	if (cp >= 'A' && cp <= 'Z')
		cp += 32;
	else if ((cp >= 0xC0 && cp <= 0xD6) || (cp >= 0xD8 && cp <= 0xDE))
		cp += 32;
	else if (cp >= 0x100 && cp <= 0x17E && (cp & 1) == 0 && cp != 0x138 && cp != 0x149 && cp != 0x178)
		cp += 1;
	else if (cp == 0x178)
		cp = 0xFF;

	switch (cp) {
	case 0xE0:
	case 0xE1:
	case 0xE2:
	case 0xE3:
	case 0xE4:
	case 0xE5:
	case 0x101:
	case 0x103:
	case 0x105:
		return "a";
	case 0xE7:
	case 0x107:
	case 0x109:
	case 0x10B:
	case 0x10D:
		return "c";
	case 0x10F:
	case 0x111:
	case 0xF0:
		return "d";
	case 0xE8:
	case 0xE9:
	case 0xEA:
	case 0xEB:
	case 0x113:
	case 0x115:
	case 0x117:
	case 0x119:
	case 0x11B:
		return "e";
	case 0x11D:
	case 0x11F:
	case 0x121:
	case 0x123:
		return "g";
	case 0x125:
	case 0x127:
		return "h";
	case 0xEC:
	case 0xED:
	case 0xEE:
	case 0xEF:
	case 0x129:
	case 0x12B:
	case 0x12D:
	case 0x12F:
	case 0x131:
		return "i";
	case 0x135:
		return "j";
	case 0x137:
		return "k";
	case 0x13A:
	case 0x13C:
	case 0x13E:
	case 0x140:
	case 0x142:
		return "l";
	case 0xF1:
	case 0x144:
	case 0x146:
	case 0x148:
	case 0x149:
		return "n";
	case 0xF2:
	case 0xF3:
	case 0xF4:
	case 0xF5:
	case 0xF6:
	case 0xF8:
	case 0x14D:
	case 0x14F:
	case 0x151:
		return "o";
	case 0x155:
	case 0x157:
	case 0x159:
		return "r";
	case 0x15B:
	case 0x15D:
	case 0x15F:
	case 0x161:
		return "s";
	case 0x163:
	case 0x165:
	case 0x167:
		return "t";
	case 0xF9:
	case 0xFA:
	case 0xFB:
	case 0xFC:
	case 0x169:
	case 0x16B:
	case 0x16D:
	case 0x16F:
	case 0x171:
	case 0x173:
		return "u";
	case 0x175:
		return "w";
	case 0xFD:
	case 0xFF:
	case 0x177:
		return "y";
	case 0x17A:
	case 0x17C:
	case 0x17E:
		return "z";
	case 0xE6:
		return "ae";
	case 0x153:
		return "oe";
	case 0xDF:
		return "ss";
	case 0xFE:
		return "th";
	case 0x2019:
		return "'";
	default:
		return NULL;
	}
}

void ScraperTitle_foldCodepoint(unsigned int cp, char* out, size_t out_size, size_t* len) {
	if (cp >= 'A' && cp <= 'Z') {
		appendChar(out, out_size, len, (char)(cp + 32));
		return;
	}
	const char* folded = foldLatin(cp);
	if (folded) {
		appendStr(out, out_size, len, folded);
		return;
	}
	appendUtf8(out, out_size, len, cp);
}

void ScraperTitle_pathEncode(const char* src, char* dst, size_t dst_size) {
	static const char hex[] = "0123456789ABCDEF";
	if (!dst || dst_size == 0)
		return;
	dst[0] = '\0';
	if (!src)
		return;
	size_t j = 0;
	for (size_t i = 0; src[i] && j + 1 < dst_size; i++) {
		unsigned char c = (unsigned char)src[i];
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
			c == '-' || c == '.' || c == '_' || c == '~') {
			dst[j++] = (char)c;
		} else {
			if (j + 3 >= dst_size)
				break;
			dst[j++] = '%';
			dst[j++] = hex[c >> 4];
			dst[j++] = hex[c & 0x0F];
		}
	}
	dst[j] = '\0';
}

static int hexVal(char c) {
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

void ScraperTitle_percentDecode(const char* src, char* dst, size_t dst_size) {
	if (!dst || dst_size == 0)
		return;
	dst[0] = '\0';
	if (!src)
		return;
	size_t j = 0;
	for (size_t i = 0; src[i] && j + 1 < dst_size; i++) {
		if (src[i] == '%' && src[i + 1] && src[i + 2]) {
			int hi = hexVal(src[i + 1]);
			int lo = hexVal(src[i + 2]);
			if (hi >= 0 && lo >= 0) {
				dst[j++] = (char)((hi << 4) | lo);
				i += 2;
				continue;
			}
		}
		dst[j++] = src[i];
	}
	dst[j] = '\0';
}

void ScraperTitle_cleanHtml(const char* src, char* dst, size_t dst_size) {
	if (!dst || dst_size == 0)
		return;
	dst[0] = '\0';
	if (!src)
		return;

	size_t len = 0;
	for (const char* p = src; *p && len + 1 < dst_size;) {
		if (*p == '\r') {
			if (p[1] == '\n')
				p++;
			appendChar(dst, dst_size, &len, '\n');
			p++;
			continue;
		}
		if (*p == '&') {
			const char* semi = strchr(p + 1, ';');
			if (semi && semi - p <= 12) {
				size_t blen = (size_t)(semi - (p + 1));
				char body[16];
				memcpy(body, p + 1, blen);
				body[blen] = '\0';
				bool handled = false;
				if (body[0] == '#') {
					char* end = NULL;
					unsigned long cp = 0;
					if (body[1] == 'x' || body[1] == 'X')
						cp = strtoul(body + 2, &end, 16);
					else
						cp = strtoul(body + 1, &end, 10);
					if (end && *end == '\0' && cp >= 1 && cp <= 0x10FFFF) {
						appendUtf8(dst, dst_size, &len, (unsigned int)cp);
						handled = true;
					}
				} else if (strcmp(body, "amp") == 0) {
					appendChar(dst, dst_size, &len, '&');
					handled = true;
				} else if (strcmp(body, "lt") == 0) {
					appendChar(dst, dst_size, &len, '<');
					handled = true;
				} else if (strcmp(body, "gt") == 0) {
					appendChar(dst, dst_size, &len, '>');
					handled = true;
				} else if (strcmp(body, "quot") == 0) {
					appendChar(dst, dst_size, &len, '"');
					handled = true;
				} else if (strcmp(body, "apos") == 0) {
					appendChar(dst, dst_size, &len, '\'');
					handled = true;
				} else if (strcmp(body, "nbsp") == 0) {
					appendChar(dst, dst_size, &len, ' ');
					handled = true;
				}
				if (handled) {
					p = semi + 1;
					continue;
				}
			}
		}
		appendChar(dst, dst_size, &len, *p++);
	}

	// Trim leading and trailing whitespace
	size_t start = 0;
	while (start < len && isspace((unsigned char)dst[start]))
		start++;
	while (len > start && isspace((unsigned char)dst[len - 1]))
		len--;
	if (start > 0)
		memmove(dst, dst + start, len - start);
	dst[len - start] = '\0';
}

// Strip (...) and [...] groups, then trim.
static void stripGroups(const char* src, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!src)
		return;
	size_t j = 0;
	int depth_p = 0, depth_b = 0;
	for (const char* p = src; *p && j + 1 < out_size; p++) {
		if (*p == '(') {
			depth_p++;
			continue;
		}
		if (*p == ')' && depth_p > 0) {
			depth_p--;
			continue;
		}
		if (*p == '[') {
			depth_b++;
			continue;
		}
		if (*p == ']' && depth_b > 0) {
			depth_b--;
			continue;
		}
		if (depth_p == 0 && depth_b == 0)
			out[j++] = *p;
	}
	out[j] = '\0';

	// Trim leading/trailing whitespace
	size_t start = 0;
	while (start < j && isspace((unsigned char)out[start]))
		start++;
	while (j > start && isspace((unsigned char)out[j - 1]))
		j--;
	if (start > 0)
		memmove(out, out + start, j - start);
	out[j - start] = '\0';
}

void ScraperTitle_queryName(const char* name, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!name)
		return;
	stripGroups(name, out, out_size);
	if (out[0])
		return;
	// Fallback to trimmed original
	const char* p = name;
	while (*p && isspace((unsigned char)*p))
		p++;
	size_t len = strlen(p);
	while (len > 0 && isspace((unsigned char)p[len - 1]))
		len--;
	if (len >= out_size)
		len = out_size - 1;
	memcpy(out, p, len);
	out[len] = '\0';
}

// Match trailing version token: v1.0.2a, Rev A, Ver. 1.2
static bool stripTrailingVersion(char* s) {
	size_t len = strlen(s);
	while (len > 0 && isspace((unsigned char)s[len - 1]))
		s[--len] = '\0';
	if (len == 0)
		return false;

	// Find last word
	size_t w1_end = len;
	size_t w1_start = w1_end;
	while (w1_start > 0 && !isspace((unsigned char)s[w1_start - 1]))
		w1_start--;
	if (w1_start == 0)
		return false;

	const char* w1 = s + w1_start;
	size_t w1_len = w1_end - w1_start;

	// Form 1: v<digits>(.<digits>)*[a-z]?
	if ((w1[0] == 'v' || w1[0] == 'V') && w1_len >= 2 && isdigit((unsigned char)w1[1])) {
		size_t k = 1;
		while (k < w1_len && isdigit((unsigned char)w1[k]))
			k++;
		while (k < w1_len && w1[k] == '.' && k + 1 < w1_len && isdigit((unsigned char)w1[k + 1])) {
			k++;
			while (k < w1_len && isdigit((unsigned char)w1[k]))
				k++;
		}
		if (k < w1_len && isalpha((unsigned char)w1[k]))
			k++;
		if (k == w1_len) {
			while (w1_start > 0 && isspace((unsigned char)s[w1_start - 1]))
				w1_start--;
			if (w1_start > 0) {
				s[w1_start] = '\0';
				return true;
			}
		}
	}

	// Form 2: (rev|revision|ver|ver.) <1..6 alnum/.>
	if (w1_len >= 1 && w1_len <= 6) {
		bool ok_val = true;
		for (size_t k = 0; k < w1_len; k++)
			if (!isalnum((unsigned char)w1[k]) && w1[k] != '.')
				ok_val = false;
		if (ok_val) {
			size_t w2_end = w1_start;
			while (w2_end > 0 && isspace((unsigned char)s[w2_end - 1]))
				w2_end--;
			size_t w2_start = w2_end;
			while (w2_start > 0 && !isspace((unsigned char)s[w2_start - 1]))
				w2_start--;
			if (w2_start > 0) {
				size_t w2_len = w2_end - w2_start;
				char w2[16];
				if (w2_len < sizeof(w2)) {
					memcpy(w2, s + w2_start, w2_len);
					w2[w2_len] = '\0';
					if (strcasecmp(w2, "rev") == 0 || strcasecmp(w2, "revision") == 0 ||
						strcasecmp(w2, "ver") == 0 || strcasecmp(w2, "ver.") == 0) {
						while (w2_start > 0 && isspace((unsigned char)s[w2_start - 1]))
							w2_start--;
						if (w2_start > 0) {
							s[w2_start] = '\0';
							return true;
						}
					}
				}
			}
		}
	}
	return false;
}

void ScraperTitle_searchTerm(const char* name, char* out, size_t out_size) {
	ScraperTitle_queryName(name, out, out_size);
	while (stripTrailingVersion(out))
		;
}

// Move trailing ", The" / ", A" / ", An" (optionally followed by " - ...") to front.
static void moveTrailingArticle(const char* src, char* out, size_t out_size) {
	static const char* articles[] = {", The", ", An", ", A", NULL};
	for (int i = 0; articles[i]; i++) {
		size_t alen = strlen(articles[i]);
		for (const char* p = src; *p; p++) {
			if (strncasecmp(p, articles[i], alen) == 0 && p > src) {
				const char* after = p + alen;
				if (*after == '\0' || strncmp(after, " - ", 3) == 0) {
					int head_len = (int)(p - src);
					snprintf(out, out_size, "%.*s %.*s%s", (int)(alen - 2), p + 2, head_len, src, after);
					return;
				}
			}
		}
	}
	snprintf(out, out_size, "%s", src);
}

void ScraperTitle_normalise(const char* src, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!src)
		return;

	char folded[512];
	size_t flen = 0;
	folded[0] = '\0';
	const char* p = src;
	while (*p) {
		unsigned int cp = ScraperTitle_utf8Next(&p);
		if (cp == 0x2122 || cp == 0xAE || cp == 0xA9) { // ™ ® ©
			appendChar(folded, sizeof(folded), &flen, ' ');
		} else if (cp == ':') {
			appendChar(folded, sizeof(folded), &flen, ' ');
		} else {
			ScraperTitle_foldCodepoint(cp, folded, sizeof(folded), &flen);
		}
	}

	// Replace " - " with " " and collapse whitespace
	size_t olen = 0;
	bool in_space = true;
	for (size_t i = 0; folded[i] && olen + 1 < out_size; i++) {
		if (isspace((unsigned char)folded[i])) {
			if (!in_space) {
				appendChar(out, out_size, &olen, ' ');
				in_space = true;
			}
			continue;
		}
		if (folded[i] == '-' && i > 0 && isspace((unsigned char)folded[i - 1]) &&
			folded[i + 1] && isspace((unsigned char)folded[i + 1])) {
			continue;
		}
		appendChar(out, out_size, &olen, folded[i]);
		in_space = false;
	}
	while (olen > 0 && out[olen - 1] == ' ')
		out[--olen] = '\0';
}

static const char* romanToDigit(const char* w) {
	if (strcmp(w, "ii") == 0)
		return "2";
	if (strcmp(w, "iii") == 0)
		return "3";
	if (strcmp(w, "iv") == 0)
		return "4";
	if (strcmp(w, "vi") == 0)
		return "6";
	if (strcmp(w, "vii") == 0)
		return "7";
	if (strcmp(w, "viii") == 0)
		return "8";
	if (strcmp(w, "ix") == 0)
		return "9";
	return NULL;
}

static bool isVNumber(const char* w) {
	if (w[0] != 'v' || !isdigit((unsigned char)w[1]))
		return false;
	size_t i = 1;
	while (isdigit((unsigned char)w[i]))
		i++;
	if (w[i] >= 'a' && w[i] <= 'z')
		i++;
	return w[i] == '\0';
}

static bool isRevValue(const char* w) {
	size_t len = strlen(w);
	if (len < 1 || len > 3)
		return false;
	for (size_t i = 0; i < len; i++)
		if (!((w[i] >= 'a' && w[i] <= 'z') || (w[i] >= '0' && w[i] <= '9')))
			return false;
	return true;
}

static bool isRevWord(const char* w) {
	return strcmp(w, "rev") == 0 || strcmp(w, "revision") == 0 || strcmp(w, "ver") == 0;
}

static void bareName(const char* name, bool strip_tags, char* out, size_t out_size) {
	char tmp[512];
	if (strip_tags) {
		stripGroups(name, tmp, sizeof(tmp));
	} else {
		const char* p = name;
		while (*p && isspace((unsigned char)*p))
			p++;
		size_t len = strlen(p);
		while (len > 0 && isspace((unsigned char)p[len - 1]))
			len--;
		if (len >= sizeof(tmp))
			len = sizeof(tmp) - 1;
		memcpy(tmp, p, len);
		tmp[len] = '\0';
	}
	moveTrailingArticle(tmp, out, out_size);
}

void ScraperTitle_loose(const char* name, bool strip_tags, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!name)
		return;

	char bare[512];
	bareName(name, strip_tags, bare, sizeof(bare));

	// Fold accents/case, drop ' ’ . ! ?, expand & -> " and ", non-alnum -> space
	char folded[512];
	size_t flen = 0;
	folded[0] = '\0';
	const char* p = bare;
	while (*p) {
		unsigned int cp = ScraperTitle_utf8Next(&p);
		if (cp == '\'' || cp == 0x2019 || cp == '.' || cp == '!' || cp == '?')
			continue;
		if (cp == '&') {
			appendStr(folded, sizeof(folded), &flen, " and ");
			continue;
		}
		if (cp == 0x2122 || cp == 0xAE || cp == 0xA9) {
			appendChar(folded, sizeof(folded), &flen, ' ');
			continue;
		}
		size_t before = flen;
		ScraperTitle_foldCodepoint(cp, folded, sizeof(folded), &flen);
		// ASCII non-alnum becomes space; non-ASCII letters stay as UTF-8
		if (flen == before + 1 && (unsigned char)folded[before] < 0x80 &&
			!isalnum((unsigned char)folded[before])) {
			folded[before] = ' ';
		} else if (cp >= 0x2000 && cp <= 0x206F) { // Unicode punctuation (dashes, quotes)
			flen = before;
			appendChar(folded, sizeof(folded), &flen, ' ');
		}
	}

	// Tokenize into words, dropping "and"
	char* words[64];
	int nw = 0;
	char* tok = folded;
	while (*tok && nw < 64) {
		while (*tok == ' ')
			tok++;
		if (!*tok)
			break;
		char* start = tok;
		while (*tok && *tok != ' ')
			tok++;
		if (*tok)
			*tok++ = '\0';
		if (strcmp(start, "and") == 0)
			continue;
		words[nw++] = start;
	}

	if (nw == 0)
		return;

	int first = 0;
	if (nw - first > 1 && strcmp(words[first], "the") == 0)
		first++;

	while (nw - first > 1) {
		const char* last = words[nw - 1];
		if (isVNumber(last) || strcmp(last, "version") == 0) {
			nw--;
		} else if (nw - first > 2 && isRevWord(words[nw - 2]) && isRevValue(last)) {
			nw -= 2;
		} else {
			break;
		}
	}

	// Build result with Roman numeral normalization and trailing "1" drop
	const char* final_words[64];
	int nfinal = 0;
	for (int i = first; i < nw; i++) {
		const char* r = romanToDigit(words[i]);
		final_words[nfinal++] = r ? r : words[i];
	}
	if (nfinal > 1 && strcmp(final_words[nfinal - 1], "i") == 0)
		final_words[nfinal - 1] = "1";
	if (nfinal > 2 && strcmp(final_words[nfinal - 1], "1") == 0)
		nfinal--;

	size_t olen = 0;
	for (int i = 0; i < nfinal; i++) {
		if (i > 0)
			appendChar(out, out_size, &olen, ' ');
		appendStr(out, out_size, &olen, final_words[i]);
	}
}

bool ScraperTitle_head(const char* name, bool strip_tags, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return false;
	out[0] = '\0';
	if (!name)
		return false;

	char bare[512];
	bareName(name, strip_tags, bare, sizeof(bare));

	// Find earliest subtitle separator: ": ", " - ", " — ", " – "
	const char* sep = NULL;
	size_t sep_len = 0;
	static const char* seps[] = {": ", " - ", " \xe2\x80\x94 ", " \xe2\x80\x93 ", NULL};
	for (int i = 0; seps[i]; i++) {
		const char* hit = strstr(bare, seps[i]);
		if (hit && (!sep || hit < sep)) {
			sep = hit;
			sep_len = strlen(seps[i]);
		}
	}
	if (!sep)
		return false;

	// Require non-blank text after separator
	const char* tail = sep + sep_len;
	while (*tail && isspace((unsigned char)*tail))
		tail++;
	if (!*tail)
		return false;

	char prefix[512];
	size_t plen = (size_t)(sep - bare);
	if (plen >= sizeof(prefix))
		plen = sizeof(prefix) - 1;
	memcpy(prefix, bare, plen);
	prefix[plen] = '\0';

	ScraperTitle_loose(prefix, strip_tags, out, out_size);
	if (strchr(out, ' ') == NULL) {
		out[0] = '\0';
		return false;
	}
	return true;
}
