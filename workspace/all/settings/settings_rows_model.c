#include <ctype.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

#include "settings_rows_model.h"

// ============================================
// Controls
// ============================================

static const char* const sr_on_off_pairs[][2] = {
	{"On", "Off"},
	{"Show", "Hide"},
	{"Enabled", "Disabled"},
	{"True", "False"},
	{"Yes", "No"},
};

static bool sr_eq(const char* a, const char* b) {
	return a && b && strcasecmp(a, b) == 0;
}

int SR_switchOnIndex(const char* const* labels, int count) {
	if (!labels || count != 2)
		return -1;
	for (size_t i = 0; i < sizeof(sr_on_off_pairs) / sizeof(sr_on_off_pairs[0]); i++) {
		const char* on = sr_on_off_pairs[i][0];
		const char* off = sr_on_off_pairs[i][1];
		if (sr_eq(labels[0], on) && sr_eq(labels[1], off))
			return 0;
		if (sr_eq(labels[0], off) && sr_eq(labels[1], on))
			return 1;
	}
	return -1;
}

// UTF-8 characters (lead bytes), not bytes
static int sr_chars(const char* s) {
	int n = 0;
	for (; *s; s++) {
		if (((unsigned char)*s & 0xC0) != 0x80)
			n++;
	}
	return n;
}

bool SR_segmentsFit(const char* const* labels, int count) {
	if (!labels || count < 2 || count > 4)
		return false;
	int total = 0;
	for (int i = 0; i < count; i++) {
		if (!labels[i])
			return false;
		int n = sr_chars(labels[i]);
		if (n > 10)
			return false;
		total += n;
	}
	return total <= 24;
}

bool SR_segmentsAllowed(const SettingItem* item) {
	if (!item || !item->labels)
		return false;
	const char* const* labels = (const char* const*)item->labels;
	int n = item->label_count;
	if (SR_segmentsFit(labels, n))
		return true;
	if (!item->segments || n < 2 || n > SR_SEGMENTS_MARKED_MAX)
		return false;
	for (int i = 0; i < n; i++)
		if (!labels[i] || sr_chars(labels[i]) > 10)
			return false;
	return true;
}

// "+1", "-4", "0.5", "10%", "1.5x", "16ms", "5s", "2m", "1h"
static bool sr_numeric(const char* s) {
	if (!s)
		return false;
	if (*s == '+' || *s == '-')
		s++;
	int digits = 0;
	while (isdigit((unsigned char)*s))
		s++, digits++;
	if (*s == '.') {
		s++;
		while (isdigit((unsigned char)*s))
			s++, digits++;
	}
	if (!digits)
		return false;
	return !*s || strcasecmp(s, "%") == 0 || strcasecmp(s, "x") == 0 || strcasecmp(s, "ms") == 0 ||
		   strcasecmp(s, "s") == 0 || strcasecmp(s, "m") == 0 || strcasecmp(s, "h") == 0;
}

bool SR_numericLabels(const char* const* labels, int count) {
	if (!labels || count < 1)
		return false;
	// one word ("Muted", "Off", "Never", "Max") may stand first or last in a list of 3 or more, or two words first in a
	// list of 4 or more ("Unchanged", "Muted", 5%..100%); never a word in the middle or words at both ends
	int lead = 0;
	while (lead < count && !sr_numeric(labels[lead]))
		lead++;
	bool trail = lead < count && !sr_numeric(labels[count - 1]);
	for (int i = lead; i < count - (trail ? 1 : 0); i++)
		if (!sr_numeric(labels[i]))
			return false;
	if (lead == 0)
		return !trail || count >= 3;
	if (trail)
		return false;
	return (lead == 1 && count >= 3) || (lead == 2 && count >= 4);
}

SRControl SR_controlFor(const SettingItem* item, bool segments_fit_px) {
	if (!item)
		return SR_NONE;
	switch (item->type) {
	case ITEM_CYCLE: {
		const char* const* labels = (const char* const*)item->labels;
		int n = item->label_count;
		if (item->on_press && !item->a_cycles)
			return SR_VALUE; // a capture row: A captures, the value is only shown
		if (!labels || n < 1)
			return SR_VALUE;
		if (SR_switchOnIndex(labels, n) >= 0)
			return SR_SWITCH;
		if (SR_numericLabels(labels, n))
			return SR_STEPPED;
		if (segments_fit_px && SR_segmentsAllowed(item))
			return SR_SEGMENTS;
		return SR_PICKER;
	}
	case ITEM_COLOR:
		return SR_STEPPED;
	case ITEM_SUBMENU:
	case ITEM_TEXT_INPUT:
		return SR_OPENS;
	case ITEM_STATIC:
		return SR_VALUE;
	default:
		return SR_NONE; // BUTTON, SECTION
	}
}

SRPadA SR_padA(const SettingItem* item, SRControl c) {
	if (!item || (item->type != ITEM_CYCLE && item->type != ITEM_COLOR))
		return SR_A_OWN;
	if (item->on_press && !item->a_cycles)
		return SR_A_OWN; // a capture row: A captures
	// by the control alone (a_cycles no longer makes a row flip: only a switch does)
	switch (c) {
	case SR_SWITCH:
		return SR_A_FLIP;
	case SR_SEGMENTS:
	case SR_STEPPED:
		return SR_A_EDIT;
	case SR_PICKER:
		return SR_A_PICK;
	default:
		return SR_A_OWN;
	}
}

// ============================================
// Hints
// ============================================

int SR_hints(const SettingItem* item, SRControl c, bool editing, bool info, bool is_list, const char* back,
			 const char** out, int max) {
	const char* h[12];
	int n = 0;
#define SR_PAIR(b, l) (h[n++] = (b), h[n++] = (l))

	if (!item || item->type == ITEM_SECTION) {
		SR_PAIR("B", back);
	} else if (is_list) {
		SR_PAIR("B", back);
		if (info)
			SR_PAIR("X", "INFO");
		SR_PAIR("A", "OPEN");
	} else if (editing) {
		SR_PAIR("LEFT/RIGHT", "CHANGE");
		SR_PAIR("B", "DONE");
		if (info)
			SR_PAIR("X", "INFO");
	} else {
		SRPadA a = SR_padA(item, c);
		bool capture = (item->type == ITEM_CYCLE || item->type == ITEM_COLOR) && item->on_press && a == SR_A_OWN;
		SR_PAIR("B", back);
		if (capture) {
			if (item->on_clear)
				SR_PAIR("X", "CLEAR");
			SR_PAIR("A", "SET");
		} else {
			const char* label = NULL;
			switch (a) {
			case SR_A_FLIP:
				label = "TOGGLE";
				break;
			case SR_A_PICK:
				label = "CHOOSE";
				break;
			case SR_A_EDIT:
				label = "CHANGE";
				break;
			default:
				if (item->type == ITEM_SUBMENU)
					label = "OPEN";
				else if (item->type == ITEM_BUTTON)
					label = "SELECT";
				else if (item->type == ITEM_TEXT_INPUT)
					label = "EDIT";
				break;
			}
			if (info)
				SR_PAIR("X", "INFO");
			if (label)
				SR_PAIR("A", label);
		}
	}
#undef SR_PAIR

	if (!out || max < 1)
		return 0;
	int w = 0;
	while (w + 2 < max && w + 1 < n) {
		out[w] = h[w];
		out[w + 1] = h[w + 1];
		w += 2;
	}
	out[w] = NULL;
	return w;
}

// ============================================
// Scrolling
// ============================================

static int sr_min(int a, int b) {
	return a < b ? a : b;
}

static int sr_max(int a, int b) {
	return a > b ? a : b;
}

int SR_keepInView(const int* row_y, const int* row_h, const bool* section, int count, int selected, int scroll,
				  int view_h, int fade_h) {
	if (!row_y || !row_h || count <= 0)
		return 0;
	int max = row_y[count - 1] + row_h[count - 1] - view_h;
	if (max <= 0)
		return 0; // fits: at the top
	if (selected < 0 || selected >= count)
		return sr_max(0, sr_min(scroll, max));

	// the selected row fully in view
	int top = row_y[selected], bot = top + row_h[selected];
	int lo = sr_max(bot - view_h, 0), hi = sr_min(top, max);
	if (lo > hi)
		return sr_max(0, sr_min(top, max)); // taller than the view: its top

	// keep-clear: the neighbouring rows whole in view, the selected row at least fade_h from a fading edge
	int need_lo = lo, need_hi = hi;
	if (selected < count - 1) {
		int foot = sr_max(row_y[selected + 1] + row_h[selected + 1], bot + fade_h);
		need_lo = sr_max(need_lo, sr_min(foot - view_h, max));
	}
	if (selected > 0) {
		int head = sr_min(row_y[selected - 1], top - fade_h);
		need_hi = sr_min(need_hi, sr_max(head, 0));
	}
	if (need_lo <= need_hi)
		lo = need_lo, hi = need_hi;

	// group labels directly above: the row over them whole (the labels clear of the fade), else the labels from
	// the topmost down, as far as the rules above hold
	if (section) {
		int first = selected;
		while (first > 0 && section[first - 1])
			first--;
		if (first < selected) {
			int clear = first > 0 ? sr_max(sr_min(row_y[first - 1], row_y[first] - fade_h), 0) : 0;
			if (clear >= lo) {
				hi = sr_min(hi, clear);
			} else {
				for (int b = first; b < selected; b++) {
					if (row_y[b] >= lo) {
						hi = sr_min(hi, row_y[b]);
						break;
					}
				}
			}
		}
	}

	return sr_max(lo, sr_min(scroll, hi));
}

// ============================================
// Help card
// ============================================

int SR_helpWidth(int screen_w, int row_x, int row_w, int min_w, int max_w, int margin) {
	(void)row_x;
	int w = row_w;
	if (w > max_w)
		w = max_w;
	if (w < min_w)
		w = min_w;
	int room = screen_w - 2 * margin;
	if (w > room)
		w = room;
	return w > 0 ? w : 0;
}

int SR_helpRoom(int screen_h, int row_y, int row_h, int gap, int margin) {
	int room = screen_h - margin - (row_y + row_h + gap);
	return room > 0 ? room : 0;
}

SRHelpPlace SR_helpPlace(int screen_w, int screen_h, int row_x, int row_y, int row_w, int row_h, int note_w,
						 int note_h, int gap, int margin) {
	(void)row_w;
	SRHelpPlace p;
	int below = SR_helpRoom(screen_h, row_y, row_h, gap, margin);
	int above = SR_helpRoom(screen_h, screen_h - row_y - row_h, row_h, gap, margin);
	if (note_h <= below)
		p.below = true, p.max_h = note_h;
	else if (note_h <= above)
		p.below = false, p.max_h = note_h;
	else if (below >= above)
		p.below = true, p.max_h = below;
	else
		p.below = false, p.max_h = above;
	p.y = p.below ? row_y + row_h + gap : row_y - gap - p.max_h;

	int x_max = screen_w - margin - note_w;
	p.x = row_x;
	if (p.x > x_max)
		p.x = x_max;
	if (p.x < margin)
		p.x = margin;
	return p;
}

void SR_helpFlow(char* text) {
	if (!text)
		return;
	char* w = text;
	for (const char* r = text; *r; r++) {
		if (*r != '\n') {
			*w++ = *r;
			continue;
		}
		// the last character written before the break, spaces and closing brackets / quotes skipped (a sentence
		// may end inside them: "(see below.)", "it said \"stop.\"")
		const char* p = w;
		while (p > text) {
			const unsigned char* u = (const unsigned char*)p;
			if (p[-1] == ' ' || p[-1] == '\t' || p[-1] == ')' || p[-1] == ']' || p[-1] == '"' || p[-1] == '\'')
				p--;
			else if (p - text >= 3 && u[-3] == 0xE2 && u[-2] == 0x80 && (u[-1] == 0x9D || u[-1] == 0x99))
				p -= 3; // ” ’
			else if (p - text >= 2 && u[-2] == 0xC2 && u[-1] == 0xBB)
				p -= 2; // »
			else
				break;
		}
		char prev = p > text ? p[-1] : '\n'; // the text's start keeps the break
		// the next line blank (nothing but spaces before its own break or the end)
		const char* q = r + 1;
		while (*q == ' ' || *q == '\t')
			q++;
		bool next_blank = *q == '\n' || *q == '\0';
		char next = r[1];
		bool keep = prev == '\n' || prev == '.' || prev == ':' || prev == '!' || prev == '?' || next_blank;
		if (keep)
			*w++ = '\n';
		else if (!(w > text && (w[-1] == ' ' || w[-1] == '\t')) && next != ' ' && next != '\t')
			*w++ = ' ';
		// else: a space already sits beside the break - drop it
	}
	*w = '\0';
}

SRHelpPlace SR_helpClamp(SRHelpPlace p, int screen_h, int note_h, int min_h, int margin) {
	if (min_h > note_h)
		min_h = note_h; // a short note that fits is not grown (nor moved off its 12 dp from the row)
	int room = screen_h - 2 * margin;
	if (room < 0)
		room = 0;
	if (min_h > room)
		min_h = room;
	if (p.max_h < min_h) {
		// too little room on either side: min_h, kept from the row's side as far as the screen allows (over the row)
		if (!p.below)
			p.y = p.y + p.max_h - min_h;
		p.max_h = min_h;
	}
	if (p.max_h > room)
		p.max_h = room;
	if (p.y + p.max_h > screen_h - margin)
		p.y = screen_h - margin - p.max_h;
	if (p.y < margin)
		p.y = margin;
	return p;
}

// Words that carry nothing of an option's meaning ("Enable", "Select ... mapping" carry the label's words)
static const char* sr_filler[] = {"the", "a", "an", "of", "to", "and", "or", "for", "in", "on", "is", "be", "by",
								  "with", "use", "uses", "using", "enable", "enables", "enabled", "show", "shows",
								  "disable", "disables", "set", "sets", "select", "selects", "choose", "force",
								  "this", "that", "it", "its", "from", "as", "at", "mapping", "tweaks", NULL};

// The next word of s at *pos, lower case, a trailing plural s dropped; false at the end. Fillers are skipped.
static bool sr_word(const char* s, int* pos, char* out, int size) {
	for (;;) {
		while (s[*pos] && !isalnum((unsigned char)s[*pos]))
			(*pos)++;
		if (!s[*pos])
			return false;
		int n = 0;
		while (s[*pos] && isalnum((unsigned char)s[*pos])) {
			if (n < size - 1)
				out[n++] = (char)tolower((unsigned char)s[*pos]);
			(*pos)++;
		}
		out[n] = '\0';
		bool filler = false;
		for (int k = 0; sr_filler[k]; k++)
			if (strcmp(out, sr_filler[k]) == 0)
				filler = true;
		if (filler)
			continue;
		if (n > 3 && out[n - 1] == 's')
			out[n - 1] = '\0';
		return true;
	}
}

static bool sr_has_word(const char* s, const char* word) {
	char w[64];
	int pos = 0;
	while (sr_word(s, &pos, w, sizeof(w)))
		if (strcmp(w, word) == 0)
			return true;
	return false;
}

bool SR_descRedundant(const char* label, const char* desc) {
	if (!label || !desc || !desc[0])
		return false;
	char w[64];
	int pos = 0, label_words = 0;
	while (sr_word(label, &pos, w, sizeof(w)))
		label_words++;
	int words = 0, shared = 0;
	pos = 0;
	while (sr_word(desc, &pos, w, sizeof(w))) {
		words++;
		if (sr_has_word(label, w))
			shared++;
	}
	return words > 0 && shared * 4 >= words * 3 && words <= label_words + 2;
}

bool SR_descFirstSentence(const char* desc, char* out, int out_size) {
	if (out_size > 0)
		out[0] = '\0';
	if (!desc || out_size <= 0)
		return false;
	for (const char* p = desc; *p; p++) {
		if ((*p != '.' && *p != '!' && *p != '?') || p[1] != ' ')
			continue;
		// "e.g. " / "i.e. " / "etc. " don't end a sentence
		int back = (int)(p - desc);
		if ((back >= 3 && (strncmp(p - 3, "e.g", 3) == 0 || strncmp(p - 3, "i.e", 3) == 0 || strncmp(p - 3, "etc", 3) == 0)))
			continue;
		const char* rest = p + 1;
		while (*rest == ' ')
			rest++;
		if (!*rest)
			return false; // nothing follows: one sentence
		int n = (int)(p - desc) + 1;
		if (n >= out_size)
			return false;
		memcpy(out, desc, (size_t)n);
		out[n] = '\0';
		return true;
	}
	return false;
}
